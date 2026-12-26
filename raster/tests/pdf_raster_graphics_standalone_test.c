/* Standalone Graphics -> Raster consumer: no PDF document or display list. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "raster_graphics_standalone: %s\n", message);     \
        }                                                                      \
    } while (0)

static QgrDisplayList *make_rect(void) {
    QgrDisplayList *list = qgr_display_list_create();
    if (list == NULL) return NULL;
    if (qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) != QGR_STATUS_OK ||
        qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) != QGR_STATUS_OK ||
        qgr_display_list_fill(list, 0) != QGR_STATUS_OK ||
        qgr_display_list_finish(list) != QGR_STATUS_OK) {
        qgr_display_list_destroy(list);
        return NULL;
    }
    return list;
}

int main(void) {
    QgrDisplayList *list = make_rect();
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage image;
    QwPdfRasterImage bad;
    QgrImageResource resource;
    QgrGradientResource gradient;
    uint32_t gradient_index = 0u;
    uint32_t image_index = 0u;
    uint8_t blue_pixel[3] = {0u, 0u, 255u};
    size_t i;
    int all_red = 1;
    CHECK(list != NULL, "create finished standalone Graphics rectangle");
    if (list == NULL) return 1;
    qw_pdf_raster_graphics_target_init(&target);
    CHECK(target.struct_size == sizeof(target) && target.scale == 1.0 &&
              target.background == 0xFFFFFFFFu,
          "target defaults");
    target.width = 8;
    target.height = 8;
    target.scale = 2.0;
    target.origin_x = 0.0;
    target.origin_y = 8.0;
    memset(&image, 0, sizeof(image));
    CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
              QW_STATUS_OK,
          "standalone display renders");
    CHECK(image.struct_size == sizeof(image) && image.width == 8 &&
              image.height == 8 && image.bytes == 8u * 8u * 4u &&
              image.pixels != NULL && image.ops_applied == 2u &&
              image.ops_skipped == 0u,
          "standalone image metadata and applied command count");
    if (image.pixels != NULL) {
        for (i = 0u; i < 64u; i++)
            if (image.pixels[i * 4u] != 255u || image.pixels[i * 4u + 1u] != 0u ||
                image.pixels[i * 4u + 2u] != 0u || image.pixels[i * 4u + 3u] != 255u)
                all_red = 0;
    } else {
        all_red = 0;
    }
    CHECK(all_red, "standalone output pixels are exact red");
    /* The caller can destroy the Graphics list before using returned pixels. */
    qgr_display_list_destroy(list);
    list = NULL;
    CHECK(image.pixels != NULL && image.pixels[0] == 255u,
          "returned pixels survive source list destruction");
    qw_pdf_raster_image_free(&image);
    CHECK(image.pixels == NULL && image.bytes == 0u, "image free clears output");

    /* Save/restore scopes and curve/line path fills use public commands. */
    {
        QwPdfRasterGraphicsTarget path_target;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create save/restore list");
        if (list != NULL) {
            CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_save_state(list) == QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_restore_state(list) == QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build red fill after save/green/restore");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == 255u && image.pixels[1] == 0u &&
                      image.pixels[2] == 0u && image.pixels[3] == 255u,
                  "restore recovers red paint state");
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
        list = qgr_display_list_create();
        CHECK(list != NULL, "create path-fill list");
        if (list != NULL) {
            CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_move_to(list, 1.0, 1.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_line_to(list, 7.0, 1.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_line_to(list, 4.0, 7.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_close_path(list) == QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build closed triangle path and fill");
            qw_pdf_raster_graphics_target_init(&path_target);
            path_target.width = 8;
            path_target.height = 8;
            path_target.scale = 1.0;
            path_target.origin_x = 0.0;
            path_target.origin_y = 8.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &path_target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "closed path fill renders");
            if (image.pixels != NULL) {
                const uint8_t *inside = image.pixels + (5u * 8u + 4u) * 4u;
                const uint8_t *outside = image.pixels;
                CHECK(inside[0] >= 250u && inside[1] == 0u &&
                          inside[2] == 0u && inside[3] == 255u,
                      "triangle path interior is opaque red");
                CHECK(outside[0] == 255u && outside[1] == 255u &&
                          outside[2] == 255u,
                      "triangle path exterior stays white");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Stroke and cubic-curve fills execute through the same public replay. */
    {
        QwPdfRasterGraphicsTarget shape_target;
        qw_pdf_raster_graphics_target_init(&shape_target);
        shape_target.width = 8;
        shape_target.height = 8;
        shape_target.scale = 1.0;
        shape_target.origin_x = 0.0;
        shape_target.origin_y = 8.0;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create stroke list");
        if (list != NULL) {
            CHECK(qgr_display_list_set_stroke_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_set_line_width(list, 2.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_move_to(list, 0.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_line_to(list, 8.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_stroke(list) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build red horizontal stroke");
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &shape_target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "stroke display renders");
            if (image.pixels != NULL) {
                const uint8_t *center = image.pixels + (4u * 8u + 4u) * 4u;
                const uint8_t *top = image.pixels;
                CHECK(center[0] > 240u && center[1] == 0u &&
                          center[2] == 0u && center[3] == 255u,
                      "stroke center is opaque red");
                CHECK(top[0] == 255u && top[1] == 255u && top[2] == 255u,
                      "pixels away from stroke remain white");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
        list = qgr_display_list_create();
        CHECK(list != NULL, "create cubic-curve list");
        if (list != NULL) {
            CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_move_to(list, 1.0, 1.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_line_to(list, 7.0, 1.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_curve_to(list, 7.0, 7.0, 1.0, 7.0,
                                                1.0, 1.0) == QGR_STATUS_OK &&
                      qgr_display_list_close_path(list) == QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build blue shape with cubic curved boundary");
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &shape_target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "curved boundary fill renders");
            if (image.pixels != NULL) {
                const uint8_t *inside = image.pixels + (5u * 8u + 4u) * 4u;
                const uint8_t *outside = image.pixels;
                CHECK(inside[0] == 0u && inside[2] >= 250u &&
                          inside[3] == 255u,
                      "curved shape interior is opaque blue");
                CHECK(outside[0] == 255u && outside[1] == 255u &&
                          outside[2] == 255u,
                      "curved shape exterior remains white");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Oversized paint and a partly off-canvas rectangle stay bounded. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create boundary list");
    if (list != NULL) {
        size_t non_red = 0u;
        CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, -10.0, -10.0, 40.0, 40.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build oversized rectangle");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "oversized rectangle renders within fixed target");
        if (image.pixels != NULL) {
            for (i = 0u; i < 64u; i++)
                if (image.pixels[i * 4u] != 255u ||
                    image.pixels[i * 4u + 1u] != 0u ||
                    image.pixels[i * 4u + 2u] != 0u ||
                    image.pixels[i * 4u + 3u] != 255u)
                    non_red++;
            CHECK(non_red == 0u, "clipped oversized paint covers all pixels red");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }
    list = qgr_display_list_create();
    if (list != NULL) {
        size_t mismatches = 0u;
        CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 2.0, 2.0, 4.0, 8.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build rectangle extending past top/right target edge");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "partly off-canvas rectangle renders");
        if (image.pixels != NULL) {
            uint32_t x, y;
            for (y = 0u; y < 8u; y++) {
                for (x = 0u; x < 8u; x++) {
                    const uint8_t *px =
                        image.pixels + ((size_t)y * 8u + x) * 4u;
                    if (x >= 4u) {
                        if (px[0] != 255u || px[1] != 0u || px[2] != 0u)
                            mismatches++;
                    } else if (px[0] != 255u || px[1] != 255u ||
                               px[2] != 255u) {
                        mismatches++;
                    }
                }
            }
            CHECK(mismatches == 0u,
                  "visible right half is red and outside target stays white");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* A copied image resource owns its bytes in Graphics and survives render. */
    memset(&resource, 0, sizeof(resource));
    resource.data = blue_pixel;
    resource.size = sizeof(blue_pixel);
    resource.media_type = "application/octet-stream";
    resource.width = 1u;
    resource.height = 1u;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    list = qgr_display_list_create();
    CHECK(list != NULL, "create image list");
    if (list != NULL) {
        CHECK(qgr_display_list_add_image(list, &resource, &image_index) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_draw_image(list, image_index, 0.0, 4.0, 4.0,
                                              4.0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build copied opaque image display list");
        memset(blue_pixel, 0, sizeof(blue_pixel));
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "image display renders");
        if (image.pixels != NULL) {
            size_t non_blue = 0u;
            for (i = 0u; i < 64u; i++)
                if (image.pixels[i * 4u] != 0u ||
                    image.pixels[i * 4u + 1u] != 0u ||
                    image.pixels[i * 4u + 2u] != 255u ||
                    image.pixels[i * 4u + 3u] != 255u)
                    non_blue++;
            CHECK(non_blue == 0u,
                  "copied raw RGBA resource renders exact blue pixels");
        }
        qgr_display_list_destroy(list);
        list = NULL;
        CHECK(image.pixels != NULL && image.pixels[2] == 255u,
              "rendered image pixels survive owned resource destruction");
        qw_pdf_raster_image_free(&image);
    }

    /* Transparent target checks alpha and non-premultiplied RGBA output. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create transparent-target list");
    if (list != NULL) {
        QwPdfRasterGraphicsTarget transparent;
        CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build 50% red over transparent target");
        qw_pdf_raster_graphics_target_init(&transparent);
        transparent.width = 8;
        transparent.height = 8;
        transparent.scale = 2.0;
        transparent.origin_x = 0.0;
        transparent.origin_y = 8.0;
        transparent.background = 0x00000000u;
        CHECK(qw_pdf_raster_graphics_display(list, &transparent, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "transparent-target display renders");
        if (image.pixels != NULL) {
            const uint8_t *px = image.pixels;
            CHECK(px[0] >= 126u && px[0] <= 129u && px[1] == 0u &&
                      px[2] == 0u &&
                      px[3] >= 126u && px[3] <= 129u,
                  "50% red stays premultiplied RGBA with half alpha");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Alpha and clipping use the caller-provided coordinates without PDF state. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create alpha list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build 50% red over white");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "alpha display renders");
        CHECK(image.pixels != NULL && image.pixels[0] == 255u &&
                  image.pixels[1] >= 126u && image.pixels[1] <= 129u &&
                  image.pixels[2] >= 126u && image.pixels[2] <= 129u &&
                  image.pixels[3] == 255u,
              "50% red alpha blends over caller white background");
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }
    list = qgr_display_list_create();
    CHECK(list != NULL, "create clip list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 1.0, 5.0, 1.0, 1.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build blue base plus clipped green rectangle");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "clip display renders");
        if (image.pixels != NULL) {
            const size_t inside = (5u * 8u + 3u) * 4u;
            const size_t outside = (0u * 8u + 0u) * 4u;
            CHECK(image.pixels[inside] == 0u &&
                      image.pixels[inside + 1u] == 255u &&
                      image.pixels[inside + 2u] == 0u,
                  "clipped center is green");
            CHECK(image.pixels[outside] == 0u &&
                      image.pixels[outside + 1u] == 0u &&
                      image.pixels[outside + 2u] == 255u,
                  "outside clip remains blue");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Rejection is transactional and validates budget/arguments. */
    list = make_rect();
    CHECK(list != NULL, "recreate list");
    if (list != NULL) {
        QwPdfViewCancel *cancel = qw_pdf_view_cancel_create();
        QwPdfViewCancel *previous;
        CHECK(cancel != NULL, "create cancellation token");
        if (cancel != NULL) {
            previous = qw_pdf_view_cancel_enter(cancel);
            qw_pdf_view_cancel_request(cancel);
            memset(&bad, 0xA5, sizeof(bad));
            CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                      QW_STATUS_ERR_CANCELLED,
                  "requested cancellation stops standalone display");
            CHECK(bad.pixels == NULL && bad.bytes == 0u &&
                      bad.width == 0 && bad.height == 0,
                  "cancelled display releases allocation and zeroes output");
            qw_pdf_view_cancel_leave(previous);
            qw_pdf_view_cancel_destroy(cancel);
        }
        target.max_pixels = 63u;
        memset(&bad, 0xA5, sizeof(bad));
        CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "pixel budget rejects before allocation");
        CHECK(bad.pixels == NULL && bad.bytes == 0u && bad.width == 0,
              "budget rejection zeroes output");
        target.max_pixels = 64u;
        memset(&bad, 0, sizeof(bad));
        CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                  QW_STATUS_OK && bad.pixels != NULL && bad.bytes == 256u,
              "pixel budget equal to output size is accepted");
        qw_pdf_raster_image_free(&bad);
        target.max_pixels = 0u;
        target.struct_size = 1u;
        memset(&bad, 0xA5, sizeof(bad));
        CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT &&
                  bad.pixels == NULL && bad.bytes == 0u,
              "wrong target struct size rejected without output");
        qw_pdf_raster_graphics_target_init(&target);
        target.width = 8;
        target.height = 8;
        target.scale = 2.0;
        target.origin_y = 8.0;
        target.background = 0xFFFFFFFFu;
        target.width = 0;
        CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "zero target width rejected");
        target.width = 8;
        target.scale = NAN;
        CHECK(qw_pdf_raster_graphics_display(list, &target, &bad) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "non-finite scale rejected");
        target.scale = 2.0;
        CHECK(qw_pdf_raster_graphics_display(NULL, &target, &bad) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL Graphics list rejected");
        CHECK(qw_pdf_raster_graphics_display(list, &target, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL image rejected");
    }
    qgr_display_list_destroy(list);

    /* Independent gradient resource replay through the same public entry. */
    memset(&gradient, 0, sizeof(gradient));
    gradient.kind = QGR_GRADIENT_AXIAL;
    gradient.x0 = 0.0;
    gradient.y0 = 6.0;
    gradient.x1 = 4.0;
    gradient.y1 = 6.0;
    gradient.c0[0] = 1.0;
    gradient.c1[2] = 1.0;
    gradient.exponent = 1.0;
    gradient.extend0 = 1;
    gradient.extend1 = 1;
    list = qgr_display_list_create();
    CHECK(list != NULL, "create gradient list");
    if (list != NULL) {
        CHECK(qgr_display_list_add_gradient(list, &gradient,
                                             &gradient_index) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_draw_gradient(list, gradient_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build independent axial gradient display list");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "gradient display renders");
        if (image.pixels != NULL) {
            const uint8_t *left = image.pixels;
            const uint8_t *right = image.pixels + (7u * 4u);
            CHECK(left[0] >= 230u && left[1] == 0u && left[2] <= 20u &&
                      left[3] == 255u,
                  "left gradient endpoint is red");
            CHECK(right[0] <= 20u && right[1] == 0u && right[2] >= 230u &&
                      right[3] == 255u,
                  "right gradient endpoint is blue");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Borrowed gradient metadata uses the same public replay path. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create borrowed-gradient list");
    if (list != NULL) {
        CHECK(qgr_display_list_add_gradient_borrowed(
                  list, &gradient, &gradient_index) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_draw_gradient(list, gradient_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build borrowed axial gradient display list");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "borrowed gradient renders");
        if (image.pixels != NULL) {
            const uint8_t *left = image.pixels;
            const uint8_t *right = image.pixels + (7u * 4u);
            CHECK(left[0] >= 230u && left[2] <= 20u &&
                      right[0] <= 20u && right[2] >= 230u,
                  "borrowed gradient keeps red-to-blue endpoints");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Borrowed stop array controls interpolation for the full render lifetime. */
    {
        static const QgrGradientStop stops[3] = {
            {0.0, 1.0, 0.0, 0.0},
            {0.5, 0.0, 1.0, 0.0},
            {1.0, 0.0, 0.0, 1.0}
        };
        gradient.stops = stops;
        gradient.stop_count = 3u;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create borrowed-gradient-stops list");
        if (list != NULL) {
            CHECK(qgr_display_list_add_gradient_borrowed(
                      list, &gradient, &gradient_index) == QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_draw_gradient(list, gradient_index) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build gradient with caller-owned stops");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "borrowed gradient stops render");
            if (image.pixels != NULL) {
                const uint8_t *left = image.pixels;
                const uint8_t *middle = image.pixels + (3u * 8u + 4u) * 4u;
                const uint8_t *right = image.pixels + (7u * 4u);
                CHECK(left[0] >= 200u && left[1] <= 45u && left[2] <= 20u,
                      "borrowed stops start red");
                CHECK(middle[1] >= 220u && middle[0] <= 40u &&
                          middle[2] <= 40u,
                      "borrowed midpoint stop is green");
                CHECK(right[2] >= 200u && right[1] <= 45u && right[0] <= 20u,
                      "borrowed stops end blue");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Radial gradient uses the same public route and caller coordinate transform. */
    memset(&gradient, 0, sizeof(gradient));
    gradient.kind = QGR_GRADIENT_RADIAL;
    gradient.x0 = 2.0;
    gradient.y0 = 6.0;
    gradient.r0 = 0.0;
    gradient.x1 = 2.0;
    gradient.y1 = 6.0;
    gradient.r1 = 2.0;
    gradient.c0[0] = 1.0;
    gradient.c1[2] = 1.0;
    gradient.exponent = 1.0;
    gradient.extend1 = 1;
    list = qgr_display_list_create();
    CHECK(list != NULL, "create radial gradient list");
    if (list != NULL) {
        CHECK(qgr_display_list_add_gradient(list, &gradient,
                                             &gradient_index) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_clip(list, QGR_FILL_RULE_EVEN_ODD) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_draw_gradient(list, gradient_index) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build independent radial gradient display list");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "radial gradient display renders");
        if (image.pixels != NULL) {
            const uint8_t *center = image.pixels + ((4u * 8u + 3u) * 4u);
            const uint8_t *corner = image.pixels;
            CHECK(center[0] > 180u && center[2] < 75u,
                  "radial center is nearer red endpoint");
            CHECK(corner[2] > 180u && corner[0] < 75u,
                  "extended radial corner is blue");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Pure-channel red-backdrop/green-source pairs check separable modes. */
    {
        static const struct {
            QgrBlendMode mode;
            uint8_t r, g, b;
            const char *name;
        } cases[] = {
            {QGR_BLEND_SCREEN, 255u, 255u, 0u, "screen red/green is yellow"},
            {QGR_BLEND_DARKEN, 0u, 0u, 0u, "darken red/green is black"},
            {QGR_BLEND_LIGHTEN, 255u, 255u, 0u, "lighten red/green is yellow"},
            {QGR_BLEND_HARD_LIGHT, 0u, 255u, 0u, "hard-light source green stays green"},
            {QGR_BLEND_OVERLAY, 255u, 0u, 0u, "overlay red backdrop stays red"},
            {QGR_BLEND_COLOR_DODGE, 255u, 0u, 0u, "color-dodge zero channels stay red"},
            {QGR_BLEND_COLOR_BURN, 255u, 0u, 0u, "color-burn one channels stay red"},
            {QGR_BLEND_SOFT_LIGHT, 255u, 0u, 0u, "soft-light zero/one channels keep red"},
            {QGR_BLEND_DIFFERENCE, 255u, 255u, 0u, "difference red/green is yellow"},
            {QGR_BLEND_EXCLUSION, 255u, 255u, 0u, "exclusion red/green is yellow"}
        };
        size_t c;
        for (c = 0u; c < sizeof(cases) / sizeof(cases[0]); c++) {
            list = qgr_display_list_create();
            CHECK(list != NULL, "create blend-case list");
            if (list == NULL) break;
            CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_set_blend_mode(list, cases[c].mode) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build separable blend case");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == cases[c].r &&
                      image.pixels[1] == cases[c].g &&
                      image.pixels[2] == cases[c].b &&
                      image.pixels[3] == 255u,
                  cases[c].name);
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Pure-channel pairs also pin the four non-separable HSL-style modes. */
    {
        static const struct {
            QgrBlendMode mode;
            int r, g, b;
            const char *name;
        } cases[] = {
            {QGR_BLEND_HUE, 0, 130, 0, "hue takes green hue at red luminosity"},
            {QGR_BLEND_SATURATION, 255, 0, 0, "saturation keeps unit-saturated red"},
            {QGR_BLEND_COLOR, 0, 130, 0, "color takes green chroma at red luminosity"},
            {QGR_BLEND_LUMINOSITY, 255, 106, 106, "luminosity lifts red to green luminance"}
        };
        size_t c;
        for (c = 0u; c < sizeof(cases) / sizeof(cases[0]); c++) {
            list = qgr_display_list_create();
            CHECK(list != NULL, "create non-separable blend-case list");
            if (list == NULL) break;
            CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_set_blend_mode(list, cases[c].mode) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build non-separable blend case");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      abs((int)image.pixels[0] - cases[c].r) <= 1 &&
                      abs((int)image.pixels[1] - cases[c].g) <= 1 &&
                      abs((int)image.pixels[2] - cases[c].b) <= 1 &&
                      image.pixels[3] == 255u,
                  cases[c].name);
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Mixed midtones exercise every blend formula on the public pixel path. */
    {
        static const uint8_t expected[16][3] = {
            {26, 179, 153}, {20, 71, 31}, {209, 209, 173},
            {163, 143, 61}, {26, 102, 51}, {204, 179, 153},
            {227, 255, 128}, {0, 36, 0}, {41, 163, 92},
            {171, 126, 64}, {179, 76, 102}, {189, 138, 143},
            {23, 176, 150}, {204, 102, 51}, {23, 176, 150},
            {207, 105, 54}
        };
        for (i = 0u; i < 16u; i++) {
            list = qgr_display_list_create();
            CHECK(list != NULL, "create mixed-midtone blend list");
            if (list == NULL) break;
            CHECK(qgr_display_list_set_fill_color(list, 0.8, 0.4, 0.2) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_set_blend_mode(
                          list, (QgrBlendMode)i) == QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.1, 0.7, 0.6) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build mixed-midtone blend case");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == expected[i][0] &&
                      image.pixels[1] == expected[i][1] &&
                      image.pixels[2] == expected[i][2] &&
                      image.pixels[3] == 255u,
                  "mixed-midtone blend pixel matches reference");
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Translucent source colours use premultiplied alpha compositing per mode. */
    {
        static const uint8_t expected[16][3] = {
            {140, 216, 203}, {140, 217, 204}, {255, 255, 255},
            {255, 255, 255}, {140, 217, 204}, {255, 255, 255},
            {255, 255, 255}, {255, 255, 255}, {153, 255, 255},
            {255, 255, 255}, {242, 165, 178}, {242, 165, 178},
            {255, 255, 255}, {255, 255, 255}, {255, 255, 255},
            {192, 192, 192}
        };
        for (i = 0u; i < 16u; i++) {
            list = qgr_display_list_create();
            CHECK(list != NULL, "create translucent blend list");
            if (list == NULL) break;
            CHECK(qgr_display_list_set_blend_mode(list,
                                                  (QgrBlendMode)i) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_set_fill_alpha(list, 0.5) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.1, 0.7, 0.6) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build 50% mixed-colour blend over white");
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == expected[i][0] &&
                      image.pixels[1] == expected[i][1] &&
                      image.pixels[2] == expected[i][2] &&
                      image.pixels[3] == 255u,
                  "translucent blend pixel matches premultiplied reference");
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* The same translucent vector over opaque black exposes low-end values. */
    {
        static const uint8_t expected[16][3] = {
            {13, 89, 76}, {0, 0, 0}, {13, 90, 77}, {0, 0, 0},
            {0, 0, 0}, {13, 90, 77}, {0, 0, 0}, {0, 0, 0},
            {0, 51, 26}, {0, 0, 0}, {13, 90, 77}, {13, 90, 77},
            {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {65, 65, 65}
        };
        QwPdfRasterGraphicsTarget dark = target;
        dark.background = 0xFF000000u;
        for (i = 0u; i < 16u; i++) {
            list = qgr_display_list_create();
            if (list == NULL) break;
            CHECK(qgr_display_list_set_blend_mode(list,
                                                  (QgrBlendMode)i) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_set_fill_alpha(list, 0.5) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.1, 0.7, 0.6) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build translucent blend over opaque black");
            CHECK(qw_pdf_raster_graphics_display(list, &dark, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == expected[i][0] &&
                      image.pixels[1] == expected[i][1] &&
                      image.pixels[2] == expected[i][2] &&
                      image.pixels[3] == 255u,
                  "black-backdrop translucent blend matches reference");
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* A transparent target exposes premultiplied RGB plus source alpha. */
    {
        static const uint8_t expected[16][3] = {
            {13, 89, 76}, {0, 0, 0}, {13, 90, 77}, {0, 0, 0},
            {0, 0, 0}, {13, 90, 77}, {0, 0, 0}, {0, 0, 0},
            {0, 51, 26}, {0, 0, 0}, {13, 90, 77}, {13, 90, 77},
            {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {65, 65, 65}
        };
        QwPdfRasterGraphicsTarget clear = target;
        clear.background = 0x00000000u;
        for (i = 0u; i < 16u; i++) {
            list = qgr_display_list_create();
            if (list == NULL) break;
            CHECK(qgr_display_list_set_blend_mode(list,
                                                  (QgrBlendMode)i) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_set_fill_alpha(list, 0.5) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_set_fill_color(list, 0.1, 0.7, 0.6) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build translucent blend over transparent target");
            CHECK(qw_pdf_raster_graphics_display(list, &clear, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.pixels[0] == expected[i][0] &&
                      image.pixels[1] == expected[i][1] &&
                      image.pixels[2] == expected[i][2] &&
                      image.pixels[3] == 128u,
                  "transparent-target blend returns premultiplied RGB and alpha");
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Luminosity soft mask: black mask path suppresses left-half red paint. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create soft-mask list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_begin_soft_mask(list, 1) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 0.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 2.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_soft_mask(list) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build blue page with black luminosity mask and red paint");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "soft-mask display renders");
        if (image.pixels != NULL) {
            const uint8_t *masked = image.pixels;
            const uint8_t *visible = image.pixels + (7u * 4u);
            CHECK(masked[0] == 0u && masked[1] == 0u && masked[2] == 255u,
                  "black mask protects left blue pixels");
            CHECK(visible[0] == 255u && visible[1] == 0u && visible[2] == 0u,
                  "unmasked right side receives red paint");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Isolated transparency group snapshots its starting alpha/blend. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create isolated group list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_begin_group(list, 1, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 1.0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_group(list) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build blue page with 50% red isolated group");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "isolated group display renders");
        if (image.pixels != NULL) {
            const uint8_t *px = image.pixels;
            CHECK(px[0] >= 126u && px[0] <= 129u && px[1] == 0u &&
                      px[2] >= 126u && px[2] <= 129u && px[3] == 255u,
                  "50% isolated red group composites over blue to purple");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Nested isolated groups multiply their saved group alphas. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create nested isolated group list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_begin_group(list, 1, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_begin_group(list, 1, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 1.0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_group(list) == QGR_STATUS_OK &&
                  qgr_display_list_end_group(list) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build two nested 50% isolated groups over blue");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "nested isolated groups render");
        if (image.pixels != NULL) {
            const uint8_t *px = image.pixels;
            CHECK(px[0] >= 62u && px[0] <= 66u && px[1] == 0u &&
                      px[2] >= 189u && px[2] <= 193u && px[3] == 255u,
                  "nested 50% red groups give quarter-strength red over blue");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* A non-isolated knockout group replaces its previous paint coverage. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create knockout group list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_begin_group(list, 0, 1) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_alpha(list, 0.5) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_group(list) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build knockout group with overlapping translucent red and green");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "knockout group display renders");
        if (image.pixels != NULL) {
            const uint8_t *px = image.pixels;
            CHECK(px[0] == 0u && px[1] >= 126u && px[1] <= 129u &&
                      px[2] >= 126u && px[2] <= 129u && px[3] == 255u,
                  "second knockout paint removes first red and leaves teal over blue");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Alpha soft mask begins transparent and enables the painted right half. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create alpha-soft-mask list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_begin_soft_mask(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 1.0, 1.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 2.0, 4.0, 2.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_soft_mask(list) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build blue page with right-half alpha mask and red paint");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "alpha soft-mask display renders");
        if (image.pixels != NULL) {
            const uint8_t *masked = image.pixels;
            const uint8_t *visible = image.pixels + 7u * 4u;
            CHECK(masked[0] == 0u && masked[1] == 0u &&
                      masked[2] == 255u,
                  "transparent alpha-mask left keeps blue");
            CHECK(visible[0] == 255u && visible[1] == 0u &&
                      visible[2] == 0u && visible[3] == 255u,
                  "enabled alpha-mask right receives red");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* A nested luminosity mask leaves a centre window in the outer mask. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create nested-soft-mask list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 0.0, 0.0, 1.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_begin_soft_mask(list, 1) == QGR_STATUS_OK &&
                  qgr_display_list_begin_soft_mask(list, 1) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 0.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 1.0, 5.0, 2.0, 2.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_soft_mask(list) == QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_end_soft_mask(list) == QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build nested luminosity mask with centre window over blue");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "nested soft-mask display renders");
        if (image.pixels != NULL) {
            const uint8_t *window = image.pixels + (3u * 8u + 3u) * 4u;
            const uint8_t *outside = image.pixels;
            CHECK(window[0] == 255u && window[1] == 0u &&
                      window[2] == 0u && window[3] == 255u,
                  "inner mask protects centre outer-mask white window");
            CHECK(outside[0] == 0u && outside[1] == 0u &&
                      outside[2] == 255u,
                  "outer mask suppresses red outside centre window");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Blend state snapshots use the same public standalone path. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create blend list");
    if (list != NULL) {
        CHECK(qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) ==
                  QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_set_blend_mode(list, QGR_BLEND_MULTIPLY) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_set_fill_color(list, 0.0, 1.0, 0.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_rect(list, 0.0, 4.0, 4.0, 4.0) ==
                      QGR_STATUS_OK &&
                  qgr_display_list_fill(list, 0) == QGR_STATUS_OK &&
                  qgr_display_list_finish(list) == QGR_STATUS_OK,
              "build red background with multiply green rectangle");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL,
              "multiply blend display renders");
        if (image.pixels != NULL)
            CHECK(image.pixels[0] == 0u && image.pixels[1] == 0u &&
                      image.pixels[2] == 0u && image.pixels[3] == 255u,
                  "red multiply green gives opaque black");
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* Gouraud mesh resource interpolates vertex colours through the same entry. */
    {
        static const QgrGouraudVertex mesh_vertices[4] = {
            {0.0, 0.0, 1.0, 0.0, 0.0},
            {4.0, 0.0, 0.0, 0.0, 1.0},
            {0.0, 4.0, 1.0, 0.0, 0.0},
            {4.0, 4.0, 0.0, 0.0, 1.0}
        };
        static const QgrMeshTriangle mesh_triangles[2] = {
            {0u, 1u, 2u}, {2u, 1u, 3u}
        };
        QgrMeshResource mesh_resource;
        QwPdfRasterGraphicsTarget mesh_target;
        uint32_t mesh_index = 0u;
        memset(&mesh_resource, 0, sizeof(mesh_resource));
        mesh_resource.vertices = mesh_vertices;
        mesh_resource.vertex_count = 4u;
        mesh_resource.triangles = mesh_triangles;
        mesh_resource.triangle_count = 2u;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create Gorraud mesh list");
        if (list != NULL) {
            CHECK(qgr_display_list_add_mesh(list, &mesh_resource,
                                             &mesh_index) == QGR_STATUS_OK &&
                      qgr_display_list_draw_mesh(list, mesh_index) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build red-to-blue Gouraud mesh page");
            qw_pdf_raster_graphics_target_init(&mesh_target);
            mesh_target.width = 8;
            mesh_target.height = 8;
            mesh_target.scale = 2.0;
            mesh_target.origin_x = 0.0;
            mesh_target.origin_y = 4.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &mesh_target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "Gouraud mesh display renders");
            if (image.pixels != NULL) {
                const uint8_t *row = image.pixels + (4u * 8u) * 4u;
                const uint8_t *left = row;
                const uint8_t *center = row + 3u * 4u;
                const uint8_t *right = row + 7u * 4u;
                CHECK(left[0] > 210u && left[2] < 45u && left[1] == 0u,
                      "mesh left edge is vertex red");
                CHECK(right[2] > 210u && right[0] < 45u && right[1] == 0u,
                      "mesh right edge is vertex blue");
                CHECK(center[0] >= 80u && center[0] <= 180u &&
                          center[2] >= 80u && center[2] <= 180u &&
                          center[1] <= 4u,
                      "mesh interior blends red and blue");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Borrowed Gouraud vertex/triangle arrays remain live through rendering. */
    {
        static const QgrGouraudVertex bv[4] = {
            {0.0, 0.0, 1.0, 0.0, 0.0}, {4.0, 0.0, 0.0, 0.0, 1.0},
            {0.0, 4.0, 1.0, 0.0, 0.0}, {4.0, 4.0, 0.0, 0.0, 1.0}
        };
        static const QgrMeshTriangle bt[2] = {{0u, 1u, 2u}, {2u, 1u, 3u}};
        QgrMeshResource br;
        QwPdfRasterGraphicsTarget btarget;
        uint32_t bi = 0u;
        memset(&br, 0, sizeof(br));
        br.vertices = bv; br.vertex_count = 4u;
        br.triangles = bt; br.triangle_count = 2u;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create borrowed-mesh list");
        if (list != NULL) {
            CHECK(qgr_display_list_add_mesh_borrowed(list, &br, &bi) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_draw_mesh(list, bi) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build borrowed Gouraud mesh");
            qw_pdf_raster_graphics_target_init(&btarget);
            btarget.width = 8; btarget.height = 8;
            btarget.scale = 2.0; btarget.origin_y = 4.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &btarget, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "borrowed mesh renders");
            if (image.pixels != NULL) {
                const uint8_t *row = image.pixels + (4u * 8u) * 4u;
                const uint8_t *mid = row + 3u * 4u;
                CHECK(row[0] > 210u && row[2] < 45u &&
                          row[7u * 4u + 2u] > 210u &&
                          row[7u * 4u] < 45u,
                      "borrowed mesh preserves red/blue edges");
                CHECK(mid[0] >= 80u && mid[0] <= 180u &&
                          mid[2] >= 80u && mid[2] <= 180u,
                      "borrowed mesh interpolates purple interior");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Upscaled borrowed RGB image exercises sampling and edge extrapolation. */
    {
        static const uint8_t ramp[6] = {255u, 0u, 0u, 0u, 0u, 255u};
        QgrImageResource ramp_resource;
        QwPdfRasterGraphicsTarget ramp_target;
        uint32_t ramp_index = 0u;
        memset(&ramp_resource, 0, sizeof(ramp_resource));
        ramp_resource.data = (void *)ramp;
        ramp_resource.size = sizeof(ramp);
        ramp_resource.media_type = "application/octet-stream";
        ramp_resource.width = 2u;
        ramp_resource.height = 1u;
        ramp_resource.bits_per_component = 8u;
        ramp_resource.color_components = 3u;
        list = qgr_display_list_create();
        CHECK(list != NULL, "create sampling list");
        if (list != NULL) {
            CHECK(qgr_display_list_add_image_borrowed(list, &ramp_resource,
                                                       &ramp_index) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_draw_image(list, ramp_index, 0.0, 0.0, 4.0,
                                                  4.0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "build stretched red-to-blue RGB image page");
            qw_pdf_raster_graphics_target_init(&ramp_target);
            ramp_target.width = 8;
            ramp_target.height = 8;
            ramp_target.scale = 2.0;
            ramp_target.origin_x = 0.0;
            ramp_target.origin_y = 4.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &ramp_target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "sampled image page renders");
            if (image.pixels != NULL) {
                const uint8_t *left = image.pixels + (7u * 8u) * 4u;
                const uint8_t *right = left + 7u * 4u;
                const uint8_t *mid = left + 3u * 4u;
                const uint8_t *right_begin = left + 4u * 4u;
                CHECK(left[0] > 210u && left[2] < 45u && left[3] == 255u,
                      "left image edge samples red endpoint");
                CHECK(right[2] > 210u && right[0] < 45u && right[3] == 255u,
                      "right image edge samples blue endpoint");
                CHECK(mid[0] > 210u && mid[2] < 45u,
                      "left interior retains nearest red sample");
                CHECK(right_begin[2] > 210u && right_begin[0] < 45u,
                      "right region begins at blue sample without blending");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }

    /* Finite negative origins pan the caller coordinate space into view. */
    {
        QwPdfRasterGraphicsTarget panned;
        QgrDisplayList *pan_list = qgr_display_list_create();
        CHECK(pan_list != NULL, "create panned list");
        if (pan_list != NULL) {
            CHECK(qgr_display_list_set_fill_color(pan_list, 1.0, 0.0, 0.0) ==
                      QGR_STATUS_OK &&
                      qgr_display_list_rect(pan_list, 0.0, 0.0, 2.0, 2.0) ==
                          QGR_STATUS_OK &&
                      qgr_display_list_fill(pan_list, 0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(pan_list) == QGR_STATUS_OK,
                  "build small red rectangle for negative-origin pan");
            qw_pdf_raster_graphics_target_init(&panned);
            panned.width = 4; panned.height = 4;
            panned.scale = 1.0;
            panned.origin_x = -2.0; panned.origin_y = 2.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(pan_list, &panned, &image) ==
                      QW_STATUS_OK && image.pixels != NULL,
                  "negative-origin target renders");
            if (image.pixels != NULL) {
                CHECK(image.pixels[0] == 255u && image.pixels[1] == 255u &&
                          image.pixels[2] == 255u,
                      "panned-out top-left stays white");
                CHECK(image.pixels[2u * 4u] == 255u &&
                          image.pixels[2u * 4u + 1u] == 0u &&
                          image.pixels[2u * 4u + 2u] == 0u,
                      "panned-in top-right pixel is red");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(pan_list);
        }
    }

    /* A finished command-less list still paints the target background. */
    list = qgr_display_list_create();
    CHECK(list != NULL, "create empty Graphics list");
    if (list != NULL) {
        size_t non_white = 0u;
        CHECK(qgr_display_list_finish(list) == QGR_STATUS_OK,
              "finish empty Graphics list");
        CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                  QW_STATUS_OK && image.pixels != NULL &&
                  image.width == 8 && image.height == 8,
              "empty Graphics list renders default background");
        if (image.pixels != NULL) {
            for (i = 0u; i < 64u * 4u; i++)
                if (image.pixels[i] != 255u) non_white++;
            CHECK(non_white == 0u, "empty display fills opaque white target");
        }
        qw_pdf_raster_image_free(&image);
        qgr_display_list_destroy(list);
        list = NULL;
    }

    /* A real PDF producer feeds the same public standalone Graphics consumer. */
    {
        const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
        char path[1024];
        QwPdfViewDoc *doc = NULL;
        QwPdfViewPageInfo page_info;
        QwPdfRasterOptions options;
        QwPdfRasterImage legacy;
        QgrDisplayList *pdf_graphics = NULL;
        image.pixels = NULL;
        (void)snprintf(path, sizeof(path), "%s/%s",
                       dir != NULL ? dir : "raster/tests/data/pdf",
                       "fill-rect.pdf");
        CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK &&
                  doc != NULL,
              "open real PDF fixture for standalone producer route");
        if (doc != NULL) {
            memset(&page_info, 0, sizeof(page_info));
            qw_pdf_raster_options_init(&options);
            options.scale = 1.25;
            memset(&legacy, 0, sizeof(legacy));
            CHECK(qw_pdf_view_page_info(doc, 0u, &page_info) == QW_STATUS_OK &&
                      qw_pdf_raster_page(doc, 0u, &options, &legacy) ==
                          QW_STATUS_OK &&
                      legacy.pixels != NULL,
                  "render PDF fixture through legacy real source route");
            CHECK(qw_pdf_render_page_to_graphics(doc, 0u, QW_PDF_PURPOSE_VIEW,
                                                  &pdf_graphics, NULL) ==
                      QW_STATUS_OK && pdf_graphics != NULL,
                  "real PDF producer yields public Graphics display list");
            if (pdf_graphics != NULL && legacy.pixels != NULL) {
                qw_pdf_raster_graphics_target_init(&target);
                target.width = legacy.width;
                target.height = legacy.height;
                target.scale = 1.25;
                target.origin_x = page_info.crop_box.x0;
                target.origin_y = page_info.crop_box.y1;
                memset(&image, 0, sizeof(image));
                CHECK(qw_pdf_raster_graphics_display(pdf_graphics, &target,
                                                       &image) ==
                          QW_STATUS_OK && image.pixels != NULL,
                      "standalone Graphics entry consumes real PDF Graphics list");
                CHECK(image.width == legacy.width &&
                          image.height == legacy.height &&
                          image.bytes == legacy.bytes &&
                          image.pixels != NULL &&
                          memcmp(image.pixels, legacy.pixels, image.bytes) == 0,
                      "standalone Graphics PDF pixels equal legacy PDF route");
                qw_pdf_raster_image_free(&image);
            }
            qgr_display_list_destroy(pdf_graphics);
            qw_pdf_raster_image_free(&legacy);
            qw_pdf_view_close(doc);
        }
    }

    printf("pdf_raster_graphics_standalone_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
