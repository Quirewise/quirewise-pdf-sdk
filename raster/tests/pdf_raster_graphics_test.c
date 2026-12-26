/*
 * Production Graphics-consumer test for Raster.
 *
 * With QUIREWISE_PDF_USE_GRAPHICS, supported PDF display lists are translated
 * into QgrDisplayList and replayed by pdf_raster_graphics.c. This test compares
 * that route byte-for-byte with the legacy PDF op executor in the same binary
 * (enabled flag is a private diagnostic), checks accepted/fallback counters
 * and verifies that unsupported pages fall back transactionally.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#include "../src/pdf_raster_private.h"

static int checks;
static int failures;
static uint64_t generic_mask_hits;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "pdf_raster_graphics_test: %s\n", message);       \
        }                                                                      \
    } while (0)

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    (void)snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static uint64_t pixels_fnv(const QwPdfRasterImage *image) {
    uint64_t hash = UINT64_C(1469598103934665603);
    size_t i;
    if (image == NULL || image->pixels == NULL) return 0u;
    for (i = 0u; i < image->bytes; ++i) {
        hash ^= image->pixels[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static QwStatus render_fixture_scale(const QwPdfViewDoc *doc,
                                     QwPdfRasterImage *image, double scale) {
    QwPdfRasterOptions options;
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    return qw_pdf_raster_page(doc, 0u, &options, image);
}

static QwStatus render_fixture(const QwPdfViewDoc *doc,
                               QwPdfRasterImage *image) {
    return render_fixture_scale(doc, image, 1.25);
}

static int graphics_hash_equal_for_scale(const QwPdfRasterImage *legacy,
                                         const QwPdfRasterImage *graphics);

static void compare_text_at_scale(const char *name, double scale) {
    QwPdfViewDoc *doc = open_fixture(name);
    QwPdfRasterImage legacy, graphics;
    QwRasterGraphicsStats stats;
    CHECK(doc != NULL, "scaled text fixture opens");
    if (doc == NULL) return;
    memset(&legacy, 0, sizeof(legacy));
    memset(&graphics, 0, sizeof(graphics));
    qw_raster_graphics_set_enabled(0);
    CHECK(render_fixture_scale(doc, &legacy, scale) == QW_STATUS_OK,
          "scaled text legacy render succeeds");
    qw_raster_graphics_set_enabled(1);
    qw_raster_graphics_reset_stats();
    CHECK(render_fixture_scale(doc, &graphics, scale) == QW_STATUS_OK,
          "scaled text generic render succeeds");
    qw_raster_graphics_stats(&stats);
    CHECK(stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u &&
              graphics_hash_equal_for_scale(&legacy, &graphics),
          "scaled real text is byte-identical and uses glyph commands");
    qw_pdf_raster_image_free(&legacy);
    qw_pdf_raster_image_free(&graphics);
    qw_pdf_view_close(doc);
}

static int graphics_hash_equal_for_scale(const QwPdfRasterImage *legacy,
                                         const QwPdfRasterImage *graphics) {
    return pixels_fnv(legacy) == pixels_fnv(graphics) &&
           legacy->width == graphics->width &&
           legacy->height == graphics->height &&
           legacy->bytes == graphics->bytes &&
           legacy->ops_applied == graphics->ops_applied &&
           legacy->ops_skipped == graphics->ops_skipped;
}

static void compare_fixture(const char *name, int expect_graphics) {
    QwPdfViewDoc *doc = open_fixture(name);
    QwPdfRasterImage legacy;
    QwPdfRasterImage graphics;
    QwRasterGraphicsStats stats;
    uint64_t legacy_hash;
    uint64_t graphics_hash;
    char message[256];
    CHECK(doc != NULL, "fixture opens");
    if (doc == NULL) return;

    qw_raster_graphics_set_enabled(0);
    qw_raster_graphics_reset_stats();
    memset(&legacy, 0, sizeof(legacy));
    CHECK(render_fixture(doc, &legacy) == QW_STATUS_OK,
          "legacy executor renders fixture");
    qw_raster_graphics_stats(&stats);
    CHECK(!stats.enabled && stats.attempts == 0u && stats.accepted == 0u,
          "disabled Graphics route does not attempt translation");
    legacy_hash = pixels_fnv(&legacy);
    if (strcmp(name, "glyph-long.pdf") == 0) qw_glyph_cache_release();
    {
        QwGlyphCacheStats cache_before = {0};
        QwGlyphCacheStats cache_after = {0};

        qw_glyph_cache_stats(&cache_before);
        qw_raster_graphics_set_enabled(1);
        qw_raster_graphics_reset_stats();
        memset(&graphics, 0, sizeof(graphics));
        CHECK(render_fixture(doc, &graphics) == QW_STATUS_OK,
              "Graphics-enabled route renders fixture");
        qw_raster_graphics_stats(&stats);
        qw_glyph_cache_stats(&cache_after);
        if (cache_after.mask_hits > cache_before.mask_hits)
            generic_mask_hits += cache_after.mask_hits - cache_before.mask_hits;
        graphics_hash = pixels_fnv(&graphics);
    }
    (void)snprintf(message, sizeof(message),
                   "%s: Graphics and legacy pixels/ops are identical", name);
    CHECK(graphics_hash == legacy_hash &&
              graphics.width == legacy.width &&
              graphics.height == legacy.height &&
              graphics.bytes == legacy.bytes &&
              graphics.ops_applied == legacy.ops_applied &&
              graphics.ops_skipped == legacy.ops_skipped,
          message);
    if (expect_graphics) {
        (void)snprintf(message, sizeof(message),
                       "%s: supported page is accepted by Graphics route", name);
        CHECK(stats.enabled && stats.attempts == 1u &&
                  stats.accepted == 1u && stats.fallbacks == 0u &&
                  (stats.commands > 0u ||
                   (strcmp(name, "text-type3-invisible.pdf") == 0 &&
                    stats.commands == 0u)) &&
                  stats.borrowed_images == stats.images,
              message);
    } else {
        (void)snprintf(message, sizeof(message),
                       "%s: unsupported page falls back transactionally", name);
        CHECK(stats.enabled && stats.attempts == 1u &&
                  stats.accepted == 0u && stats.fallbacks == 1u &&
                  stats.commands == 0u && stats.images == 0u &&
                  stats.borrowed_images == 0u,
              message);
    }
    printf("graphics_route %s: accepted=%llu fallbacks=%llu commands=%zu "
           "images=%zu borrowed=%zu hash=%llu legacy_hash=%llu ops=%zu/%zu legacy_ops=%zu/%zu\n",
           name, (unsigned long long)stats.accepted,
           (unsigned long long)stats.fallbacks, stats.commands, stats.images,
           stats.borrowed_images, (unsigned long long)graphics_hash,
           (unsigned long long)legacy_hash, graphics.ops_applied,
           graphics.ops_skipped, legacy.ops_applied, legacy.ops_skipped);
    qw_pdf_raster_image_free(&legacy);
    qw_pdf_raster_image_free(&graphics);
    qw_pdf_view_close(doc);
}

static void check_text_document(QwPdfViewDoc *doc, const char *name,
                                double scale, int expect_hits) {
    QwPdfRasterOptions options;
    QwPdfRasterImage cold = {0};
    QwPdfRasterDiagnostics first = {0};
    QwGlyphCacheStats before = {0};
    int pass;
    CHECK(doc != NULL, name);
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    qw_glyph_cache_release();
    qw_glyph_cache_reset_stats();
    for (pass = 0; pass < 3; ++pass) {
        QwPdfRasterImage image = {0};
        QwPdfRasterDiagnostics diag = {0};
        QwRasterGraphicsStats stats = {0};
        qw_raster_graphics_set_enabled(pass != 2);
        qw_raster_graphics_reset_stats();
        if (pass == 2) qw_glyph_cache_release();
        CHECK(qw_pdf_raster_page_for_purpose(doc, 0, QW_PDF_PURPOSE_VIEW,
                                              &options, &image, &diag) ==
                  QW_STATUS_OK && image.pixels, name);
        qw_raster_graphics_stats(&stats);
        CHECK(pass == 2 ? stats.attempts == 0 :
              (stats.accepted == 1 && stats.fallbacks == 0), name);
        if (pass == 0) {
            if (strcmp(name, "clip-runs.pdf") == 0 && scale == 1.0) {
                CHECK(image.width == 120 && image.height == 80 && image.pixels &&
                      image.bytes == 120u * 80u * 4u &&
                      memcmp(image.pixels, image.pixels + image.bytes / 2,
                             image.bytes / 2) == 0 &&
                      image.pixels[(20 * 120 + 15) * 4] == 0 &&
                      image.pixels[(20 * 120 + 35) * 4] == 0 &&
                      image.pixels[(20 * 120 + 75) * 4] == 0 &&
                      image.pixels[(20 * 120 + 119) * 4] == 255,
                      "split TJ/Tj clips union three glyphs and match one run");
            }
            if (strncmp(name, "color Tr", 8) == 0 && image.pixels) {
                size_t j, red = 0, green = 0, blue = 0;
                int mode = name[8] - '0';
                for (j = 0; j + 3 < image.bytes; j += 4) {
                    const uint8_t *p = image.pixels + j;
                    red += p[0] > 200 && p[1] < 50 && p[2] < 50;
                    green += p[0] < 50 && p[1] > 200 && p[2] < 50;
                    blue += p[0] < 50 && p[1] < 50 && p[2] > 200;
                }
                CHECK((red > 0) == (mode == 5 || mode == 6), name);
                CHECK((green > 0) == (mode == 4 || mode == 6), name);
                CHECK(blue > 0 && blue < image.bytes / 16, name);
            }
            cold = image;
            first = diag;
            qw_glyph_cache_stats(&before);
            continue;
        }
        if (pass == 1 && expect_hits) {
            QwGlyphCacheStats after;
            qw_glyph_cache_stats(&after);
            CHECK(before.outline_parses > 0 &&
                  after.outline_parses == before.outline_parses &&
                  after.outline_hits > before.outline_hits &&
                  after.mask_hits > before.mask_hits, name);
        }
        CHECK(cold.pixels && image.pixels && cold.bytes == image.bytes &&
              memcmp(cold.pixels, image.pixels, cold.bytes) == 0, name);
        printf("replay %s pass=%d drawn=%zu/%zu substituted=%zu/%zu pixels=%d\n",
               name, pass, first.text_glyphs_drawn, diag.text_glyphs_drawn,
               first.text_glyphs_substituted, diag.text_glyphs_substituted,
               cold.pixels && image.pixels && cold.bytes == image.bytes &&
               memcmp(cold.pixels, image.pixels, cold.bytes) == 0);
        CHECK(first.text_glyphs_drawn == diag.text_glyphs_drawn &&
              first.text_glyphs_substituted == diag.text_glyphs_substituted &&
              first.text_glyphs_missing == diag.text_glyphs_missing &&
              first.text_missing_unmapped == diag.text_missing_unmapped &&
              first.text_missing_no_glyph == diag.text_missing_no_glyph &&
              first.text_glyphs_unknown == diag.text_glyphs_unknown &&
              first.text_ops_with_missing == diag.text_ops_with_missing &&
              first.text_ops_with_substitution == diag.text_ops_with_substitution,
              name);
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_raster_image_free(&cold);
    qw_pdf_view_close(doc);
    qw_raster_graphics_set_enabled(1);
}

static void check_text_replay(const char *name, double scale, int expect_hits) {
    check_text_document(open_fixture(name), name, scale, expect_hits);
}

/* Vary only Tr in the two clipping objects. Keep stream lengths and xrefs. */
static void check_clip_modes(void) {
    char path[1024];
    unsigned char data[4096];
    size_t size, i, offsets[2], found = 0;
    int mode;
    FILE *input;
    (void)snprintf(path, sizeof(path), "%s/clip-runs.pdf", data_dir());
    input = fopen(path, "rb");
    CHECK(input != NULL, "open clip mode template");
    if (!input) return;
    size = fread(data, 1, sizeof(data), input);
    fclose(input);
    for (i = 0; i + 4 <= size; ++i) {
        if (memcmp(data + i, "7 Tr", 4) == 0) {
            if (found < 2) offsets[found] = i;
            ++found;
        }
    }
    CHECK(size < sizeof(data) && found == 2, "two clip operators in template");
    if (size == sizeof(data) || found != 2) return;
    for (mode = 4; mode <= 7; ++mode) {
        char label[32];
        QwPdfViewDoc *doc = NULL;
        data[offsets[0]] = data[offsets[1]] = (unsigned char)('0' + mode);
        (void)snprintf(label, sizeof(label), "Tr%d split clip", mode);
        CHECK(qw_pdf_view_open_memory(data, size, NULL, &doc, NULL) ==
                  QW_STATUS_OK, label);
        check_text_document(doc, label, 1.25, 0);
    }
    /* Leave the top half visible to distinguish the glyph's paint from
     * the subsequent blue rectangle, which must only reach the interior. */
    for (i = 0; i + 145 + 10 <= size; ++i) {
        if (memcmp(data + i, "q BT /F1", 8) == 0 &&
            memcmp(data + i + 145, "\nendstream", 10) == 0) break;
    }
    CHECK(i + 145 + 10 <= size, "clip template has the expected stream");
    if (i + 145 + 10 > size) return;
    for (mode = 4; mode <= 7; ++mode) {
        char label[32], stream[145];
        QwPdfViewDoc *doc = NULL;
        int len = snprintf(stream, sizeof(stream),
            "1 0 0 RG 0 1 0 rg 2 w BT /F1 30 Tf %d Tr 0 45 Td "
            "<0001> Tj <0002> Tj ET 0 0 1 rg 0 0 120 60 re f", mode);
        if (len <= 0 || (size_t)len >= sizeof(stream)) {
            CHECK(0, "colored clip fits the template");
            return;
        }
        memset(data + i, ' ', 145);
        memcpy(data + i, stream, (size_t)len);
        data[i + 144] = '\n';
        (void)snprintf(label, sizeof(label), "color Tr%d", mode);
        CHECK(qw_pdf_view_open_memory(data, size, NULL, &doc, NULL) ==
                  QW_STATUS_OK, label);
        check_text_document(doc, label, 1.0, 0);
    }
}

int main(void) {
    static const char *supported[] = {
        "fill-rect.pdf",       "bezier-circle.pdf", "clip-fill.pdf",
        "stroke-line.pdf",     "image-raw.pdf",
        "image-dct-decode.pdf", "image-decode-flip.pdf", "image-smask.pdf",
        "rotate-content.pdf",  "blend-multiply.pdf", "shading-axial.pdf",
        "shading-radial.pdf",  "mesh-gouraud.pdf", "soft-mask.pdf",
        "nested-soft-mask.pdf", "nested-soft-mask-alpha.pdf",
        "nested-soft-mask-triple.pdf", "nested-soft-mask-depth16.pdf",
        "form-group-plain.pdf", "form-group-iso.pdf",
        "form-group-knockout.pdf", "nested-group.pdf",
        "nested-group-depth8.pdf", "indexed-icc-group.pdf",
        "form-text-truetype.pdf", "glyph-position.pdf", "text-repeated.pdf",
        "text-truetype.pdf", "text-lines.pdf", "glyph-long.pdf",
        "glyph-state.pdf", "glyph-stroke.pdf", "text-fill-stroke.pdf",
        "text-modes.pdf", "text-type0-cff.pdf", "glyph-cff-scale.pdf",
        "glyph-cff-skew.pdf", "cff-text.pdf", "text-type3.pdf",
        "glyph-type3-state.pdf", "text-type3-invisible.pdf",
        "text-type0.pdf", "text-differences.pdf", "glyph-forms.pdf",
        "glyph-signed.pdf", "clip-runs.pdf", "glyph-winding.pdf",
        "ocg-pattern.pdf"
    };
    static const char *unsupported[] = {
        "nested-soft-mask-depth17.pdf",
        "soft-mask-cycle.pdf", "nested-group-depth9.pdf"
    };
    size_t i;

    qw_raster_graphics_set_text_enabled(1);
    {
        QwPdfViewDoc *doc = open_fixture("glyph-long.pdf");
        QwPdfRasterImage image;
        QwRasterGraphicsStats stats;
        memset(&image, 0, sizeof(image));
        qw_raster_graphics_set_enabled(1);
        qw_raster_graphics_reset_stats();
        CHECK(doc != NULL && render_fixture_scale(doc, &image, 1.0) == QW_STATUS_OK,
              "generic-first cold render completes");
        qw_raster_graphics_stats(&stats);
        CHECK(stats.accepted == 1u && stats.fallbacks == 0u &&
                  image.bytes == 38400u &&
                  pixels_fnv(&image) == UINT64_C(11896624096110736899),
              "generic-first scale1 long render matches legacy pixels");
        qw_pdf_raster_image_free(&image);
        if (doc != NULL) qw_pdf_view_close(doc);
    }
    for (i = 0u; i < sizeof(supported) / sizeof(supported[0]); ++i) {
        compare_fixture(supported[i], 1);
    }
    for (i = 0u; i < sizeof(unsupported) / sizeof(unsupported[0]); ++i) {
        compare_fixture(unsupported[i], 0);
    }
    check_clip_modes();
    check_text_replay("clip-runs.pdf", 1.0, 0);
    check_text_replay("glyph-winding.pdf", 1.0, 0);
    check_text_replay("glyph-stroke.pdf", 4.0, 1);
    check_text_replay("text-type0-cff.pdf", 4.0, 1);
    check_text_replay("textlayout/std14-helvetica-16.pdf", 1.0, 1);
    check_text_replay("textlayout/std14-symbol-unmapped.pdf", 1.0, 0);
    check_text_replay("textlayout/cjk-gaps.pdf", 1.0, 0);
    compare_text_at_scale("text-truetype.pdf", 0.75);
    compare_text_at_scale("text-truetype.pdf", 2.0);
    compare_text_at_scale("glyph-long.pdf", 2.0);
    compare_text_at_scale("text-type0-cff.pdf", 2.0);
    compare_text_at_scale("glyph-stroke.pdf", 2.0);
    compare_text_at_scale("text-modes.pdf", 2.0);
    compare_text_at_scale("glyph-cff-scale.pdf", 2.0);
    compare_text_at_scale("glyph-cff-skew.pdf", 2.0);
    compare_text_at_scale("text-type0-cff.pdf", 0.75);
    CHECK(generic_mask_hits > 0u,
          "generic glyph fills reuse legacy coverage masks through shared keys");
    qw_raster_graphics_set_enabled(1);
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_graphics_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_graphics_test: %d checks passed\n", checks);
    return 0;
}
