/*
 * In-tree CTest companion to the installed-prefix B1 consumer: one generic
 * Render entry dispatches frozen PDF/PNG Graphics lists to Raster, compares
 * bytes with the legacy CPU route/direct Raster reference, and checks that a
 * disconnected backend returns no stale frame.
 */
#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/png/png.h"
#include "quirewise/render/render.h"

#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "render_dispatch_test: %s\n", message);           \
        }                                                                      \
    } while (0)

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

static void rotated_origin(const QwPdfViewPageInfo *info,
                           double *out_x0, double *out_y1) {
    const double cx[4] = {info->crop_box.x0, info->crop_box.x1,
                          info->crop_box.x0, info->crop_box.x1};
    const double cy[4] = {info->crop_box.y0, info->crop_box.y0,
                          info->crop_box.y1, info->crop_box.y1};
    double rx0 = 0.0, ry1 = 0.0;
    int k;
    for (k = 0; k < 4; ++k) {
        double rx = cx[k];
        double ry = cy[k];
        if (info->rotation == 90) {
            rx = cy[k] - info->crop_box.y0;
            ry = info->crop_box.x1 - cx[k];
        } else if (info->rotation == 180) {
            rx = info->crop_box.x1 - cx[k];
            ry = info->crop_box.y1 - cy[k];
        } else if (info->rotation == 270) {
            rx = info->crop_box.y1 - cy[k];
            ry = cx[k] - info->crop_box.x0;
        }
        if (k == 0 || rx < rx0) rx0 = rx;
        if (k == 0 || ry > ry1) ry1 = ry;
    }
    *out_x0 = rx0;
    *out_y1 = ry1;
}

static void check_pdf(const char *dir, const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageInfo page;
    QwPdfRasterOptions options;
    QwPdfRasterImage legacy;
    QwPdfRasterImage direct;
    QwPdfRasterGraphicsTarget target;
    QgrDisplayList *graphics = NULL;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwRenderStats before, after;
    double origin_x = 0.0, origin_y = 0.0;
    double unit;
    char message[256];
    (void)snprintf(path, sizeof(path), "%s/%s", dir, name);
    memset(&page, 0, sizeof(page));
    memset(&legacy, 0, sizeof(legacy));
    memset(&direct, 0, sizeof(direct));
    memset(&frame, 0, sizeof(frame));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.25;
    (void)snprintf(message, sizeof(message), "%s: open", name);
    CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK &&
              doc != NULL, message);
    if (doc == NULL) return;
    CHECK(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK,
          "PDF page geometry");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &legacy) == QW_STATUS_OK &&
              legacy.pixels != NULL, "legacy PDF render");
    (void)snprintf(message, sizeof(message), "%s: frozen Graphics", name);
    CHECK(qw_pdf_render_page_to_graphics(doc, 0u, QW_PDF_PURPOSE_VIEW,
                                          &graphics, NULL) == QW_STATUS_OK &&
              graphics != NULL && qgr_display_list_is_finished(graphics),
          message);
    if (legacy.pixels != NULL && graphics != NULL) {
        unit = page.user_unit > 0.0 ? page.user_unit : 1.0;
        rotated_origin(&page, &origin_x, &origin_y);
        qwrender_request_init(&request);
        request.width = legacy.width;
        request.height = legacy.height;
        request.scale = options.scale * unit;
        request.origin_x = origin_x;
        request.origin_y = origin_y;
        memset(&before, 0, sizeof(before));
        before.struct_size = sizeof(before);
        CHECK(qwrender_stats_get(&before) == QW_RENDER_STATUS_OK,
              "stats before");
        (void)snprintf(message, sizeof(message),
                       "%s: generic Render dispatch", name);
        CHECK(qwrender_graphics(graphics, &request, &frame) ==
                  QW_RENDER_STATUS_OK && frame.pixels != NULL &&
                  frame.backend_id == 1u &&
                  strcmp(frame.backend_name, "raster") == 0, message);
        memset(&after, 0, sizeof(after));
        after.struct_size = sizeof(after);
        CHECK(qwrender_stats_get(&after) == QW_RENDER_STATUS_OK &&
                  after.calls == before.calls + 1u &&
                  after.backend_calls == before.backend_calls + 1u,
              "one real backend dispatch");
        (void)snprintf(message, sizeof(message),
                       "%s: legacy byte equality", name);
        CHECK(frame.pixels != NULL && frame.width == legacy.width &&
                  frame.height == legacy.height &&
                  frame.bytes == legacy.bytes &&
                  memcmp(frame.pixels, legacy.pixels, legacy.bytes) == 0,
              message);
        qw_pdf_raster_graphics_target_init(&target);
        target.width = legacy.width;
        target.height = legacy.height;
        target.scale = request.scale;
        target.origin_x = origin_x;
        target.origin_y = origin_y;
        (void)snprintf(message, sizeof(message),
                       "%s: direct Raster byte equality", name);
        CHECK(qw_pdf_raster_graphics_display(graphics, &target, &direct) ==
                      QW_STATUS_OK && direct.pixels != NULL &&
                  frame.pixels != NULL && direct.width == frame.width &&
                  direct.height == frame.height &&
                  direct.bytes == frame.bytes &&
                  memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
              message);
    }
    qwrender_frame_free(&frame);
    qw_pdf_raster_image_free(&direct);
    qw_pdf_raster_image_free(&legacy);
    qgr_display_list_destroy(graphics);
    qw_pdf_view_close(doc);
}

/* A unit outline shared by two placements. Keep an ordinary path pending
 * across the run. The reference uses only the old direct rectangle painter. */
static void check_glyphs(void) {
    const QgrGlyphSegment segments[] = {
        {QGR_GLYPH_MOVE, {0, 0}}, {QGR_GLYPH_LINE, {1, 0}},
        {QGR_GLYPH_QUAD, {1, 0.5, 1, 1}},
        {QGR_GLYPH_CUBIC, {0.75, 1, 0.25, 1, 0, 1}},
        {QGR_GLYPH_CLOSE, {0}}
    };
    const QgrPlacedGlyph glyphs[] = {
        {42, 0, 0, 5, {2, 0, 0, 3, 1, 1}, 0, 0},
        {42, 1, 0, 5, {4, 0, 0, 2, 6, 2}, 0, 0}
    };
    const QgrPlacedGlyph oversized[] = {
        {42, 0, 0, 5, {1, 0, 0, 1, 0, 0}, 0, 0},
        {42, 1, 0, 5, {DBL_MAX, 0, 0, 1, 0, 0}, 0, 0}
    };
    const QgrMatrix stretch = {2, 0, 0, 1, 0, 0};
    const QgrMatrix shift = {1, 0, 0, 1, 1, 1};
    const QgrMatrix identity = {1, 0, 0, 1, 0, 0};
    QgrDisplayList *list = qgr_display_list_create();
    QgrDisplayList *ref = qgr_display_list_create();
    QgrDisplayList *bad = qgr_display_list_create();
    QgrDisplayList *overflow = qgr_display_list_create();
    QwRenderRequest request;
    QwRenderFrame frame = {0};
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct = {0};
    int scale;
    CHECK(list && ref && bad && overflow, "create outline lists");
    if (!list || !ref || !bad || !overflow) goto cleanup;
    CHECK(qgr_display_list_set_transform(overflow, &stretch) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs_ex(overflow, segments, 5, glyphs, 1,
              QGR_TEXT_FILL_CLIP, QGR_GLYPH_RUN_FLAG_DEFER_CLIP) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs(overflow, segments, 5, oversized, 2,
                                       QGR_TEXT_STROKE_CLIP) == QGR_STATUS_OK &&
          qgr_display_list_finish(overflow) == QGR_STATUS_OK,
          "individual transforms are finite before composition");
    CHECK(qgr_display_list_rect(list, 0, 0, 1, 2) == QGR_STATUS_OK &&
          qgr_display_list_set_transform(list, &shift) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_color(list, 1, 0, 0) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs(list, segments, 5, glyphs, 2,
                                       QGR_TEXT_FILL) == QGR_STATUS_OK &&
          qgr_display_list_set_transform(list, &identity) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_color(list, 0, 0, 1) == QGR_STATUS_OK &&
          qgr_display_list_fill(list, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_finish(list) == QGR_STATUS_OK &&
          qgr_display_list_image_count(list) == 0 &&
          qgr_display_list_command_count(list) == 3,
          "only a pending path, one run, and a fill");
    CHECK(qgr_display_list_set_fill_color(ref, 1, 0, 0) == QGR_STATUS_OK &&
          qgr_display_list_rect(ref, 2, 2, 2, 3) == QGR_STATUS_OK &&
          qgr_display_list_rect(ref, 7, 3, 4, 2) == QGR_STATUS_OK &&
          qgr_display_list_fill(ref, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_color(ref, 0, 0, 1) == QGR_STATUS_OK &&
          qgr_display_list_rect(ref, 0, 0, 1, 2) == QGR_STATUS_OK &&
          qgr_display_list_fill(ref, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_finish(ref) == QGR_STATUS_OK, "reference paths");
    CHECK(qgr_display_list_draw_glyphs(bad, segments, 5, glyphs, 2,
                                       QGR_TEXT_FILL) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs(bad, segments, 5, glyphs, 2,
                                       QGR_TEXT_INVISIBLE) == QGR_STATUS_OK &&
          qgr_display_list_finish(bad) == QGR_STATUS_OK, "late unsupported run");
    qwrender_request_init(&request);
    qw_pdf_raster_graphics_target_init(&target);
    for (scale = 1; scale <= 2; ++scale) {
        int x, y, equal = 1;
        request.scale = target.scale = scale;
        request.width = target.width = 12 * scale;
        request.height = target.height = 6 * scale;
        request.origin_y = target.origin_y = 6;
        CHECK(qwrender_graphics(overflow, &request, &frame) ==
                  QW_RENDER_STATUS_ERR_RESOURCE_LIMIT &&
              !frame.pixels && !frame.bytes, "second glyph overflow drops the first");
        qwrender_frame_free(&frame);
        frame.bytes = 123;
        CHECK(qwrender_graphics(bad, &request, &frame) ==
                  QW_RENDER_STATUS_ERR_UNSUPPORTED &&
              !frame.pixels && !frame.bytes, "late rejection clears the frame");
        qwrender_frame_free(&frame);
        CHECK(qwrender_graphics(list, &request, &frame) == QW_RENDER_STATUS_OK &&
              frame.backend_id == 1 && frame.ops_applied == 3 &&
              frame.ops_skipped == 0 && frame.pixels &&
              frame.bytes == (size_t)request.width * request.height * 4u,
              "Raster executes the run after rejection");
        CHECK(qw_pdf_raster_graphics_display(ref, &target, &direct) ==
                  QW_STATUS_OK && direct.pixels && frame.pixels &&
              direct.bytes == frame.bytes &&
              memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
              "glyph fills match direct CPU rectangles byte for byte");
        if (frame.pixels && frame.bytes == (size_t)request.width * request.height * 4u) {
            for (y = 0; y < request.height; ++y) {
                for (x = 0; x < request.width; ++x) {
                    int u = x / scale, v = 5 - y / scale;
                    int red = (u >= 2 && u < 4 && v >= 2 && v < 5) ||
                              (u >= 7 && u < 11 && v >= 3 && v < 5);
                    int blue = u == 0 && v < 2;
                    const uint8_t *p = frame.pixels + 4 * (y * request.width + x);
                    if (p[0] != (blue ? 0 : 255) ||
                        p[1] != (red || blue ? 0 : 255) ||
                        p[2] != (red ? 0 : 255) || p[3] != 255)
                        equal = 0;
                }
            }
            CHECK(equal, "all glyph, pending path and background pixels match");
        }
        qwrender_frame_free(&frame);
        qw_pdf_raster_image_free(&direct);
    }
cleanup:
    qgr_display_list_destroy(bad);
    qgr_display_list_destroy(overflow);
    qgr_display_list_destroy(ref);
    qgr_display_list_destroy(list);
}

static void check_curved_glyph(void) {
    const QgrGlyphSegment outline[] = {
        {QGR_GLYPH_MOVE, {0, 0}},
        {QGR_GLYPH_QUAD, {3, 6, 6, 0}},
        {QGR_GLYPH_CUBIC, {6, -2, 0, -2, 0, 0}},
        {QGR_GLYPH_CLOSE, {0}}
    };
    const QgrPlacedGlyph glyph = {8, 0, 0, 4, {1, 0, 0, 1, 1, 3}, 0, 0};
    const QgrMatrix stretch = {2, 0, 0, 1, 0, 0};
    QgrDisplayList *list = qgr_display_list_create();
    QgrDisplayList *ref = qgr_display_list_create();
    QwRenderRequest request;
    QwRenderFrame frame = {0};
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct = {0};
    CHECK(list && ref, "create curve lists");
    if (!list || !ref) goto cleanup;
    CHECK(qgr_display_list_set_transform(list, &stretch) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs_borrowed(list, outline, 4, &glyph, 1,
                                                QGR_TEXT_FILL) == QGR_STATUS_OK &&
          qgr_display_list_finish(list) == QGR_STATUS_OK, "borrow curved glyph");
    /* Absolute control points after placement, then horizontal stretching. */
    CHECK(qgr_display_list_move_to(ref, 2, 3) == QGR_STATUS_OK &&
          qgr_display_list_curve_to(ref, 6, 7, 10, 7, 14, 3) == QGR_STATUS_OK &&
          qgr_display_list_curve_to(ref, 14, 1, 2, 1, 2, 3) == QGR_STATUS_OK &&
          qgr_display_list_close_path(ref) == QGR_STATUS_OK &&
          qgr_display_list_fill(ref, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_finish(ref) == QGR_STATUS_OK, "absolute cubic reference");
    qwrender_request_init(&request);
    qw_pdf_raster_graphics_target_init(&target);
    request.width = target.width = 24;
    request.height = target.height = 12;
    request.scale = target.scale = 1.5;
    request.origin_y = target.origin_y = 8;
    CHECK(qwrender_graphics(list, &request, &frame) == QW_RENDER_STATUS_OK &&
          frame.ops_applied == 1 && frame.ops_skipped == 0 && frame.pixels &&
          frame.bytes == 24u * 12u * 4u && frame.pixels[4 * (6 * 24 + 12)] == 0 &&
          frame.pixels[0] == 255, "curved outline paints at fractional scale");
    CHECK(qw_pdf_raster_graphics_display(ref, &target, &direct) == QW_STATUS_OK &&
          direct.pixels && frame.pixels && direct.bytes == frame.bytes &&
          memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
          "quadratic and cubic coverage matches absolute CPU curves");
cleanup:
    qw_pdf_raster_image_free(&direct);
    qwrender_frame_free(&frame);
    qgr_display_list_destroy(ref);
    qgr_display_list_destroy(list);
}

/* The green run between clips must see the original clip. The blue
 * rectangle then sees the union intersected with the original clip. */
static void check_deferred_clip(void) {
    const QgrGlyphSegment box[] = {
        {QGR_GLYPH_MOVE, {0, 0}}, {QGR_GLYPH_LINE, {1, 0}},
        {QGR_GLYPH_LINE, {1, 1}}, {QGR_GLYPH_LINE, {0, 1}},
        {QGR_GLYPH_CLOSE, {0}}
    };
    const QgrPlacedGlyph left = {1, 0, 0, 5, {3, 0, 0, 4, 1, 1}, 0, 0};
    const QgrPlacedGlyph right = {2, 1, 0, 5, {5, 0, 0, 4, 7, 1}, 0, 0};
    const QgrPlacedGlyph all = {3, 2, 0, 5, {12, 0, 0, 6, 0, 0}, 0, 0};
    QgrDisplayList *list = qgr_display_list_create();
    QwRenderRequest request;
    QwRenderFrame frame = {0};
    int x, y, match = 1;
    CHECK(list && qgr_display_list_rect(list, 0, 0, 10, 6) == QGR_STATUS_OK &&
          qgr_display_list_clip(list, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_end_path(list) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs_ex(list, box, 5, &left, 1, QGR_TEXT_CLIP,
              QGR_GLYPH_RUN_FLAG_DEFER_CLIP) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_color(list, 0, 1, 0) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs(list, box, 5, &all, 1,
                                       QGR_TEXT_FILL) == QGR_STATUS_OK &&
          qgr_display_list_draw_glyphs_borrowed(list, box, 5, &right, 1,
                                       QGR_TEXT_CLIP) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_color(list, 0, 0, 1) == QGR_STATUS_OK &&
          qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
          qgr_display_list_rect(list, 0, 0, 12, 6) == QGR_STATUS_OK &&
          qgr_display_list_fill(list, QGR_FILL_RULE_NONZERO) == QGR_STATUS_OK &&
          qgr_display_list_finish(list) == QGR_STATUS_OK,
          "build deferred clip with ordinary text between runs");
    qwrender_request_init(&request);
    request.width = 12;
    request.height = 6;
    request.scale = 1.0;
    request.origin_y = 6;
    CHECK(qwrender_graphics(list, &request, &frame) == QW_RENDER_STATUS_OK &&
          frame.ops_applied == 8 && frame.ops_skipped == 0 && frame.pixels &&
          frame.bytes == 12 * 6 * 4, "dispatch all clip and paint commands");
    if (frame.pixels && frame.bytes == 12 * 6 * 4) {
        for (y = 0; y < 6; ++y) {
            for (x = 0; x < 12; ++x) {
                const uint8_t *p = frame.pixels + 4 * (y * 12 + x);
                int blue = y >= 1 && y < 5 &&
                           ((x >= 1 && x < 4) || (x >= 7 && x < 10));
                if (p[0] != (x >= 10 ? 255 : 0) ||
                    p[1] != (blue ? 127 : 255) ||
                    p[2] != (blue ? 128 : (x >= 10 ? 255 : 0)) || p[3] != 255)
                    match = 0;
            }
        }
        CHECK(match, "deferred union preserves the outer clip and half-alpha paint");
    }
    qwrender_frame_free(&frame);
    qgr_display_list_destroy(list);
}

static void check_png(void) {
    size_t png_size = 0u;
    uint8_t *png = read_file(QW_PNG_FIXTURE, &png_size);
    uint8_t *rgb = NULL;
    uint32_t width = 0u, height = 0u;
    QgrDisplayList *graphics = NULL;
    QgrImageResource resource;
    uint32_t index = 0u;
    QwRenderRequest request;
    QwRenderFrame frame;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage direct;
    size_t x, y;
    int all_equal = 1;
    memset(&frame, 0, sizeof(frame));
    memset(&direct, 0, sizeof(direct));
    CHECK(png != NULL && qwpng_decode_rgb8(png, png_size, &rgb, &width,
                                           &height) == QW_STATUS_OK &&
              rgb != NULL && width == 24u && height == 16u,
          "real PNG source decodes");
    if (rgb == NULL || width != 24u || height != 16u) {
        free(png);
        qwpng_free(rgb);
        return;
    }
    memset(&resource, 0, sizeof(resource));
    resource.data = rgb;
    resource.size = (size_t)width * height * 3u;
    resource.media_type = "application/octet-stream";
    resource.width = width;
    resource.height = height;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    graphics = qgr_display_list_create();
    CHECK(graphics != NULL &&
              qgr_display_list_add_image_borrowed(graphics, &resource,
                                                   &index) == QGR_STATUS_OK &&
              qgr_display_list_draw_image(graphics, index, 0.0, 0.0, 24.0,
                                          16.0) == QGR_STATUS_OK &&
              qgr_display_list_finish(graphics) == QGR_STATUS_OK,
          "PNG yields frozen borrowed-resource Graphics");
    qwrender_request_init(&request);
    request.width = 24;
    request.height = 16;
    request.origin_y = 16.0;
    CHECK(graphics != NULL &&
              qwrender_graphics(graphics, &request, &frame) ==
                  QW_RENDER_STATUS_OK &&
              frame.pixels != NULL && frame.backend_id == 1u &&
              frame.ops_applied == 1u,
          "PNG Graphics dispatches to Raster");
    if (frame.pixels != NULL) {
        for (y = 0u; y < height; ++y) {
            for (x = 0u; x < width; ++x) {
                const uint8_t *src = rgb + ((size_t)y * width + x) * 3u;
                const uint8_t *dst =
                    frame.pixels + ((size_t)y * width + x) * 4u;
                if (dst[0] != src[0] || dst[1] != src[1] ||
                    dst[2] != src[2] || dst[3] != 255u)
                    all_equal = 0;
            }
        }
        CHECK(all_equal, "all 384 PNG pixels equal decoded RGBA");
    }
    qw_pdf_raster_graphics_target_init(&target);
    target.width = 24;
    target.height = 16;
    target.origin_y = 16.0;
    CHECK(graphics != NULL &&
              qw_pdf_raster_graphics_display(graphics, &target, &direct) ==
                  QW_STATUS_OK &&
              direct.pixels != NULL && frame.pixels != NULL &&
              direct.bytes == frame.bytes &&
              memcmp(direct.pixels, frame.pixels, frame.bytes) == 0,
          "PNG generic and direct Raster bytes match");
    qwrender_backend_unregister(qw_pdf_raster_graphics_backend());
    {
        QwRenderFrame stale = frame;
        CHECK(qwrender_graphics(graphics, &request, &stale) ==
                  QW_RENDER_STATUS_ERR_BACKEND_UNAVAILABLE,
              "disconnected backend fails explicitly");
        CHECK(stale.pixels == NULL && stale.bytes == 0u &&
                  stale.struct_size == 0u,
              "disconnected backend clears stale output");
        CHECK(frame.pixels != NULL && direct.pixels != NULL,
              "previous caller-owned frame stays independent");
    }
    qwrender_frame_free(&frame);
    CHECK(qwrender_backend_register(qw_pdf_raster_graphics_backend()) ==
              QW_RENDER_STATUS_OK,
          "Raster backend reconnects");
    memset(&frame, 0, sizeof(frame));
    CHECK(graphics != NULL &&
              qwrender_graphics(graphics, &request, &frame) ==
                  QW_RENDER_STATUS_OK &&
              frame.pixels != NULL,
          "reconnected backend renders fresh frame");
    qwrender_frame_free(&frame);
    qw_pdf_raster_image_free(&direct);
    qgr_display_list_destroy(graphics);
    qwpng_free(rgb);
    free(png);
}

int main(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    const char *name;
    static const char *const names[] = {
        "fill-rect.pdf", "rotate-content.pdf", "image-smask.pdf",
        "shading-axial.pdf", "mesh-gouraud.pdf", "soft-mask.pdf",
        "nested-group-depth8.pdf"
    };
    size_t i;
    if (dir == NULL) dir = "raster/tests/data/pdf";
    CHECK(qwrender_backend_register(qw_pdf_raster_graphics_backend()) ==
              QW_RENDER_STATUS_OK,
          "register Raster backend");
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        name = names[i];
        check_pdf(dir, name);
    }
    check_glyphs();
    check_curved_glyph();
    check_deferred_clip();
    check_png();
    qwrender_backend_unregister(qw_pdf_raster_graphics_backend());
    printf("pdf_raster_graphics_render_dispatch_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
