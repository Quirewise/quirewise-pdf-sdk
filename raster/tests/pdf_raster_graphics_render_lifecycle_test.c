/*
 * B2 through the B1 generic Render path: owned/borrowed resources,
 * premultiplied output, non-integer sampling, pixel budgets, image decode
 * cache eviction, concurrent rendering and mid-render cancellation/failure
 * release. No PDF document is needed for these constructed Graphics pages.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/render/render.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "render_lifecycle: %s\n", message);               \
        }                                                                      \
    } while (0)

static uint64_t fnv1a64(const uint8_t *bytes, size_t size) {
    uint64_t hash = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < size; ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static uint8_t *read_file(const char *path, size_t *out_size) {
    FILE *file = fopen(path, "rb");
    long length;
    uint8_t *bytes;
    if (file == NULL || fseek(file, 0, SEEK_END) != 0 ||
        (length = ftell(file)) < 0 || fseek(file, 0, SEEK_SET) != 0) {
        if (file != NULL) fclose(file);
        return NULL;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL ||
        fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return bytes;
}

static void target_from_request(const QwRenderRequest *request,
                                QwPdfRasterGraphicsTarget *target) {
    qw_pdf_raster_graphics_target_init(target);
    target->width = request->width;
    target->height = request->height;
    target->scale = request->scale;
    target->origin_x = request->origin_x;
    target->origin_y = request->origin_y;
    target->background = request->background;
    target->max_pixels = request->max_pixels;
}

static void check_generic_equals_direct(const QgrDisplayList *list,
                                        const QwRenderRequest *request,
                                        const char *label) {
    QwRenderFrame frame;
    QwRenderStatus render_status;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct;
    int equal = 0;
    memset(&frame, 0, sizeof(frame));
    memset(&direct, 0, sizeof(direct));
    target_from_request(request, &target);
    render_status = qwrender_graphics(list, request, &frame);
    CHECK(render_status == QW_RENDER_STATUS_OK && frame.pixels != NULL &&
              frame.backend_id == 1u && strcmp(frame.backend_name, "raster") == 0,
          label);
    CHECK(qw_pdf_raster_graphics_display(list, &target, &direct) ==
              QW_STATUS_OK && direct.pixels != NULL,
          label);
    if (frame.pixels != NULL && direct.pixels != NULL) {
        equal = frame.width == direct.width &&
                frame.height == direct.height &&
                frame.bytes == direct.bytes &&
                memcmp(frame.pixels, direct.pixels, frame.bytes) == 0;
        CHECK(equal, label);
    }
    qwrender_frame_free(&frame);
    qw_pdf_raster_image_free(&direct);
}

static void check_premultiplied_fractional(void) {
    QgrDisplayList *list = qgr_display_list_create();
    QwRenderRequest request;
    QwRenderFrame frame;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct;
    CHECK(list != NULL &&
              qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
              qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
              qgr_display_list_finish(list) == QGR_STATUS_OK,
          "build transparent premultiplied page");
    if (list == NULL) return;
    qwrender_request_init(&request);
    request.width = 8;
    request.height = 8;
    request.scale = 2.0;
    request.origin_y = 8.0;
    request.background = 0x00000000u;
    memset(&frame, 0, sizeof(frame));
    memset(&direct, 0, sizeof(direct));
    target_from_request(&request, &target);
    CHECK(qwrender_graphics(list, &request, &frame) == QW_RENDER_STATUS_OK &&
              frame.pixels != NULL,
          "generic Render premultiplied page");
    CHECK(qw_pdf_raster_graphics_display(list, &target, &direct) ==
              QW_STATUS_OK && direct.pixels != NULL,
          "direct premultiplied reference");
    if (frame.pixels != NULL) {
        const uint8_t *px = frame.pixels;
        CHECK(px[0] >= 126u && px[0] <= 129u && px[1] == 0u &&
                  px[2] == 0u && px[3] >= 126u && px[3] <= 129u,
              "50% red over transparent target is premultiplied half alpha");
        CHECK(direct.pixels != NULL && direct.bytes == frame.bytes &&
                  memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
              "premultiplied generic Render equals direct Raster");
    }
    qwrender_frame_free(&frame);
    qw_pdf_raster_image_free(&direct);

    /* Non-integer device scale and fractional image placement. */
    qgr_display_list_destroy(list);
    list = qgr_display_list_create();
    if (list != NULL) {
        uint8_t rgbs[12] = {
            255u, 0u, 0u,    0u, 255u, 0u,
            0u, 0u, 255u,    255u, 255u, 255u
        };
        QgrImageResource resource;
        uint32_t index = 0u;
        size_t i;
        int red = 0, green = 0, blue = 0;
        memset(&resource, 0, sizeof(resource));
        resource.data = rgbs;
        resource.size = sizeof(rgbs);
        resource.media_type = "application/octet-stream";
        resource.width = 2u;
        resource.height = 2u;
        resource.bits_per_component = 8;
        resource.color_components = 3;
        CHECK(qgr_display_list_add_image(list, &resource, &index) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_draw_image(list, index, 0.37, 0.21, 5.13,
                                              4.77) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build owned image at fractional placement");
        memset(rgbs, 0, sizeof(rgbs));
        qwrender_request_init(&request);
        request.width = 13;
        request.height = 11;
        request.scale = 1.37;
        request.origin_x = -0.4;
        request.origin_y = 6.25;
        check_generic_equals_direct(list, &request,
                                    "owned image non-integer sample equals direct");
        memset(&frame, 0, sizeof(frame));
        if (qwrender_graphics(list, &request, &frame) ==
                QW_RENDER_STATUS_OK && frame.pixels != NULL) {
            for (i = 0u; i < (size_t)frame.width * frame.height; ++i) {
                const uint8_t *px = frame.pixels + i * 4u;
                if (px[0] > px[1] + 30 && px[0] > px[2] + 30) ++red;
                if (px[1] > px[0] + 30 && px[1] > px[2] + 30) ++green;
                if (px[2] > px[0] + 30 && px[2] > px[1] + 30) ++blue;
            }
            CHECK(red > 0 && green > 0 && blue > 0,
                  "owned payload was copied before caller source clear");
        }
        qwrender_frame_free(&frame);
        qgr_display_list_destroy(list);
    }
}

static void check_borrowed_resources(void) {
    uint8_t rgb[6] = {255u, 0u, 0u, 0u, 0u, 255u};
    QgrImageResource resource;
    QgrDisplayList *list = qgr_display_list_create();
    uint32_t index = 0u;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct;
    memset(&resource, 0, sizeof(resource));
    resource.data = rgb;
    resource.size = sizeof(rgb);
    resource.media_type = "application/octet-stream";
    resource.width = 2u;
    resource.height = 1u;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    CHECK(list != NULL &&
              qgr_display_list_add_image_borrowed(list, &resource, &index) ==
                  QGR_STATUS_OK &&
              qgr_display_list_draw_image(list, index, 0.0, 0.0, 2.0, 1.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_finish(list) == QGR_STATUS_OK,
          "build borrowed RGB image");
    if (list != NULL) {
        qwrender_request_init(&request);
        request.width = 8;
        request.height = 4;
        request.scale = 4.0;
        request.origin_y = 1.0;
        memset(&target, 0, sizeof(target));
        target_from_request(&request, &target);
        memset(&frame, 0, sizeof(frame));
        memset(&direct, 0, sizeof(direct));
        CHECK(qwrender_graphics(list, &request, &frame) ==
                  QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                  qw_pdf_raster_graphics_display(list, &target, &direct) ==
                      QW_STATUS_OK && direct.pixels != NULL &&
                  frame.bytes == direct.bytes &&
                  memcmp(frame.pixels, direct.pixels, frame.bytes) == 0 &&
                  frame.pixels[0] > 200u && frame.pixels[2] < 55u &&
                  frame.pixels[7u * 4u + 2u] > 200u &&
                  frame.pixels[7u * 4u] < 55u,
              "borrowed image first render red/blue equals direct");
        qwrender_frame_free(&frame);
        qw_pdf_raster_image_free(&direct);
        rgb[0] = 0u; rgb[1] = 255u; rgb[2] = 0u;
        rgb[3] = 0u; rgb[4] = 255u; rgb[5] = 0u;
        memset(&frame, 0, sizeof(frame));
        memset(&direct, 0, sizeof(direct));
        CHECK(qwrender_graphics(list, &request, &frame) ==
                  QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                  qw_pdf_raster_graphics_display(list, &target, &direct) ==
                      QW_STATUS_OK && direct.pixels != NULL &&
                  memcmp(frame.pixels, direct.pixels, frame.bytes) == 0 &&
                  frame.pixels[0] < 55u && frame.pixels[1] > 200u &&
                  frame.pixels[2] < 55u,
              "borrowed image tracks caller mutation without copying");
        qwrender_frame_free(&frame);
        qw_pdf_raster_image_free(&direct);
    }
    qgr_display_list_destroy(list);

    /* Borrowed gradient stop array remains the source until destroy. */
    {
        QgrGradientStop stops[3] = {
            {0.0, 1.0, 0.0, 0.0},
            {0.5, 0.0, 1.0, 0.0},
            {1.0, 0.0, 0.0, 1.0}
        };
        QgrGradientResource gradient;
        uint32_t gradient_index = 0u;
        memset(&gradient, 0, sizeof(gradient));
        gradient.kind = QGR_GRADIENT_AXIAL;
        gradient.x0 = 0.0;
        gradient.y0 = 0.0;
        gradient.x1 = 4.0;
        gradient.y1 = 0.0;
        gradient.c0[0] = 1.0;
        gradient.c1[2] = 1.0;
        gradient.stops = stops;
        gradient.stop_count = 3u;
        list = qgr_display_list_create();
        CHECK(list != NULL &&
                  qgr_display_list_add_gradient_borrowed(list, &gradient,
                                                          &gradient_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_draw_gradient(list, gradient_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build borrowed gradient stops list");
        if (list != NULL) {
            qwrender_request_init(&request);
            request.width = 8;
            request.height = 8;
            request.scale = 2.0;
            request.origin_y = 8.0;
            memset(&target, 0, sizeof(target));
            target_from_request(&request, &target);
            memset(&frame, 0, sizeof(frame));
            memset(&direct, 0, sizeof(direct));
            CHECK(qwrender_graphics(list, &request, &frame) ==
                      QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                      qw_pdf_raster_graphics_display(list, &target, &direct) ==
                          QW_STATUS_OK && direct.pixels != NULL &&
                      frame.bytes == direct.bytes &&
                      memcmp(frame.pixels, direct.pixels, frame.bytes) == 0 &&
                      frame.pixels[0] > 200u && frame.pixels[1] < 55u &&
                      frame.pixels[(3u * 8u + 4u) * 4u + 1u] > 200u &&
                      frame.pixels[7u * 4u + 2u] > 200u,
                  "borrowed stops first render red/green/blue equals direct");
            qwrender_frame_free(&frame);
            qw_pdf_raster_image_free(&direct);
            stops[0].r = 0.0; stops[0].g = 1.0; stops[0].b = 0.0;
            stops[1].r = 0.0; stops[1].g = 1.0; stops[1].b = 0.0;
            stops[2].r = 0.0; stops[2].g = 1.0; stops[2].b = 0.0;
            memset(&frame, 0, sizeof(frame));
            memset(&direct, 0, sizeof(direct));
            CHECK(qwrender_graphics(list, &request, &frame) ==
                      QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                      qw_pdf_raster_graphics_display(list, &target, &direct) ==
                          QW_STATUS_OK && direct.pixels != NULL &&
                      memcmp(frame.pixels, direct.pixels, frame.bytes) == 0 &&
                      frame.pixels[0] < 55u && frame.pixels[1] > 200u &&
                      frame.pixels[(3u * 8u + 4u) * 4u + 1u] > 200u,
                  "borrowed gradient stops track caller mutation");
            qwrender_frame_free(&frame);
            qw_pdf_raster_image_free(&direct);
        }
        qgr_display_list_destroy(list);
    }

    /* Borrowed Gouraud vertex array drives the same generic backend. */
    {
        QgrGouraudVertex vertices[4] = {
            {0.0, 0.0, 1.0, 0.0, 0.0}, {4.0, 0.0, 0.0, 0.0, 1.0},
            {0.0, 4.0, 1.0, 0.0, 0.0}, {4.0, 4.0, 0.0, 0.0, 1.0}
        };
        QgrMeshTriangle triangles[2] = {{0u, 1u, 2u}, {2u, 1u, 3u}};
        QgrMeshResource mesh;
        uint32_t mesh_index = 0u;
        memset(&mesh, 0, sizeof(mesh));
        mesh.vertices = vertices;
        mesh.vertex_count = 4u;
        mesh.triangles = triangles;
        mesh.triangle_count = 2u;
        list = qgr_display_list_create();
        CHECK(list != NULL &&
                  qgr_display_list_add_mesh_borrowed(list, &mesh,
                                                      &mesh_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_draw_mesh(list, mesh_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build borrowed Gouraud mesh");
        if (list != NULL) {
            qwrender_request_init(&request);
            request.width = 8;
            request.height = 8;
            request.scale = 2.0;
            request.origin_y = 4.0;
            memset(&target, 0, sizeof(target));
            target_from_request(&request, &target);
            check_generic_equals_direct(list, &request,
                                        "borrowed mesh equals direct Raster");
            memset(&frame, 0, sizeof(frame));
            CHECK(qwrender_graphics(list, &request, &frame) ==
                      QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                      frame.pixels[(4u * 8u) * 4u] > 210u &&
                      frame.pixels[(4u * 8u + 7u) * 4u + 2u] > 210u &&
                      frame.pixels[(4u * 8u + 3u) * 4u] >= 80u &&
                      frame.pixels[(4u * 8u + 3u) * 4u] <= 180u,
                  "borrowed mesh red/blue edges and purple interior");
            qwrender_frame_free(&frame);
            vertices[0].r = 0.0; vertices[0].g = 1.0; vertices[0].b = 0.0;
            vertices[1].r = 0.0; vertices[1].g = 1.0; vertices[1].b = 0.0;
            vertices[2].r = 0.0; vertices[2].g = 1.0; vertices[2].b = 0.0;
            vertices[3].r = 0.0; vertices[3].g = 1.0; vertices[3].b = 0.0;
            memset(&frame, 0, sizeof(frame));
            memset(&direct, 0, sizeof(direct));
            CHECK(qwrender_graphics(list, &request, &frame) ==
                      QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                      qw_pdf_raster_graphics_display(list, &target, &direct) ==
                          QW_STATUS_OK && direct.pixels != NULL &&
                      memcmp(frame.pixels, direct.pixels, frame.bytes) == 0 &&
                      frame.pixels[(4u * 8u + 3u) * 4u] < 55u &&
                      frame.pixels[(4u * 8u + 3u) * 4u + 1u] > 200u,
                  "borrowed mesh vertices track caller mutation");
            qwrender_frame_free(&frame);
            qw_pdf_raster_image_free(&direct);
        }
        qgr_display_list_destroy(list);
    }
}

static QgrDisplayList *make_jpeg_page(const uint8_t *bytes, size_t size) {
    QgrDisplayList *list = qgr_display_list_create();
    QgrImageResource resource;
    uint32_t index = 0u;
    if (list == NULL) return NULL;
    memset(&resource, 0, sizeof(resource));
    resource.data = bytes;
    resource.size = size;
    resource.media_type = "image/jpeg";
    resource.width = 8u;
    resource.height = 8u;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    if (qgr_display_list_add_image(list, &resource, &index) != QGR_STATUS_OK ||
        qgr_display_list_draw_image(list, index, 0.0, 0.0, 8.0, 8.0) !=
            QGR_STATUS_OK ||
        qgr_display_list_finish(list) != QGR_STATUS_OK) {
        qgr_display_list_destroy(list);
        return NULL;
    }
    return list;
}

static int get_cache_stats(QwPdfRasterImageCacheStats *stats) {
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    return qw_pdf_raster_image_cache_stats(stats) == QW_STATUS_OK;
}

static int render_once(const QgrDisplayList *list, QwRenderFrame *frame) {
    QwRenderRequest request;
    memset(frame, 0, sizeof(*frame));
    qwrender_request_init(&request);
    request.width = 8;
    request.height = 8;
    request.origin_y = 8.0;
    return qwrender_graphics(list, &request, frame) == QW_RENDER_STATUS_OK &&
           frame->pixels != NULL;
}

static void check_budget_and_cache(void) {
    QgrDisplayList *list = qgr_display_list_create();
    QgrDisplayList *gray_list = NULL;
    QgrDisplayList *red_list = NULL;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwRenderStats before, after;
    QwPdfRasterImageCacheStats stats, gray_stats, red_stats, warm;
    size_t gray_size = 0u, red_size = 0u;
    uint8_t *gray = read_file(QW_JPEG_GRAY_FIXTURE, &gray_size);
    uint8_t *red = read_file(QW_JPEG_RED_FIXTURE, &red_size);
    uint64_t gray_hash;

    CHECK(list != NULL &&
              qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_rect(list, 0.0, 0.0, 1.0, 1.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
              qgr_display_list_finish(list) == QGR_STATUS_OK,
          "build budget probe list");
    qwrender_request_init(&request);
    request.width = 8;
    request.height = 8;
    request.origin_y = 8.0;
    request.max_pixels = 63u;
    memset(&before, 0, sizeof(before));
    before.struct_size = sizeof(before);
    CHECK(qwrender_stats_get(&before) == QW_RENDER_STATUS_OK, "budget stats");
    memset(&frame, 0xA5, sizeof(frame));
    CHECK(qwrender_graphics(list, &request, &frame) ==
              QW_RENDER_STATUS_ERR_RESOURCE_LIMIT,
          "explicit pixel budget rejects 8x8 at 63");
    CHECK(frame.pixels == NULL && frame.bytes == 0u &&
              frame.struct_size == 0u,
          "explicit pixel budget rejection clears frame");
    memset(&after, 0, sizeof(after));
    after.struct_size = sizeof(after);
    CHECK(qwrender_stats_get(&after) == QW_RENDER_STATUS_OK &&
              after.backend_calls == before.backend_calls &&
              after.calls == before.calls &&
              after.failed == before.failed,
          "explicit Render budget rejects before backend open");
    request.max_pixels = 64u;
    memset(&frame, 0, sizeof(frame));
    CHECK(qwrender_graphics(list, &request, &frame) == QW_RENDER_STATUS_OK &&
              frame.pixels != NULL && frame.bytes == 256u,
          "inclusive explicit pixel budget accepts 8x8 at 64");
    qwrender_frame_free(&frame);

    request.width = 4097;
    request.height = 4096;
    request.max_pixels = 0u;
    memset(&frame, 0xA5, sizeof(frame));
    CHECK(qwrender_graphics(list, &request, &frame) ==
              QW_RENDER_STATUS_ERR_RESOURCE_LIMIT,
          "default Raster 4096x4096 pixel budget rejects 4097x4096");
    CHECK(frame.pixels == NULL && frame.bytes == 0u,
          "default budget rejection clears frame before allocation");
    qgr_display_list_destroy(list);

    if (gray == NULL || red == NULL) {
        CHECK(0, "read real JPEG fixtures for cache probe");
        free(gray);
        free(red);
        return;
    }
    gray_list = make_jpeg_page(gray, gray_size);
    red_list = make_jpeg_page(red, red_size);
    CHECK(gray_list != NULL && red_list != NULL,
          "build two real JPEG Graphics pages");
    if (gray_list == NULL || red_list == NULL) {
        qgr_display_list_destroy(gray_list);
        qgr_display_list_destroy(red_list);
        free(gray);
        free(red);
        return;
    }
    qw_pdf_raster_image_cache_set_enabled(1);
    qw_pdf_raster_image_cache_set_document_bound(0);
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(render_once(gray_list, &frame), "gray JPEG cold render");
    gray_hash = fnv1a64(frame.pixels, frame.bytes);
    qwrender_frame_free(&frame);
    CHECK(render_once(gray_list, &frame) &&
              fnv1a64(frame.pixels, frame.bytes) == gray_hash,
          "gray JPEG warm render identical");
    qwrender_frame_free(&frame);
        CHECK(get_cache_stats(&gray_stats) && gray_stats.enabled == 1 &&
              gray_stats.entry_count == 1u && gray_stats.decodes == 1u &&
              gray_stats.hits >= 1u && gray_stats.occupied_bytes > 0u,
          "gray decode cached with warm hit");
    qw_pdf_raster_image_cache_clear();
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(render_once(red_list, &frame), "red JPEG cold render");
    qwrender_frame_free(&frame);
    CHECK(get_cache_stats(&red_stats) && red_stats.entry_count == 1u &&
              red_stats.occupied_bytes > 0u,
          "red decode cache occupancy measured");

    /* Fit exactly one entry: the second JPEG evicts the first by LRU. */
    {
        size_t one_entry = gray_stats.used_bytes > red_stats.used_bytes
                               ? gray_stats.used_bytes
                               : red_stats.used_bytes;
        qw_pdf_raster_image_cache_set_budget(0u);
        qw_pdf_raster_image_cache_clear();
        qw_pdf_raster_image_cache_reset_stats();
        CHECK(render_once(gray_list, &frame), "gray cache cold");
        qwrender_frame_free(&frame);
        CHECK(render_once(gray_list, &frame), "gray cache warm");
        qwrender_frame_free(&frame);
        CHECK(get_cache_stats(&warm) && warm.entry_count == 1u &&
                  warm.used_bytes == gray_stats.used_bytes,
              "gray warm cache entry ready");
        qw_pdf_raster_image_cache_set_budget(one_entry);
        CHECK(get_cache_stats(&stats) && stats.entry_count == 1u &&
                  stats.evictions == 0u,
              "one-entry budget fits resident gray entry");
        qw_pdf_raster_image_cache_reset_stats();
        CHECK(render_once(red_list, &frame), "red JPEG under one-entry budget");
        qwrender_frame_free(&frame);
        CHECK(get_cache_stats(&stats) && stats.evictions >= 1u &&
                  stats.entry_count == 1u && stats.decodes == 1u,
              "red insertion evicts gray under budget");
        qw_pdf_raster_image_cache_reset_stats();
        CHECK(render_once(gray_list, &frame),
              "gray re-render after eviction");
        CHECK(get_cache_stats(&stats) && stats.decodes == 1u &&
                  stats.hits == 0u,
              "evicted gray entry is decoded again");
        CHECK(frame.pixels != NULL &&
                  fnv1a64(frame.pixels, frame.bytes) == gray_hash,
              "eviction replay keeps gray pixels byte-identical");
        qwrender_frame_free(&frame);
    }
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_raster_image_cache_reset_stats();
    qgr_display_list_destroy(gray_list);
    qgr_display_list_destroy(red_list);
    free(gray);
    free(red);
}

typedef struct RenderRace {
    const QgrDisplayList *list;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwPdfViewCancel *cancel;
    QwRenderStatus status;
    atomic_int started;
} RenderRace;

#if defined(_WIN32)
static DWORD WINAPI cancel_worker(LPVOID argument) {
    RenderRace *race = (RenderRace *)argument;
    QwPdfViewCancel *previous = qw_pdf_view_cancel_enter(race->cancel);
    atomic_store(&race->started, 1);
    race->status = qwrender_graphics(race->list, &race->request, &race->frame);
    qw_pdf_view_cancel_leave(previous);
    return 0u;
}
static DWORD WINAPI plain_worker(LPVOID argument) {
    RenderRace *race = (RenderRace *)argument;
    race->status = qwrender_graphics(race->list, &race->request, &race->frame);
    return 0u;
}
static void sleep_ms(unsigned ms) { Sleep(ms); }
#else
static void *cancel_worker(void *argument) {
    RenderRace *race = (RenderRace *)argument;
    QwPdfViewCancel *previous = qw_pdf_view_cancel_enter(race->cancel);
    atomic_store(&race->started, 1);
    race->status = qwrender_graphics(race->list, &race->request, &race->frame);
    qw_pdf_view_cancel_leave(previous);
    return NULL;
}
static void *plain_worker(void *argument) {
    RenderRace *race = (RenderRace *)argument;
    race->status = qwrender_graphics(race->list, &race->request, &race->frame);
    return NULL;
}
static void sleep_ms(unsigned ms) { usleep(ms * 1000u); }
#endif

static QgrDisplayList *make_fill_list(unsigned count, double width,
                                      double height) {
    QgrDisplayList *list = qgr_display_list_create();
    unsigned i;
    if (list == NULL) return NULL;
    for (i = 0u; i < count; ++i) {
        if (qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) !=
                QGR_STATUS_OK ||
            qgr_display_list_rect(list, 0.0, 0.0, width, height) !=
                QGR_STATUS_OK ||
            qgr_display_list_fill(list, 0) != QGR_STATUS_OK) {
            qgr_display_list_destroy(list);
            return NULL;
        }
    }
    if (qgr_display_list_finish(list) != QGR_STATUS_OK) {
        qgr_display_list_destroy(list);
        return NULL;
    }
    return list;
}

static void check_nested_skip_report(void) {
    QgrDisplayList *list = qgr_display_list_create();
    uint8_t invalid_jpeg[4] = {0xffu, 0xd8u, 0xffu, 0xd9u};
    QgrImageResource resource;
    uint32_t index = 0u;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct;
    memset(&resource, 0, sizeof(resource));
    resource.data = invalid_jpeg;
    resource.size = sizeof(invalid_jpeg);
    resource.media_type = "image/jpeg";
    resource.width = 4u;
    resource.height = 4u;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    CHECK(list != NULL &&
              qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_rect(list, 0.0, 0.0, 8.0, 8.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
              qgr_display_list_begin_soft_mask(list, 1) == QGR_STATUS_OK &&
              qgr_display_list_add_image(list, &resource, &index) ==
                  QGR_STATUS_OK &&
              qgr_display_list_draw_image(list, index, 0.0, 0.0, 4.0, 4.0) ==
                  QGR_STATUS_OK &&
              qgr_display_list_end_soft_mask(list) == QGR_STATUS_OK &&
              qgr_display_list_finish(list) == QGR_STATUS_OK,
          "build corrupt-image soft-mask list");
    if (list != NULL) {
        memset(&frame, 0, sizeof(frame));
        memset(&direct, 0, sizeof(direct));
        qwrender_request_init(&request);
        request.width = 8;
        request.height = 8;
        request.origin_y = 8.0;
        target_from_request(&request, &target);
        CHECK(qwrender_graphics(list, &request, &frame) ==
                  QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                  frame.ops_skipped > 0u,
              "generic Render reports skipped image work inside soft mask");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &direct) ==
                  QW_STATUS_OK && direct.pixels != NULL &&
                  direct.bytes == frame.bytes &&
                  direct.ops_skipped == frame.ops_skipped &&
                  memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
              "mask skipped count and pixels equal direct Raster");
        qwrender_frame_free(&frame);
        qw_pdf_raster_image_free(&direct);
    }
    qgr_display_list_destroy(list);
}

static void check_race_and_cancel(void) {
    QgrDisplayList *large = make_fill_list(3000u, 1024.0, 1024.0);
    RenderRace race;
    CHECK(large != NULL, "large Graphics list for cancellation");
    if (large != NULL) {
        memset(&race, 0, sizeof(race));
        race.list = large;
        qwrender_request_init(&race.request);
        race.request.width = 1024;
        race.request.height = 1024;
        race.request.origin_y = 1024.0;
        race.cancel = qw_pdf_view_cancel_create();
        CHECK(race.cancel != NULL, "create cancellation token");
        if (race.cancel != NULL) {
            atomic_init(&race.started, 0);
#if defined(_WIN32)
            HANDLE thread =
                CreateThread(NULL, 0u, cancel_worker, &race, 0u, NULL);
            int created = thread != NULL;
#else
            pthread_t thread;
            int created =
                pthread_create(&thread, NULL, cancel_worker, &race) == 0;
#endif
            CHECK(created, "start generic Render worker");
            if (created) {
                unsigned waited = 0u;
                while (!atomic_load(&race.started) && waited < 5000u) {
                    sleep_ms(1u);
                    ++waited;
                }
                CHECK(atomic_load(&race.started) != 0,
                      "worker entered cancellation scope");
                sleep_ms(30u);
                qw_pdf_view_cancel_request(race.cancel);
#if defined(_WIN32)
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
#else
                pthread_join(thread, NULL);
#endif
                CHECK(race.status == QW_RENDER_STATUS_ERR_CANCELLED,
                      "mid-render generic Render returns ERR_CANCELLED");
                CHECK(race.frame.pixels == NULL && race.frame.bytes == 0u &&
                          race.frame.width == 0 && race.frame.height == 0,
                      "cancellation releases partial pixels and clears frame");
            }
            qw_pdf_view_cancel_destroy(race.cancel);
        }
        qgr_display_list_destroy(large);
    }

    {
        QgrDisplayList *shared = make_fill_list(16u, 128.0, 128.0);
        RenderRace first, second;
        CHECK(shared != NULL, "shared read-only Graphics list");
        if (shared != NULL) {
            memset(&first, 0, sizeof(first));
            memset(&second, 0, sizeof(second));
            first.list = second.list = shared;
            qwrender_request_init(&first.request);
            first.request.width = 128;
            first.request.height = 128;
            first.request.origin_y = 128.0;
            second.request = first.request;
#if defined(_WIN32)
            HANDLE a = CreateThread(NULL, 0u, plain_worker, &first, 0u, NULL);
            HANDLE b = CreateThread(NULL, 0u, plain_worker, &second, 0u, NULL);
            CHECK(a != NULL && b != NULL, "start two concurrent Render calls");
            if (a != NULL) {
                WaitForSingleObject(a, INFINITE);
                CloseHandle(a);
            }
            if (b != NULL) {
                WaitForSingleObject(b, INFINITE);
                CloseHandle(b);
            }
#else
            pthread_t a, b;
            int ca = pthread_create(&a, NULL, plain_worker, &first) == 0;
            int cb = pthread_create(&b, NULL, plain_worker, &second) == 0;
            CHECK(ca && cb, "start two concurrent Render calls");
            if (ca) pthread_join(a, NULL);
            if (cb) pthread_join(b, NULL);
#endif
            CHECK(first.status == QW_RENDER_STATUS_OK &&
                      second.status == QW_RENDER_STATUS_OK &&
                      first.frame.pixels != NULL &&
                      second.frame.pixels != NULL &&
                      first.frame.bytes == second.frame.bytes &&
                      memcmp(first.frame.pixels, second.frame.pixels,
                             first.frame.bytes) == 0 &&
                      strcmp(first.frame.backend_name, "raster") == 0 &&
                      strcmp(second.frame.backend_name, "raster") == 0,
                  "concurrent generic Render calls agree pixel-for-pixel");
            qwrender_frame_free(&first.frame);
            qwrender_frame_free(&second.frame);
            qgr_display_list_destroy(shared);
        }
    }
}

int main(void) {
    CHECK(qwrender_backend_register(qw_pdf_raster_graphics_backend()) ==
              QW_RENDER_STATUS_OK,
          "register Raster backend");
    check_premultiplied_fractional();
    check_borrowed_resources();
    check_budget_and_cache();
    check_nested_skip_report();
    check_race_and_cancel();
    qwrender_backend_unregister(qw_pdf_raster_graphics_backend());
    printf("pdf_raster_graphics_render_lifecycle_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
