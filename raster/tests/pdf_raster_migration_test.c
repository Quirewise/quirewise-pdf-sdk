/* Migration tests: W area coverage, resampling, automatic glyph hinting
 * and cache behaviour, plus the JBIG2 page-clip integration path. */
#define QW_RASTER_TEST_NAME "pdf_raster_migration_test"

#include "pdf_raster_test_util.h"

#include <math.h>

static char *write_content_pdf(const char *content, const char *stem) {
    static char path[512];
    char objects[4][1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[4];
    long xref;
    size_t i;

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-%s.pdf", dir, stem);
    snprintf(objects[0], sizeof(objects[0]),
             "<< /Type /Catalog /Pages 2 0 R >>");
    snprintf(objects[1], sizeof(objects[1]),
             "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2], sizeof(objects[2]),
             "<< /Type /Page /Parent 2 0 R /MediaBox [20 30 220 330] "
             "/CropBox [20 30 220 330] /Contents 4 0 R "
             "/Resources << >> >>");
    snprintf(objects[3], sizeof(objects[3]),
             "<< /Length %u >>\nstream\n%s\nendstream",
             (unsigned)strlen(content), content);

    file = fopen(path, "wb");
    if (file == NULL) return NULL;
    fputs("%PDF-1.4\n", file);
    for (i = 0u; i < 4u; ++i) {
        offsets[i] = ftell(file);
        fprintf(file, "%u 0 obj\n%s\nendobj\n", (unsigned)(i + 1u), objects[i]);
    }
    xref = ftell(file);
    fputs("xref\n0 5\n0000000000 65535 f \n", file);
    for (i = 0u; i < 4u; ++i) {
        fprintf(file, "%010ld 00000 n \n", offsets[i]);
    }
    fprintf(file, "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
            xref);
    fclose(file);
    return path;
}

/* Exact byte comparison of a region against the same-position crop of a full
 * page render. */
static int region_equals_crop(const QwPdfRasterImage *region,
                              const QwPdfRasterImage *full, int left, int top) {
    int row;

    if (left < 0 || top < 0 || left + region->width > full->width ||
        top + region->height > full->height) {
        return 0;
    }
    for (row = 0; row < region->height; ++row) {
        const uint8_t *a =
            region->pixels + (size_t)row * (size_t)region->width * 4u;
        const uint8_t *b = full->pixels +
                           ((size_t)(top + row) * (size_t)full->width +
                            (size_t)left) *
                               4u;
        if (memcmp(a, b, (size_t)region->width * 4u) != 0) {
            return 0;
        }
    }
    return 1;
}

static void test_path_coverage(void) {
    /* CropBox [20 30 220 330], one device pixel per point. */
    const char *content =
        "30.25 310.25 10 10 re f\n"
        "q 50.25 310.25 10 10 re W n 40 300 30 30 re f Q\n"
        "70 310 m 71 311 l 70 311 l 71 310 l h f*\n"
        "0.25 w 80 310.5 m 100 310.5 l 80 310.5 l S\n"
        "0 w 80 315.5 m 100 315.5 l S\n"
        "q 1 0 0 rg 0 0 1 RG 2 w 110 310 10 10 re W B "
        "0 1 0 rg 115 300 20 30 re f Q\n"
        "130 310 m 145 330 155 290 130 310 c f\n";
    char *path = write_content_pdf(content, "coverage");
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image = {0}, region = {0};
    QwPdfRasterOptions options;
    CHECK(path != NULL, "coverage fixture written");
    if (!path) return;
    CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "coverage fixture opens");
    if (!doc) { remove(path); return; }
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "coverage fixture renders");
    if (image.pixels) {
        CHECK(pixel_at(&image, 10, 12)[0] == 64 &&
              pixel_at(&image, 10, 9)[0] == 207,
              "edge and corner use fractional pixel area");
        for (int y = 8; y < 22; ++y)
            CHECK(memcmp(pixel_at(&image, 9, y), pixel_at(&image, 29, y),
                         13u * 4u) == 0, "clip and fill coverage match");
        CHECK(abs(pixel_at(&image, 50, 19)[0] - 127) <= 1,
              "self-intersection splits an even-odd pixel into two triangles");
        CHECK(pixel_at(&image, 70, 19)[0] == 191,
              "a repeated quarter-pixel stroke is composited once");
        CHECK(pixel_at(&image, 70, 14)[0] == 0,
              "zero width paints a device hairline");
        CHECK(pixel_at(&image, 89, 14)[2] == 255 &&
              pixel_at(&image, 89, 14)[0] == 0 &&
              pixel_at(&image, 92, 14)[1] == 0 &&
              pixel_at(&image, 92, 14)[0] == 255 &&
              pixel_at(&image, 97, 14)[1] == 255 &&
              pixel_at(&image, 97, 14)[0] == 0 &&
              is_white(pixel_at(&image, 103, 14)),
              "W B paints fill and stroke before installing the clip");
        CHECK(!is_white(pixel_at(&image, 119, 17)),
              "a cubic loop with coincident endpoints has area");
        options.has_viewport = 1;
        options.viewport_x0 = 35;
        options.viewport_x1 = 141;
        options.viewport_y0 = 306;
        options.viewport_y1 = 317;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &region) == QW_STATUS_OK &&
              region_equals_crop(&region, &image, 15, 13),
              "fractional edges match across tile boundaries");
    }
    qw_pdf_raster_image_free(&region);
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
    remove(path);
}

static void test_reduced_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-raw.pdf");
    QwPdfRasterOptions options;
    QwPdfRasterImage image = {0};
    CHECK(doc != NULL, "reduced RGB image opens");
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x1 = options.viewport_y1 = 10.0;
    options.scale = 0.1;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "RGB image reduces to a single pixel");
    if (image.pixels) {
        const uint8_t *p = image.pixels;
        CHECK(image.width == 1 && image.height == 1 &&
              p[0] == 128 && p[1] == 128 && p[2] == 128,
              "red, green, blue and white contribute equally");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_glyph_winding_scaled(void) {
    QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
    QwPdfRasterOptions options;
    QwPdfRasterImage image = {0};
    CHECK(doc != NULL, "glyph winding fixture opens");
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    options.scale = 1.3;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "glyph at fractional scale renders");
    if (image.pixels) {
        CHECK(abs(pixel_at(&image, 136, 25)[0] - 215) <= 1,
              "0.12 pt stem retains 0.156 pixels of ink at 1.3x");
    }
    qw_pdf_raster_image_free(&image);
    options.scale = 5.0;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "enlarged quadratic glyph renders");
    if (image.pixels) {
        double ink = 0.0;
        for (int row = 0; row < 200; ++row)
            for (int x = 300; x < 450; ++x)
                ink += 255 - pixel_at(&image, x, row)[0];
        CHECK(fabs(ink / (255.0 * 25.0) - 480.0) < 0.3,
              "enlarged all-off-curve contour approaches its exact area");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_affine_mask(void) {
    /* A rotated transparent red / opaque blue pair, a sheared blue image
     * with a different-resolution mask and a one-pixel reduction. */
    QwPdfViewDoc *doc = open_fixture("image-affine-mask.pdf");
    QwPdfRasterImage image = {0}, tile = {0};
    QwPdfRasterOptions options;
    CHECK(doc != NULL, "affine mask opens");
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0, &options, &image) == QW_STATUS_OK,
          "affine mask renders");
    if (image.pixels && image.width == 48 && image.height == 24) {
        int clean = 1;
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const uint8_t *p = pixel_at(&image, x, y);
                if (p[0] != p[1] || p[2] != 255) clean = 0;
            }
        }
        CHECK(clean, "transparent red does not bleed into blue");
        CHECK(abs(pixel_at(&image, 12, 12)[0] - 123) <= 1,
              "rotated mask interpolates opacity");
        CHECK(abs(pixel_at(&image, 34, 12)[0] - 147) <= 1,
              "sheared mask uses its own resolution");
        CHECK(abs(pixel_at(&image, 0, 23)[0] - 127) <= 1,
              "a reduced masked pair is half opaque");
        options.has_viewport = 1;
        options.viewport_x0 = 9;
        options.viewport_y0 = 3;
        options.viewport_x1 = 38;
        options.viewport_y1 = 20;
        CHECK(qw_pdf_raster_page(doc, 0, &options, &tile) == QW_STATUS_OK &&
              region_equals_crop(&tile, &image, 9, 4), "affine mask tile matches page");
    } else {
        CHECK(0, "affine mask dimensions");
    }
    qw_pdf_raster_image_free(&tile);
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_glyph_cache(void) {
    const char *cases[] = {"glyph-winding.pdf", "glyph-stroke.pdf",
                           "glyph-forms.pdf", "text-repeated.pdf"};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        QwPdfViewDoc *doc = open_fixture(cases[i]);
        QwPdfRasterOptions options;
        QwPdfRasterImage first = {0}, warm = {0}, tile = {0};
        CHECK(doc != NULL, cases[i]);
        if (!doc) continue;
        qw_pdf_raster_options_init(&options);
        options.scale = i == 0 ? 0.4 : 4.0;
        CHECK(qw_pdf_raster_page(doc, 0, &options, &first) == QW_STATUS_OK,
              "first glyph raster");
        CHECK(qw_pdf_raster_page(doc, 0, &options, &warm) == QW_STATUS_OK &&
              first.pixels && warm.bytes == first.bytes &&
              memcmp(first.pixels, warm.pixels, first.bytes) == 0,
              "reused glyphs retain exact coverage, clipping and colour");
        if (i == 0 && first.pixels && first.width == 48 && first.height == 32) {
            CHECK(abs(pixel_at(&first, 42, 7)[0] - 234) <= 1,
                  "small full-width glyph gamma preserves faint horizontals");
            CHECK(memcmp(first.pixels, pixel_at(&first, 0, 16),
                         16u * 48u * 4u) == 0,
                  "hinted fill and clip agree");
        }
        qw_pdf_raster_image_free(&warm);
        options.has_viewport = 1;
        options.viewport_x0 = 8.25;
        options.viewport_y0 = 5.0;
        options.viewport_x1 = 80.5;
        options.viewport_y1 = 28.25;
        options.scale = 1.5;
        CHECK(qw_pdf_raster_page(doc, 0, &options, &tile) == QW_STATUS_OK,
              "changed scale and fractional phase render");
        qw_pdf_raster_image_free(&tile);
        options.has_viewport = 0;
        options.scale = i == 0 ? 0.4 : 4.0;
        CHECK(qw_pdf_raster_page(doc, 0, &options, &warm) == QW_STATUS_OK &&
              first.pixels && warm.bytes == first.bytes &&
              memcmp(first.pixels, warm.pixels, first.bytes) == 0,
              "partial glyphs cannot contaminate subsequent full renders");
        qw_pdf_raster_image_free(&first);
        qw_pdf_raster_image_free(&warm);
        qw_pdf_view_close(doc);
    }
}

static void test_glyph_tile_equality(void) {
    QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
    QwPdfRasterOptions options;
    QwPdfRasterImage full = {0}, tile = {0};
    CHECK(doc != NULL, "glyph tile fixture opens");
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    options.scale = 1.5;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
          "hinted full page renders");
    options.has_viewport = 1;
    options.viewport_x0 = 20.0;
    options.viewport_y0 = 20.0;
    options.viewport_x1 = 80.0;
    options.viewport_y1 = 60.0;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &tile) == QW_STATUS_OK,
          "hinted tile renders");
    CHECK(tile.width == 90 && tile.height == 60 &&
          region_equals_crop(&tile, &full, 30, 30),
          "hinted tile equals the full-page crop");
    qw_pdf_raster_image_free(&tile);
    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
}

static void test_glyph_cache_lifecycle(void) {
    int round;
    uint8_t reference[48u * 32u * 4u];
    int have_reference = 0;
    for (round = 0; round < 8; ++round) {
        QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
        QwPdfRasterOptions options;
        QwPdfRasterImage image = {0};
        CHECK(doc != NULL, "cache-lifecycle fixture opens");
        if (!doc) return;
        qw_pdf_raster_options_init(&options);
        options.scale = 0.4;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              "cache-lifecycle glyph render");
        if (image.pixels && image.bytes == sizeof(reference)) {
            if (!have_reference) {
                memcpy(reference, image.pixels, sizeof(reference));
                have_reference = 1;
            } else {
                CHECK(memcmp(reference, image.pixels, sizeof(reference)) == 0,
                      "reused cache reproduces the first render");
            }
        }
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
        if (round == 0) {
            /* Rendering another document releases the previous document's
             * blocks; the same font content must still reproduce the render. */
            QwPdfViewDoc *other = open_fixture("text-repeated.pdf");
            QwPdfRasterImage oimage = {0};
            CHECK(other != NULL, "cache-lifecycle other fixture opens");
            if (other) {
                qw_pdf_raster_options_init(&options);
                options.scale = 4.0;
                CHECK(qw_pdf_raster_page(other, 0u, &options, &oimage) ==
                          QW_STATUS_OK,
                      "cache-lifecycle other document renders");
                qw_pdf_raster_image_free(&oimage);
                qw_pdf_view_close(other);
            }
        }
    }
}

static void test_jbig2_page_clip(void) {
    QwPdfViewDoc *doc = open_fixture("jbig2-region-clip.pdf");
    QwPdfRasterOptions options;
    QwPdfRasterImage image = {0};
    long nonbg = 0;
    long y0 = -1, y1 = -1;
    CHECK(doc != NULL, "jbig2 region-clip fixture opens");
    if (!doc) return;
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "jbig2 region-clip page renders");
    if (image.pixels) {
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const uint8_t *p = pixel_at(&image, x, y);
                if (p[0] == 255u && p[1] == 255u && p[2] == 255u) continue;
                ++nonbg;
                if (y0 < 0) y0 = y;
                y1 = y;
            }
        }
        CHECK(image.width == 61 && image.height == 400,
              "450-row region lands on the 400-row page extent");
        CHECK(nonbg > 1000 && y0 == 0 && y1 == 399,
              "visible rows are composited across the page");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

int main(void) {
    test_path_coverage();
    test_reduced_image();
    test_glyph_winding_scaled();
    test_glyph_cache();
    test_affine_mask();
    test_glyph_tile_equality();
    test_glyph_cache_lifecycle();
    test_jbig2_page_clip();
    if (failures != 0) {
        fprintf(stderr, "%s: %d failure(s)\n", QW_RASTER_TEST_NAME, failures);
        return 1;
    }
    printf("%s: all checks passed\n", QW_RASTER_TEST_NAME);
    return 0;
}
