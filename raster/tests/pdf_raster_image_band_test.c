/*
 * Image device-band regression test.
 *
 * `has_device_rect` maps the page with the full-page origin and subtracts the
 * integer band origin in device space.  Every drawing path must subtract that
 * origin; images previously applied only the page origin, so an image in a
 * band with a non-zero device offset was drawn at full-page coordinates and
 * differed from the corresponding full-page crop.
 *
 * The test renders image-bearing fixtures plus synthetic /UserUnit pages at
 * all four /Rotate values, at 1x and 4x, then requires every row band (8) and
 * column band (4) to be byte-identical to its full-page crop.  It also pins
 * the two image region conventions:
 *   - device rect (9,3)-(38,20) equals the full-page crop at (9,3);
 *   - legacy user viewport (9,3)-(38,20) equals the full-page crop at (9,4).
 *
 * Public SDK headers only; the synthetic PDF is self-written.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

static int failures;

static void failf(const char *fmt, ...) {
    va_list args;
    fprintf(stderr, "pdf_raster_image_band_test: ");
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
    ++failures;
}

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
}

static int is_white(const uint8_t *p) {
    return p[0] > 250u && p[1] > 250u && p[2] > 250u;
}

static int count_nonwhite(const QwPdfRasterImage *image) {
    int x, y, n = 0;
    for (y = 0; y < image->height; ++y)
        for (x = 0; x < image->width; ++x)
            if (!is_white(pixel_at(image, x, y))) ++n;
    return n;
}

static int region_equals_crop(const QwPdfRasterImage *region,
                              const QwPdfRasterImage *full, int left, int top) {
    int row;
    if (region->pixels == NULL || full->pixels == NULL || left < 0 || top < 0 ||
        left + region->width > full->width || top + region->height > full->height)
        return 0;
    for (row = 0; row < region->height; ++row) {
        const uint8_t *a =
            region->pixels + (size_t)row * (size_t)region->width * 4u;
        const uint8_t *b = full->pixels +
                           ((size_t)(top + row) * (size_t)full->width +
                            (size_t)left) * 4u;
        if (memcmp(a, b, (size_t)region->width * 4u) != 0) return 0;
    }
    return 1;
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    QwPdfViewDoc *doc = NULL;
    if (dir == NULL) return NULL;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK)
        return NULL;
    return doc;
}

static int render_full(QwPdfViewDoc *doc, double scale, QwPdfRasterImage *full) {
    QwPdfRasterOptions options;
    memset(full, 0, sizeof(*full));
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    return qw_pdf_raster_page(doc, 0u, &options, full) == QW_STATUS_OK &&
           full->pixels != NULL;
}

/* Row bands (8) and column bands (4) through has_device_rect must equal the
 * corresponding full-page crop. */
static void check_bands(const char *label, QwPdfViewDoc *doc, double scale,
                        int min_ink) {
    QwPdfRasterImage full;
    QwPdfRasterOptions options;
    int rows = 8, cols = 4, i;
    if (!render_full(doc, scale, &full)) {
        failf("%s @%.1fx: full page renders", label, scale);
        return;
    }
    if (count_nonwhite(&full) < min_ink)
        failf("%s @%.1fx: page has image ink (%d < %d)", label, scale,
              count_nonwhite(&full), min_ink);
    if (rows > full.height) rows = full.height;
    if (cols > full.width) cols = full.width;
    for (i = 0; i < rows; ++i) {
        QwPdfRasterImage band;
        int y0 = (full.height * i) / rows;
        int y1 = (full.height * (i + 1)) / rows;
        memset(&band, 0, sizeof(band));
        memset(&options, 0, sizeof(options));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_device_rect = 1;
        options.device_x0 = 0;
        options.device_y0 = y0;
        options.device_x1 = full.width;
        options.device_y1 = y1;
        if (y1 > y0) {
            if (qw_pdf_raster_page(doc, 0u, &options, &band) != QW_STATUS_OK ||
                band.pixels == NULL) {
                failf("%s @%.1fx: row band %d..%d renders", label, scale, y0, y1);
            } else if (band.width != full.width || band.height != y1 - y0 ||
                       !region_equals_crop(&band, &full, 0, y0)) {
                failf("%s @%.1fx: row band %d..%d equals full-page crop", label,
                      scale, y0, y1);
            }
        }
        qw_pdf_raster_image_free(&band);
    }
    for (i = 0; i < cols; ++i) {
        QwPdfRasterImage band;
        int x0 = (full.width * i) / cols;
        int x1 = (full.width * (i + 1)) / cols;
        memset(&band, 0, sizeof(band));
        memset(&options, 0, sizeof(options));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_device_rect = 1;
        options.device_x0 = x0;
        options.device_y0 = 0;
        options.device_x1 = x1;
        options.device_y1 = full.height;
        if (x1 > x0) {
            if (qw_pdf_raster_page(doc, 0u, &options, &band) != QW_STATUS_OK ||
                band.pixels == NULL) {
                failf("%s @%.1fx: column band %d..%d renders", label, scale, x0, x1);
            } else if (band.width != x1 - x0 || band.height != full.height ||
                       !region_equals_crop(&band, &full, x0, 0)) {
                failf("%s @%.1fx: column band %d..%d equals full-page crop", label,
                      scale, x0, x1);
            }
        }
        qw_pdf_raster_image_free(&band);
    }
    qw_pdf_raster_image_free(&full);
}

/* The same rectangle is self-consistent for the legacy user viewport (whose
 * crop top is full_h - y1) but was shifted for the device-aligned entry until
 * images subtracted the device offset. */
static void test_affine_mask_region(void) {
    QwPdfViewDoc *doc = open_fixture("image-affine-mask.pdf");
    QwPdfRasterImage full, band;
    QwPdfRasterOptions options;
    if (doc == NULL) {
        failf("image-affine-mask.pdf opens");
        return;
    }
    if (!render_full(doc, 1.0, &full)) {
        failf("image-affine-mask.pdf renders");
        qw_pdf_view_close(doc);
        return;
    }
    memset(&options, 0, sizeof(options));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    options.has_device_rect = 1;
    options.device_x0 = 9;
    options.device_y0 = 3;
    options.device_x1 = 38;
    options.device_y1 = 20;
    memset(&band, 0, sizeof(band));
    if (qw_pdf_raster_page(doc, 0u, &options, &band) != QW_STATUS_OK ||
        band.pixels == NULL || band.width != 29 || band.height != 17 ||
        !region_equals_crop(&band, &full, 9, 3) || count_nonwhite(&band) == 0)
        failf("device rect (9,3)-(38,20) equals full crop at (9,3)");
    qw_pdf_raster_image_free(&band);

    memset(&options, 0, sizeof(options));
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    options.has_viewport = 1;
    options.viewport_x0 = 9;
    options.viewport_y0 = 3;
    options.viewport_x1 = 38;
    options.viewport_y1 = 20;
    memset(&band, 0, sizeof(band));
    if (qw_pdf_raster_page(doc, 0u, &options, &band) != QW_STATUS_OK ||
        band.pixels == NULL || band.width != 29 || band.height != 17 ||
        !region_equals_crop(&band, &full, 9, 4) || count_nonwhite(&band) == 0)
        failf("legacy viewport (9,3)-(38,20) keeps crop at (9,4)");
    qw_pdf_raster_image_free(&band);
    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
}

typedef struct PdfObject {
    char dict[512];
    const unsigned char *data;
    size_t size;
} PdfObject;

static char *write_band_pdf(int rotation) {
    static char path[1024];
    static const char *content =
        "q 32 0 0 24 8 6 cm /Im0 Do Q\n"
        "q 20 0 0 12 44 30 cm /Im1 Do Q\n"
        "0.2 0.4 0.8 rg 4 4 10 8 re f\n";
    unsigned char big[8u * 8u * 3u];
    unsigned char small[4u * 4u * 3u];
    PdfObject objects[6];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[6];
    long xref;
    int x, y;
    size_t i;

    for (y = 0; y < 8; ++y) {
        for (x = 0; x < 8; ++x) {
            unsigned char *p = big + ((size_t)y * 8u + (size_t)x) * 3u;
            p[0] = (unsigned char)((x * 37 + y * 11 + 7) % 256);
            p[1] = (unsigned char)((x * 13 + y * 57 + 21) % 256);
            p[2] = (unsigned char)((x * 97 + y * 29 + 35) % 256);
        }
    }
    for (y = 0; y < 4; ++y) {
        for (x = 0; x < 4; ++x) {
            unsigned char *p = small + ((size_t)y * 4u + (size_t)x) * 3u;
            p[0] = (unsigned char)((x * 41 + y * 17 + 19) % 256);
            p[1] = (unsigned char)((x * 23 + y * 67 + 9) % 256);
            p[2] = (unsigned char)((x * 89 + y * 31 + 43) % 256);
        }
    }
    memset(objects, 0, sizeof(objects));
    strcpy(objects[0].dict, "<< /Type /Catalog /Pages 2 0 R >>");
    strcpy(objects[1].dict, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2].dict, sizeof(objects[2].dict),
             "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 48] "
             "/CropBox [0 0 72 48] /Rotate %d /UserUnit 2 /Contents 4 0 R "
             "/Resources << /XObject << /Im0 5 0 R /Im1 6 0 R >> >> >>",
             rotation);
    snprintf(objects[3].dict, sizeof(objects[3].dict), "<< /Length %zu >>",
             strlen(content));
    objects[3].data = (const unsigned char *)content;
    objects[3].size = strlen(content);
    strcpy(objects[4].dict,
           "<< /Type /XObject /Subtype /Image /Width 8 /Height 8 "
           "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 192 >>");
    objects[4].data = big;
    objects[4].size = sizeof(big);
    strcpy(objects[5].dict,
           "<< /Type /XObject /Subtype /Image /Width 4 /Height 4 "
           "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Length 48 >>");
    objects[5].data = small;
    objects[5].size = sizeof(small);

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-image-band-%d.pdf", dir,
             rotation);
    file = fopen(path, "wb");
    if (file == NULL) return NULL;
    fputs("%PDF-1.4\n", file);
    for (i = 0u; i < 6u; ++i) {
        offsets[i] = ftell(file);
        fprintf(file, "%u 0 obj\n%s\n", (unsigned)(i + 1u), objects[i].dict);
        if (objects[i].data != NULL) {
            fputs("stream\n", file);
            fwrite(objects[i].data, 1u, objects[i].size, file);
            fputs("\nendstream\n", file);
        }
        fputs("endobj\n", file);
    }
    xref = ftell(file);
    fputs("xref\n0 7\n0000000000 65535 f \n", file);
    for (i = 0u; i < 6u; ++i)
        fprintf(file, "%010ld 00000 n \n", offsets[i]);
    fprintf(file, "trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
            xref);
    if (fclose(file) != 0) return NULL;
    return path;
}

static void test_rotated_image(void) {
    static const int rotations[] = {0, 90, 180, 270};
    size_t i;
    for (i = 0u; i < sizeof(rotations) / sizeof(rotations[0]); ++i) {
        char label[64];
        char *path = write_band_pdf(rotations[i]);
        QwPdfViewDoc *doc = NULL;
        snprintf(label, sizeof(label), "rotated-%d-image", rotations[i]);
        if (path == NULL) {
            failf("%s fixture is written", label);
            continue;
        }
        if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK ||
            doc == NULL) {
            failf("%s fixture opens", label);
        } else {
            /* 72x48 at /UserUnit 2: 144x96 (or transposed) at 1x. */
            check_bands(label, doc, 1.0, 2000);
            check_bands(label, doc, 4.0, 32000);
            qw_pdf_view_close(doc);
        }
        remove(path);
    }
}

int main(void) {
    static const char *fixtures[] = {
        "image-affine-mask.pdf", "image-raw.pdf", "image-smask.pdf",
        "image-jpx-alpha-smask.pdf", "image-cmyk-jpeg.pdf", "scan-form-mask.pdf",
        "image-indexed8.pdf", "image-jpx-decode.pdf", "image-raw-cmyk.pdf",
    };
    static const double scales[] = {1.0, 4.0};
    size_t i, j;

    for (i = 0u; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
        QwPdfViewDoc *doc = open_fixture(fixtures[i]);
        if (doc == NULL) {
            failf("%s opens", fixtures[i]);
            continue;
        }
        for (j = 0u; j < sizeof(scales) / sizeof(scales[0]); ++j)
            check_bands(fixtures[i], doc, scales[j], 1);
        qw_pdf_view_close(doc);
    }
    test_affine_mask_region();
    test_rotated_image();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_image_band_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_image_band_test: image bands equal full page at 1x/4x "
           "(9 fixtures + 4 rotations at /UserUnit 2)\n");
    return 0;
}
