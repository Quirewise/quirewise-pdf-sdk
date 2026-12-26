/*
 * Verify whole-page fallback when text replay is explicitly disabled despite
 * a successful public Graphics conversion. Pattern acceptance lives in
 * pdf_raster_graphics_test and pdf_raster_graphics_pattern_test.
 */
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"
#ifndef QW_RASTER_TEST_NO_PRIVATE_SWITCH
#include "../src/pdf_raster_private.h"
#endif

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
            fprintf(stderr, "graphics_fallback: %s\n", message);              \
        }                                                                      \
    } while (0)

static int stats_get(QwPdfRasterGraphicsStats *stats) {
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    return qw_pdf_raster_graphics_stats_get(stats) == QW_STATUS_OK;
}

static void open_page(const char *dir, const char *name,
                      QwPdfViewDoc **out_doc) {
    char path[1024];
    (void)snprintf(path, sizeof(path), "%s/%s", dir, name);
    *out_doc = NULL;
    CHECK(qw_pdf_view_open_file(path, NULL, out_doc, NULL) == QW_STATUS_OK &&
              *out_doc != NULL,
          "open PDF fixture");
}

static void check_accepted_page(const char *dir) {
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.25;
    open_page(dir, "fill-rect.pdf", &doc);
    if (doc == NULL) return;
    qw_pdf_raster_graphics_reset_stats();
    CHECK(stats_get(&stats) && stats.enabled == 1 &&
              stats.attempts == 0u && stats.accepted == 0u &&
              stats.fallbacks == 0u && stats.commands == 0u,
          "reset yields clean enabled route counters");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK &&
              image.pixels != NULL && image.width > 0 &&
              image.height > 0 &&
              image.bytes == (size_t)image.width *
                                  (size_t)image.height * 4u,
          "accepted page renders a full image");
    CHECK(stats_get(&stats) && stats.attempts == 1u &&
              stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u && stats.images == 0u &&
              stats.borrowed_images == 0u,
          "accepted page is observed as Graphics route only");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void check_default_text_page(const char *dir) {
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    QwStatus status;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.25;
    open_page(dir, "clip-runs.pdf", &doc);
    if (doc == NULL) return;
    qw_pdf_raster_graphics_reset_stats();
    status = qw_pdf_raster_page(doc, 0u, &options, &image);
    CHECK(status == QW_STATUS_OK && image.pixels != NULL &&
              image.width > 0 && image.height > 0,
          "default text page renders a complete image");
    CHECK(stats_get(&stats) && stats.enabled == 1 &&
              stats.attempts == 1u && stats.accepted == 1u &&
              stats.fallbacks == 0u && stats.commands > 0u,
          "clip text replay is accepted without a test switch");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

#ifndef QW_RASTER_TEST_NO_PRIVATE_SWITCH
static void check_fallback_page(const char *dir, const char *name,
                                int expect_text) {
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageInfo page;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QgrDisplayList *graphics = NULL;
    QwPdfRasterGraphicsStats stats;
    QwStatus status;
    memset(&image, 0, sizeof(image));
    memset(&page, 0, sizeof(page));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.25;
    open_page(dir, name, &doc);
    if (doc == NULL) return;
    CHECK(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK,
          "query page geometry for rejected sample");
    status = qw_pdf_render_page_to_graphics(doc, 0u, QW_PDF_PURPOSE_VIEW,
                                             &graphics, NULL);
    if (expect_text) {
        size_t i, deferred = 0, committed = 0, glyphs = 0;
        CHECK(status == QW_STATUS_OK && graphics &&
              qgr_display_list_is_finished(graphics) &&
              qgr_display_list_image_count(graphics) == 0,
              "split text is exported as a finished image-free list");
        for (i = 0; graphics && i < qgr_display_list_command_count(graphics); ++i) {
            const QgrDisplayCommand *cmd = qgr_display_list_command_at(graphics, i);
            if (cmd && cmd->kind == QGR_COMMAND_DRAW_GLYPHS) {
                const QgrGlyphRun *run = cmd->data.glyph_run;
                CHECK(run && run->paint_mode == QGR_TEXT_CLIP,
                      "clip-only text retains its mode");
                if (!run) continue;
                glyphs += run->glyph_count;
                if (run->flags & QGR_GLYPH_RUN_FLAG_DEFER_CLIP) ++deferred;
                else ++committed;
            }
        }
        CHECK(glyphs == 6 && deferred > 0 && committed == 2,
              "six outlines accumulate into two independent clips");
    } else {
        CHECK(status == QW_STATUS_ERR_UNSUPPORTED && graphics == NULL,
              "unsupported pattern rejects producer without partial list");
    }
    qgr_display_list_destroy(graphics);
    qw_pdf_raster_graphics_reset_stats();
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK &&
              image.pixels != NULL && image.width > 0 &&
              image.height > 0 &&
              image.bytes == (size_t)image.width *
                                  (size_t)image.height * 4u &&
              image.truncated == 0 &&
              !(image.width == 1 && image.height == 1),
          "fallback renders one complete page image");
    CHECK(stats_get(&stats) && stats.enabled == 1 &&
              stats.attempts == 1u && stats.accepted == 0u &&
              stats.fallbacks == 1u && stats.commands == 0u &&
              stats.images == 0u && stats.borrowed_images == 0u,
          "rejected page reports one whole-page fallback with no partial work");
    if (image.pixels != NULL) {
        double expected_w =
            (page.crop_box.x1 - page.crop_box.x0) * options.scale *
            (page.user_unit > 0.0 ? page.user_unit : 1.0);
        double expected_h =
            (page.crop_box.y1 - page.crop_box.y0) * options.scale *
            (page.user_unit > 0.0 ? page.user_unit : 1.0);
        int rotated = page.rotation == 90 || page.rotation == 270;
        double want_w = rotated ? expected_h : expected_w;
        double want_h = rotated ? expected_w : expected_h;
        int ok_w = image.width == (int)want_w ||
                   image.width == (int)(want_w + 1.0);
        int ok_h = image.height == (int)want_h ||
                   image.height == (int)(want_h + 1.0);
        CHECK(ok_w && ok_h, "fallback image keeps full page dimensions");
        if (!expect_text) {
            size_t i, red = 0;
            for (i = 0; i + 3 < image.bytes; i += 4) {
                const uint8_t *p = image.pixels + i;
                if (p[0] == 255 && !p[1] && !p[2] && p[3] == 255) ++red;
            }
            CHECK(red == 125u * 75u && image.bytes == 4 * red,
                  "OCG fallback covers every pixel across fractional tile boundaries");
        }
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}
#endif

int main(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    QwPdfRasterGraphicsStats stats;
    QwPdfRasterGraphicsStats bad;
    if (dir == NULL) dir = "raster/tests/data/pdf";
    CHECK(qw_pdf_raster_graphics_stats_get(NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL stats rejected");
    memset(&bad, 0, sizeof(bad));
    bad.struct_size = sizeof(bad) - 1u;
    CHECK(qw_pdf_raster_graphics_stats_get(&bad) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "wrong stats struct_size rejected");
    check_accepted_page(dir);
    check_default_text_page(dir);
#ifndef QW_RASTER_TEST_NO_PRIVATE_SWITCH
    qw_raster_graphics_set_text_enabled(0);
    check_fallback_page(dir, "clip-runs.pdf", 1);
#endif
    qw_pdf_raster_graphics_reset_stats();
    CHECK(stats_get(&stats) && stats.enabled == 1 &&
              stats.attempts == 0u && stats.accepted == 0u &&
              stats.fallbacks == 0u && stats.commands == 0u &&
              stats.images == 0u && stats.borrowed_images == 0u,
          "reset clears counters and preserves enabled state");
    printf("pdf_raster_graphics_fallback_observe_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
