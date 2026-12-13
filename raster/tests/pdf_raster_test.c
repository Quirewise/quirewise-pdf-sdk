#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_test: %s\n", label);                   \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static char *fixture_path(const char *name) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    static char buffer[1024];
    if (dir == NULL) {
        return NULL;
    }
    snprintf(buffer, sizeof(buffer), "%s/%s", dir, name);
    return buffer;
}

static QwPdfViewDoc *open_fixture(const char *name) {
    QwPdfViewDoc *doc = NULL;
    char *path = fixture_path(name);
    if (path == NULL) {
        return NULL;
    }
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
}

static int is_white(const uint8_t *p) {
    return p[0] > 250 && p[1] > 250 && p[2] > 250;
}

static void test_options(void) {
    QwPdfRasterOptions options;
    CHECK(qw_pdf_raster_options_init(&options) == QW_STATUS_OK,
          "options init");
    CHECK(options.struct_size == sizeof(QwPdfRasterOptions), "options size");
    CHECK(options.scale == 1.0, "default scale");
    CHECK(qw_pdf_raster_options_init(NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "null options");
}

static void test_fill_rect(void) {
    QwPdfViewDoc *doc = open_fixture("fill-rect.pdf");
    QwPdfRasterImage image;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    int x, y;

    CHECK(doc != NULL, "fill-rect opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK, "page info");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "fill-rect rasterizes");
    CHECK(image.width == (int)ceil(info.width), "fill-rect width");
    CHECK(image.height == (int)ceil(info.height), "fill-rect height");
    CHECK(image.pixels != NULL && image.bytes ==
              (size_t)image.width * (size_t)image.height * 4u,
          "fill-rect bytes");
    x = (int)((8.0 - info.crop_box.x0) * 1.0);
    y = (int)((info.crop_box.y1 - 4.0) * 1.0);
    CHECK(!is_white(pixel_at(&image, x, y)), "fill-rect inside is filled");
    CHECK(is_white(pixel_at(&image, 1, 1)), "fill-rect outside is blank");
    qw_pdf_raster_image_free(&image);
    CHECK(image.pixels == NULL, "image free clears");
    qw_pdf_view_close(doc);
}

static void test_clip(void) {
    QwPdfViewDoc *doc = open_fixture("clip-fill.pdf");
    QwPdfRasterImage image;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;

    CHECK(doc != NULL, "clip-fill opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK, "clip info");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "clip-fill rasterizes");
    {
        int inside_x = (int)((7.0 - info.crop_box.x0));
        int y = (int)((info.crop_box.y1 - 4.0));
        CHECK(!is_white(pixel_at(&image, inside_x, y)),
              "clip-fill inside clip");
    }
    {
        int outside_x = (int)((3.0 - info.crop_box.x0));
        int y = (int)((info.crop_box.y1 - 4.0));
        CHECK(is_white(pixel_at(&image, outside_x, y)),
              "clip-fill outside clip stays blank");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_bezier(void) {
    QwPdfViewDoc *doc = open_fixture("bezier-circle.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "bezier opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "bezier rasterizes");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 200 && p[1] < 200 && p[2] < 200) {
            ++dark;
        }
    }
    CHECK(dark > 100u, "bezier fills its circle");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_shading(void) {
    QwPdfViewDoc *doc = open_fixture("shading-axial.pdf");
    QwPdfRasterImage image;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;

    CHECK(doc != NULL, "shading opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "shading info");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "shading rasterizes");
    left = pixel_at(&image, (int)(25.0 - info.crop_box.x0),
                    (int)(info.crop_box.y1 - 30.0));
    right = pixel_at(&image, (int)(115.0 - info.crop_box.x0),
                     (int)(info.crop_box.y1 - 30.0));
    CHECK(left[0] > 180 && left[2] < 80, "axial shading starts red");
    CHECK(right[2] > 180 && right[0] < 80, "axial shading ends blue");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_budget_and_scale(void) {
    QwPdfViewDoc *doc = open_fixture("fill-rect.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;

    CHECK(doc != NULL, "scale fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.max_pixels = 4u;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "budget is enforced");
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.scale = 0.5;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "half scale rasterizes");
    CHECK(image.width > 0 && image.height > 0, "half scale dims");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_locked(void) {
    QwPdfViewDoc *doc = open_fixture("encrypted-rc4.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;

    CHECK(doc != NULL, "encrypted opens as locked handle");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) ==
              QW_STATUS_ERR_SECURITY,
          "locked page is rejected");
    qw_pdf_view_close(doc);
}


static void test_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-raw.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *red;
    const uint8_t *green;

    CHECK(doc != NULL, "image fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "image page rasterizes");
    CHECK(image.ops_skipped == 0u, "image op is applied");
    red = pixel_at(&image, 2, 5);
    green = pixel_at(&image, 7, 5);
    CHECK(red[0] > 200 && red[1] < 80 && red[2] < 80,
          "image left half is red");
    CHECK(green[1] > 200 && green[0] < 80 && green[2] < 80,
          "image right half is green");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_jpeg_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-dct-decode.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t colored = 0u;

    CHECK(doc != NULL, "jpeg fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "jpeg page rasterizes");
    CHECK(image.ops_skipped == 0u, "jpeg image op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] != 255u || p[1] != 255u || p[2] != 255u) {
            ++colored;
        }
    }
    CHECK(colored > 100u, "jpeg pixels are drawn");
    if (image.width > 0 && image.height > 0) {
        const uint8_t *top = pixel_at(&image, 0, 0);
        const uint8_t *bottom = pixel_at(&image, 0, image.height - 1);
        CHECK(top[2] > 200 && bottom[2] < 60, "JPEG scanlines run top to bottom");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_radial_shading(void) {
    QwPdfViewDoc *doc = open_fixture("shading-radial.pdf");
    QwPdfRasterImage image;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    const uint8_t *center;
    const uint8_t *outer;

    CHECK(doc != NULL, "radial fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK, "radial info");
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "radial rasterizes");
    CHECK(image.ops_skipped == 0u, "radial op is applied");
    center = pixel_at(&image, (int)(60.0 - info.crop_box.x0),
                      (int)(info.crop_box.y1 - 70.0));
    outer = pixel_at(&image, (int)(150.0 - info.crop_box.x0),
                     (int)(info.crop_box.y1 - 70.0));
    CHECK(center[0] > 180 && center[1] > 180 && center[2] < 100,
          "radial centre is yellow");
    CHECK(outer[2] > 150 && outer[0] < 120, "radial outer is blue");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_mesh(void) {
    QwPdfViewDoc *doc = open_fixture("mesh-gouraud.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *red;
    const uint8_t *green;
    const uint8_t *blue;

    CHECK(doc != NULL, "mesh fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "mesh rasterizes");
    CHECK(image.ops_skipped == 0u, "mesh op is applied");
    red = pixel_at(&image, 1, 199);
    green = pixel_at(&image, 8, 199);
    blue = pixel_at(&image, 1, 191);
    CHECK(red[0] > 150 && red[1] < 120, "mesh corner is red");
    CHECK(green[1] > 150 && green[0] < 120, "mesh corner is green");
    CHECK(blue[2] > 150 && blue[0] < 120, "mesh corner is blue");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_jp2_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-jpx-decode.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t colored = 0u;

    CHECK(doc != NULL, "jp2 fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "jp2 page rasterizes");
    CHECK(image.ops_skipped == 0u, "jp2 image op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] != 255u || p[1] != 255u || p[2] != 255u) {
            ++colored;
        }
    }
    CHECK(colored > 100u, "jp2 pixels are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_stroke(void) {
    QwPdfViewDoc *doc = open_fixture("stroke-line.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *on_line;
    const uint8_t *above;

    CHECK(doc != NULL, "stroke fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "stroke page rasterizes");
    CHECK(image.ops_skipped == 0u, "stroke op is applied");
    on_line = pixel_at(&image, 8, 4);
    above = pixel_at(&image, 8, 1);
    CHECK(on_line[2] > 200 && on_line[0] < 80, "stroke line is blue");
    CHECK(is_white(above), "above the line stays blank");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_viewport_and_truncation(void) {
    QwPdfViewDoc *doc = open_fixture("fill-rect.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;

    CHECK(doc != NULL, "viewport fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x0 = 2.0;
    options.viewport_y0 = 2.0;
    options.viewport_x1 = 14.0;
    options.viewport_y1 = 6.0;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "viewport rasterizes");
    CHECK(image.width == 12 && image.height == 4, "viewport dimensions");
    CHECK(image.truncated == 0, "viewport is not truncated");
    CHECK(pixel_at(&image, 6, 2)[0] == 255 &&
              pixel_at(&image, 6, 2)[1] == 0,
          "viewport keeps the red fill");
    qw_pdf_raster_image_free(&image);

    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x0 = 2.0;
    options.viewport_y0 = 2.0;
    options.viewport_x1 = 14.0;
    options.viewport_y1 = 6.0;
    options.max_pixels = 10u;
    options.allow_truncated = 1;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "truncated raster returns an image");
    CHECK(image.truncated == 1, "truncated flag");
    CHECK(image.width == 12 && image.height == 1, "truncated height");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_alpha(void) {
    QwPdfViewDoc *doc = open_fixture("alpha-fill.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *p;

    CHECK(doc != NULL, "alpha fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "alpha page rasterizes");
    p = pixel_at(&image, 8, 4);
    CHECK(p[0] > 100 && p[0] < 160, "alpha red channel is halved");
    CHECK(p[2] > 230, "alpha keeps blue strong");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_blend_mode(void) {
    QwPdfViewDoc *doc = open_fixture("blend-multiply.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;

    CHECK(doc != NULL, "blend fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "blend page rasterizes");
    left = pixel_at(&image, 2, 4);
    right = pixel_at(&image, 12, 4);
    CHECK(left[0] > 200 && left[1] < 60 && left[2] < 60,
          "left half stays red");
    CHECK(right[0] < 40 && right[1] < 40 && right[2] < 40,
          "blue multiplied over red is black");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_text(void) {
    QwPdfViewDoc *doc = open_fixture("text-truetype.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "text fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "text page rasterizes");
    CHECK(image.ops_skipped == 0u, "text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 30u, "text pixels are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


/* The subset font in this fixture is tagged 'true' and only carries a legacy
 * Macintosh cmap, and its character codes are 0x01..0x0B (no printable UTF-8).
 * Both facts used to make the page rasterize blank. */
static void test_subset_code_text(void) {
    QwPdfViewDoc *doc = open_fixture("simple-tounicode.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "subset-code fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "subset-code page rasterizes");
    CHECK(image.ops_skipped == 0u, "subset-code text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 300u, "subset-code glyphs are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_cff_text(void) {
    QwPdfViewDoc *doc = open_fixture("cff-text.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "cff text fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "cff text page rasterizes");
    CHECK(image.ops_skipped == 0u, "cff text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 100u, "cff text pixels are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_type0_text(void) {
    QwPdfViewDoc *doc = open_fixture("text-type0.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "type0 fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "type0 page rasterizes");
    CHECK(image.ops_skipped == 0u, "type0 text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 30u, "type0 text pixels are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_soft_mask(void) {
    QwPdfViewDoc *doc = open_fixture("soft-mask.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *p;

    CHECK(doc != NULL, "soft mask fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "soft mask page rasterizes");
    CHECK(image.ops_skipped == 0u, "soft mask ops are applied");
    p = pixel_at(&image, 10, 15);
    CHECK(p[0] > 230, "mask keeps red");
    CHECK(p[1] > 100 && p[1] < 160, "half-luminance mask halves the fill");
    CHECK(p[2] > 100 && p[2] < 160, "green channel is halved too");
    p = pixel_at(&image, 10, 5);
    CHECK(p[0] < 40 && p[1] < 40 && p[2] > 230,
          "mask is restored by Q");
    CHECK(p[3] == 255, "page stays opaque");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_text_differences(void) {
    QwPdfViewDoc *doc = open_fixture("text-differences.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "differences fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "differences page rasterizes");
    CHECK(image.ops_skipped == 0u, "differences text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 30u, "differences text pixels are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_type0_cff_text(void) {
    QwPdfViewDoc *doc = open_fixture("text-type0-cff.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;

    CHECK(doc != NULL, "type0 cff fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "type0 cff page rasterizes");
    CHECK(image.ops_skipped == 0u, "type0 cff text op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 100u, "type0 cff glyphs are drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_image_smask(void) {
    QwPdfViewDoc *doc = open_fixture("image-smask.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;

    CHECK(doc != NULL, "image smask fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "image smask page rasterizes");
    CHECK(image.ops_skipped == 0u, "image smask op is applied");
    left = pixel_at(&image, 2, 4);
    right = pixel_at(&image, 12, 4);
    CHECK(is_white(left), "zero mask hides the left half");
    CHECK(right[2] > 200 && right[0] < 80, "opaque mask shows the right half");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_repeated_text(void) {
    QwPdfViewDoc *doc = open_fixture("text-repeated.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t dark = 0u;
    int columns = 0;
    int column;

    CHECK(doc != NULL, "repeated fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "repeated page rasterizes");
    CHECK(image.ops_skipped == 0u, "repeated text ops are applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
            ++dark;
        }
    }
    CHECK(dark > 60u, "all five glyphs are drawn");
    for (column = 0; column < 5; ++column) {
        int y;
        int found = 0;
        for (y = 0; y < image.height && !found; ++y) {
            int x;
            for (x = 8 + column * 18; x < 26 + column * 18; ++x) {
                const uint8_t *p = pixel_at(&image, x, y);
                if (p[0] < 80u && p[1] < 80u && p[2] < 80u) {
                    found = 1;
                    break;
                }
            }
        }
        columns += found;
    }
    CHECK(columns == 5, "each text run is positioned independently");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_indexed_and_cmyk(void) {
    QwPdfViewDoc *doc = open_fixture("image-indexed8.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    size_t colored = 0u;

    CHECK(doc != NULL, "indexed fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "indexed page rasterizes");
    CHECK(image.ops_skipped == 0u, "indexed image op is applied");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] != 255u || p[1] != 255u || p[2] != 255u) {
            ++colored;
        }
    }
    CHECK(colored == (size_t)image.width * (size_t)image.height,
          "indexed palette covers the image");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);

    doc = open_fixture("image-raw-cmyk.pdf");
    CHECK(doc != NULL, "cmyk fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "cmyk page rasterizes");
    CHECK(image.ops_skipped == 0u, "cmyk image op is applied");
    {
        size_t colored = 0u;
        for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
            const uint8_t *p = image.pixels + i * 4u;
            if (p[0] != 255u || p[1] != 255u || p[2] != 255u) {
                ++colored;
            }
        }
        CHECK(colored == (size_t)image.width * (size_t)image.height,
              "cmyk image covers the page");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_type3_text(void) {
    QwPdfViewDoc *doc = open_fixture("text-type3.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *inside;
    const uint8_t *outside;

    CHECK(doc != NULL, "type3 fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "type3 page rasterizes");
    CHECK(image.ops_skipped == 0u, "type3 charproc ops are applied");
    inside = pixel_at(&image, 15, 43);
    outside = pixel_at(&image, 5, 43);
    CHECK(inside[0] < 80, "type3 glyph square is filled");
    CHECK(is_white(outside), "outside the glyph stays blank");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_form_text(void) {
    QwPdfViewDoc *doc = open_fixture("form-text-truetype.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *inside;
    const uint8_t *outside;

    CHECK(doc != NULL, "form text fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "form text page rasterizes");
    CHECK(image.ops_skipped == 0u, "form text op is applied");
    inside = pixel_at(&image, 12, 25);
    outside = pixel_at(&image, 40, 25);
    CHECK(inside[0] < 120, "form-embedded font text is drawn");
    CHECK(is_white(outside), "form text stays inside its glyph");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_annotation_appearance(void) {
    QwPdfViewDoc *doc = open_fixture("annot-appearance.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *border;

    CHECK(doc != NULL, "annotation fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "annotation page rasterizes");
    CHECK(image.ops_skipped == 0u, "annotation appearance ops are applied");
    border = pixel_at(&image, 10, 25);
    CHECK(border[0] > 150 && border[1] < 80, "annotation border is red");
    {
        int dark = 0;
        int x;
        int y;
        for (y = 20; y < 49; ++y) {
            for (x = 10; x < 49; ++x) {
                const uint8_t *p = pixel_at(&image, x, y);
                if (p[0] < 120 && p[1] < 120 && p[2] < 120) ++dark;
            }
        }
        CHECK(dark > 5, "annotation text is drawn");
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_text_render_modes(void) {
    QwPdfViewDoc *doc = open_fixture("text-modes.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    int red = 0;
    int black = 0;
    int blue = 0;
    int x;
    int y;

    CHECK(doc != NULL, "text modes fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "text modes page rasterizes");
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            const uint8_t *p = pixel_at(&image, x, y);
            if (p[0] > 150 && p[1] < 100) ++red;
            if (p[0] < 100 && p[1] < 100 && p[2] < 100) ++black;
            if (p[2] > 150 && p[0] < 100) ++blue;
        }
    }
    CHECK(red > 40, "stroked text paints red outlines");
    CHECK(black > 40, "filled text paints black");

    CHECK(blue > 20 && blue < 70 * 60, "clip text limits the blue rect");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_form_soft_mask(void) {
    QwPdfViewDoc *doc = open_fixture("form-softmask.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *inside;
    const uint8_t *outside;

    CHECK(doc != NULL, "form soft mask fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "form soft mask page rasterizes");
    CHECK(image.ops_skipped == 0u, "soft mask ops are applied");
    inside = pixel_at(&image, 50, 30);
    outside = pixel_at(&image, 5, 5);
    CHECK(inside[0] > 240 && inside[1] > 100 && inside[1] < 160 &&
              inside[2] > 100 && inside[2] < 160,
          "luminosity mask halves the red fill");
    CHECK(is_white(outside), "outside the masked fill stays blank");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *top_left;

    CHECK(doc != NULL, "icc fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc page rasterizes");
    top_left = pixel_at(&image, 15, 45);
    CHECK(top_left[0] > 175 && top_left[0] < 200, "icc red channel converted");
    CHECK(top_left[1] > 125 && top_left[1] < 150, "icc green channel converted");
    CHECK(top_left[2] > 85 && top_left[2] < 115, "icc blue channel converted");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_form_image(void) {
    QwPdfViewDoc *doc = open_fixture("form-image.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *inside;

    CHECK(doc != NULL, "form image fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "form image page rasterizes");
    CHECK(image.ops_skipped == 0u, "form image op is applied");
    inside = pixel_at(&image, 30, 35);
    CHECK(inside[0] != 255 || inside[1] != 255 || inside[2] != 255,
          "form-scope image is drawn");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_transparency_group(void) {
    QwPdfViewDoc *iso_doc = open_fixture("form-group-iso.pdf");
    QwPdfViewDoc *plain_doc = open_fixture("form-group-plain.pdf");
    QwPdfRasterImage iso;
    QwPdfRasterImage plain;
    QwPdfRasterOptions options;
    const uint8_t *iso_pixel;
    const uint8_t *plain_pixel;

    CHECK(iso_doc != NULL && plain_doc != NULL, "group fixtures open");
    if (iso_doc == NULL || plain_doc == NULL) return;
    memset(&iso, 0, sizeof(iso));
    memset(&plain, 0, sizeof(plain));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(iso_doc, 0u, &options, &iso) == QW_STATUS_OK,
          "isolated group page rasterizes");
    CHECK(qw_pdf_raster_page(plain_doc, 0u, &options, &plain) == QW_STATUS_OK,
          "plain group page rasterizes");
    iso_pixel = pixel_at(&iso, 50, 30);
    plain_pixel = pixel_at(&plain, 50, 30);
    CHECK(iso_pixel[0] != plain_pixel[0] || iso_pixel[1] != plain_pixel[1] ||
              iso_pixel[2] != plain_pixel[2],
          "isolation changes the composite");
    CHECK(iso_pixel[2] > 100 && plain_pixel[2] > 100,
          "group content stays on the page");
    qw_pdf_raster_image_free(&iso);
    qw_pdf_raster_image_free(&plain);
    qw_pdf_view_close(iso_doc);
    qw_pdf_view_close(plain_doc);
}


static void test_knockout_group(void) {
    QwPdfViewDoc *plain_doc = open_fixture("form-group-plain.pdf");
    QwPdfViewDoc *ko_doc = open_fixture("form-group-knockout.pdf");
    QwPdfRasterImage plain;
    QwPdfRasterImage knockout;
    QwPdfRasterOptions options;
    const uint8_t *plain_pixel;
    const uint8_t *ko_pixel;

    CHECK(plain_doc != NULL && ko_doc != NULL, "knockout fixtures open");
    if (plain_doc == NULL || ko_doc == NULL) return;
    memset(&plain, 0, sizeof(plain));
    memset(&knockout, 0, sizeof(knockout));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(plain_doc, 0u, &options, &plain) == QW_STATUS_OK,
          "plain group page rasterizes");
    CHECK(qw_pdf_raster_page(ko_doc, 0u, &options, &knockout) == QW_STATUS_OK,
          "knockout group page rasterizes");
    plain_pixel = pixel_at(&plain, 50, 30);
    ko_pixel = pixel_at(&knockout, 50, 30);
    CHECK(ko_pixel[0] + 10 < plain_pixel[0],
          "knockout removes the earlier red element");
    CHECK(ko_pixel[2] > 180, "knockout keeps the last element");
    qw_pdf_raster_image_free(&plain);
    qw_pdf_raster_image_free(&knockout);
    qw_pdf_view_close(plain_doc);
    qw_pdf_view_close(ko_doc);
}


static void test_type3_invisible(void) {
    QwPdfViewDoc *doc = open_fixture("text-type3-invisible.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    size_t i;
    int colored = 0;

    CHECK(doc != NULL, "type3 invisible fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "type3 invisible page rasterizes");
    for (i = 0u; i < (size_t)image.width * (size_t)image.height; ++i) {
        const uint8_t *p = image.pixels + i * 4u;
        if (p[0] != 255u || p[1] != 255u || p[2] != 255u) ++colored;
    }
    CHECK(colored == 0, "Tr 3 paints no Type3 glyph");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_jpx_alpha(void) {
    QwPdfViewDoc *doc = open_fixture("image-jpx-alpha.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *tl;
    const uint8_t *tr;
    const uint8_t *bl;
    const uint8_t *br;

    CHECK(doc != NULL, "jpx alpha fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "jpx alpha page rasterizes");
    tl = pixel_at(&image, 20, 30);
    tr = pixel_at(&image, 65, 30);
    bl = pixel_at(&image, 20, 85);
    br = pixel_at(&image, 65, 85);
    CHECK(tl[0] > 200 && tl[1] > 150 && tl[1] < 230,
          "half alpha red is blended");
    CHECK(tr[0] > 150 && tr[0] < 230 && tr[1] == tr[0],
          "half alpha black is grey");
    CHECK(bl[0] > 200 && bl[1] < 60, "opaque red pixel");
    CHECK(br[0] < 60 && br[1] < 60, "opaque black pixel");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_thumbnail(void) {
    QwPdfViewDoc *doc = open_fixture("fill-rect.pdf");
    QwPdfViewPageInfo info;
    QwPdfRasterImage thumb;
    QwPdfRasterImage full;
    QwPdfRasterOptions options;

    CHECK(doc != NULL, "thumbnail fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page info available");
    memset(&thumb, 0, sizeof(thumb));
    CHECK(qw_pdf_raster_thumbnail(doc, 0u, 10u, 10u, NULL, &thumb) ==
              QW_STATUS_OK,
          "thumbnail rasterizes");
    CHECK(thumb.width <= 10 && thumb.height <= 10, "thumbnail fits the box");
    CHECK(thumb.width >= 8 && thumb.height >= 3, "thumbnail keeps the aspect");
    qw_pdf_raster_image_free(&thumb);

    memset(&full, 0, sizeof(full));
    memset(&options, 0, sizeof(options));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_thumbnail(doc, 0u, 2000u, 2000u, &options, &full) ==
              QW_STATUS_OK,
          "large box rasterizes");
    CHECK(full.width == (int)ceil(info.width), "thumbnail does not upscale");
    CHECK(full.height == (int)ceil(info.height), "thumbnail height matches");
    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
}


static void test_combo_scene(void) {
    QwPdfViewDoc *doc = open_fixture("combo-scene.pdf");
    QwPdfViewPageInfo info;
    QwPdfRasterImage full;
    QwPdfRasterImage viewport;
    QwPdfRasterImage thumb;
    QwPdfRasterImage truncated;
    QwPdfRasterOptions options;
    int x;
    int y;
    int mismatches = 0;

    CHECK(doc != NULL, "combo fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "combo page info");
    CHECK(info.width == 160.0 && info.height == 100.0,
          "crop box defines the page extent");
    memset(&full, 0, sizeof(full));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
          "combo page rasterizes");
    CHECK(full.width == 160 && full.height == 100, "full extents");

    memset(&viewport, 0, sizeof(viewport));
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x0 = 40.0;
    options.viewport_y0 = 30.0;
    options.viewport_x1 = 120.0;
    options.viewport_y1 = 90.0;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &viewport) == QW_STATUS_OK,
          "combo viewport rasterizes");
    CHECK(viewport.width == 80 && viewport.height == 60,
          "viewport extents");
    for (y = 0; y < viewport.height && mismatches == 0; ++y) {
        for (x = 0; x < viewport.width; ++x) {
            const uint8_t *a = pixel_at(&full, x + 20, y + 20);
            const uint8_t *b = pixel_at(&viewport, x, y);
            if (memcmp(a, b, 4u) != 0) {
                ++mismatches;
                break;
            }
        }
    }
    CHECK(mismatches == 0, "viewport equals the full-page crop");

    memset(&thumb, 0, sizeof(thumb));
    CHECK(qw_pdf_raster_thumbnail(doc, 0u, 32u, 32u, NULL, &thumb) ==
              QW_STATUS_OK,
          "combo thumbnail rasterizes");
    CHECK(thumb.width == 32 && thumb.height == 20,
          "thumbnail keeps the 16:10 aspect");

    memset(&truncated, 0, sizeof(truncated));
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x0 = 40.0;
    options.viewport_y0 = 30.0;
    options.viewport_x1 = 120.0;
    options.viewport_y1 = 90.0;
    options.max_pixels = 2000u;
    options.allow_truncated = 1;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &truncated) == QW_STATUS_OK,
          "combo truncated rasterizes");
    CHECK(truncated.width == 80 && truncated.height == 25,
          "truncated height follows the budget");
    CHECK(truncated.truncated == 1, "truncated flag set");

    qw_pdf_raster_image_free(&full);
    qw_pdf_raster_image_free(&viewport);
    qw_pdf_raster_image_free(&thumb);
    qw_pdf_raster_image_free(&truncated);
    qw_pdf_view_close(doc);
}


static void test_annotation_types(void) {
    QwPdfViewDoc *doc = open_fixture("annot-types.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    int x;
    int y;
    int dark = 0;
    int ink = 0;
    const uint8_t *icon;
    const uint8_t *highlight;

    CHECK(doc != NULL, "annotation types fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "annotation types page rasterizes");
    icon = pixel_at(&image, 15, 80);
    highlight = pixel_at(&image, 130, 30);
    CHECK(icon[0] > 200 && icon[1] > 180 && icon[2] < 80,
          "Text annotation icon is yellow");
    CHECK(highlight[0] > 200 && highlight[1] > 200 && highlight[2] > 80 &&
              highlight[2] < 170,
          "Highlight multiply blend is applied");
    for (y = 60; y < 89; ++y) {
        for (x = 40; x < 100; ++x) {
            const uint8_t *p = pixel_at(&image, x, y);
            if (p[0] < 120 && p[1] < 120 && p[2] < 120) ++dark;
        }
    }
    CHECK(dark > 5, "FreeText glyphs are painted");
    for (y = 60; y < 89; ++y) {
        for (x = 110; x < 190; ++x) {
            const uint8_t *p = pixel_at(&image, x, y);
            if (p[0] < 120 && p[1] < 120 && p[2] < 120) ++ink;
        }
    }
    CHECK(ink > 10, "Ink strokes are painted");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_page_rotation(void) {
    QwPdfViewPageInfo info;
    QwPdfViewDoc *doc = open_fixture("rotate-content.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *top_right;
    const uint8_t *top_left;

    CHECK(doc != NULL, "rotate fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "rotate page info");
    CHECK(info.rotation == 90 && info.width == 60.0 && info.height == 100.0,
          "rotation swaps the extent");
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "rotate page rasterizes");
    CHECK(image.width == 60 && image.height == 100, "rotated dimensions");
    top_right = pixel_at(&image, 50, 10);
    top_left = pixel_at(&image, 10, 10);
    CHECK(top_right[0] < 60, "content rotated clockwise");
    CHECK(is_white(top_left), "source top-left is now empty");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void test_annotated_rotation(void) {
    QwPdfViewDoc *plain_doc = open_fixture("annot-rotate0.pdf");
    QwPdfViewDoc *rot_doc = open_fixture("annot-rotate90.pdf");
    QwPdfRasterImage plain;
    QwPdfRasterImage rotated;
    QwPdfRasterOptions options;

    CHECK(plain_doc != NULL && rot_doc != NULL, "annotated rotate fixtures open");
    if (plain_doc == NULL || rot_doc == NULL) return;
    memset(&plain, 0, sizeof(plain));
    memset(&rotated, 0, sizeof(rotated));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(plain_doc, 0u, &options, &plain) == QW_STATUS_OK,
          "plain annotation page");
    CHECK(qw_pdf_raster_page(rot_doc, 0u, &options, &rotated) == QW_STATUS_OK,
          "rotated annotation page");
    CHECK(plain.width == 100 && plain.height == 60, "plain extents");
    CHECK(rotated.width == 60 && rotated.height == 100, "rotated extents");
    CHECK(pixel_at(&plain, 16, 35)[0] < 200,
          "appearance matrix shifts the fill");
    CHECK(is_white(pixel_at(&plain, 11, 35)), "matrix shift leaves the edge blank");
    CHECK(pixel_at(&rotated, 15, 25)[0] < 200,
          "rotated annotation keeps its fill");
    qw_pdf_raster_image_free(&plain);
    qw_pdf_raster_image_free(&rotated);
    qw_pdf_view_close(plain_doc);
    qw_pdf_view_close(rot_doc);
}


static void test_jpx_alpha_smask(void) {
    QwPdfViewDoc *doc = open_fixture("image-jpx-alpha-smask.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *tl;
    const uint8_t *tr;
    const uint8_t *bl;
    const uint8_t *br;

    CHECK(doc != NULL, "jpx alpha smask fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "jpx alpha smask page rasterizes");
    tl = pixel_at(&image, 20, 30);
    tr = pixel_at(&image, 65, 30);
    bl = pixel_at(&image, 20, 85);
    br = pixel_at(&image, 65, 85);
    CHECK(tl[0] > 200 && tl[1] > 190, "alpha and mask combine on the red half");
    CHECK(bl[0] > 200 && bl[1] > 100 && bl[1] < 160, "opaque red is halved");
    CHECK(tr[0] > 190 && tr[1] == tr[0], "translucent black turns light grey");
    CHECK(br[0] > 100 && br[0] < 160 && br[1] == br[0],
          "translucent black with mask turns mid grey");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_image_decode_flip(void) {
    QwPdfViewDoc *doc = open_fixture("image-decode-flip.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;

    CHECK(doc != NULL, "decode/flip fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "decode/flip page rasterizes");
    left = pixel_at(&image, 15, 30);
    right = pixel_at(&image, 45, 30);
    CHECK(left[0] < 60 && left[2] > 200, "decode plus mirror maps red to blue");
    CHECK(right[0] > 200 && right[2] < 60, "decode plus mirror maps blue to red");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_ocg_hidden(void) {
    QwPdfViewDoc *doc = open_fixture("ocg-hidden.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *hidden;
    const uint8_t *visible;

    CHECK(doc != NULL, "ocg fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "ocg page rasterizes");
    CHECK(image.ops_skipped == 0u, "ocg content is filtered at render time");
    hidden = pixel_at(&image, 10, 30);
    visible = pixel_at(&image, 70, 30);
    CHECK(is_white(hidden), "OFF layer is hidden");
    CHECK(visible[2] > 200 && visible[0] < 60, "ON content still paints");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_ocg_objects(void) {
    QwPdfViewDoc *doc = open_fixture("ocg-objects.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *visible;
    const uint8_t *hidden;

    CHECK(doc != NULL, "ocg objects fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "ocg objects page rasterizes");
    visible = pixel_at(&image, 30, 30);
    hidden = pixel_at(&image, 80, 30);
    CHECK(visible[2] > 200 && visible[0] < 60, "visible XObject paints");
    CHECK(is_white(hidden), "OFF XObject is skipped");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_ocg_softmask_pattern(void) {
    QwPdfViewDoc *mask_doc = open_fixture("ocg-softmask.pdf");
    QwPdfViewDoc *pattern_doc = open_fixture("ocg-pattern.pdf");
    QwPdfRasterImage mask;
    QwPdfRasterImage pattern;
    QwPdfRasterOptions options;

    CHECK(mask_doc != NULL && pattern_doc != NULL, "ocg mask/pattern fixtures");
    if (mask_doc == NULL || pattern_doc == NULL) return;
    memset(&mask, 0, sizeof(mask));
    memset(&pattern, 0, sizeof(pattern));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(mask_doc, 0u, &options, &mask) == QW_STATUS_OK,
          "soft-mask group rasterizes");
    CHECK(pixel_at(&mask, 10, 30)[0] > 200 && pixel_at(&mask, 10, 30)[1] < 60,
          "hidden mask content leaves the mask opaque");
    CHECK(qw_pdf_raster_page(pattern_doc, 0u, &options, &pattern) ==
              QW_STATUS_OK,
          "pattern rasterizes");
    CHECK(pixel_at(&pattern, 10, 30)[0] > 200 &&
              pixel_at(&pattern, 10, 30)[2] < 60,
          "hidden tile content is skipped");
    qw_pdf_raster_image_free(&mask);
    qw_pdf_raster_image_free(&pattern);
    qw_pdf_view_close(mask_doc);
    qw_pdf_view_close(pattern_doc);
}


static void test_lab_image(void) {
    QwPdfViewDoc *doc = open_fixture("image-lab.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;
    CHECK(doc != NULL, "lab image fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "lab image rasterizes");
    left = pixel_at(&image, 30, 30);
    right = pixel_at(&image, 70, 30);
    CHECK(left[0] >= 112 && left[0] <= 126 && left[1] == left[0] &&
              left[2] == left[0], "neutral Lab 50 becomes mid grey");
    CHECK(right[0] == 255 && right[1] == 255 && right[2] == 255,
          "Lab 100 becomes white");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_cmyk(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-cmyk.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    CHECK(doc != NULL, "icc cmyk fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc cmyk page rasterizes");
    CHECK(is_white(pixel_at(&image, 30, 30)), "CMYK 0 maps to white");
    CHECK(pixel_at(&image, 70, 30)[0] < 40 && pixel_at(&image, 70, 30)[1] < 40 &&
              pixel_at(&image, 70, 30)[2] < 40,
          "CMYK 255 maps to black through the CLUT");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_gray(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-gray.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *mid;
    CHECK(doc != NULL, "icc gray fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc gray page rasterizes");
    CHECK(pixel_at(&image, 15, 25)[0] < 20, "gray 0 stays black");
    mid = pixel_at(&image, 55, 25);
    CHECK(mid[0] >= 182 && mid[0] <= 192 && mid[1] == mid[0] &&
              mid[2] == mid[0], "kTRC gamma 1 lifts mid grey to ~187");
    CHECK(is_white(pixel_at(&image, 85, 25)), "gray 255 stays white");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_calrgb(void) {
    QwPdfViewDoc *doc = open_fixture("image-calrgb.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *red;
    const uint8_t *grey;
    CHECK(doc != NULL, "calrgb fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "calrgb page rasterizes");
    red = pixel_at(&image, 20, 25);
    grey = pixel_at(&image, 70, 25);
    CHECK(red[0] > 240 && red[1] < 20 && red[2] < 100,
          "CalRGB red stays saturated");
    CHECK(grey[0] > 175 && grey[0] < 200 && grey[1] == grey[0] &&
              grey[2] == grey[0], "CalRGB neutral lifts to ~188");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_lab(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-lab.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *white;
    const uint8_t *black;
    CHECK(doc != NULL, "icc lab fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc lab page rasterizes");
    white = pixel_at(&image, 30, 30);
    black = pixel_at(&image, 70, 30);
    CHECK(white[0] >= 250 && white[1] >= 250 && white[2] >= 250,
          "Lab 100/0/0 becomes white");
    CHECK(black[0] < 20 && black[1] < 20 && black[2] < 20,
          "Lab 0/0/0 becomes black");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_calgray(void) {
    QwPdfViewDoc *doc = open_fixture("image-calgray.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *mid;
    CHECK(doc != NULL, "calgray fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "calgray page rasterizes");
    CHECK(pixel_at(&image, 15, 25)[0] < 20, "CalGray 0 stays black");
    mid = pixel_at(&image, 45, 25);
    CHECK(mid[0] >= 214 && mid[0] <= 224 && mid[1] == mid[0] &&
              mid[2] == mid[0], "gamma 0.5 lifts 128 to ~219");
    CHECK(is_white(pixel_at(&image, 85, 25)), "CalGray 255 stays white");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mft1(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mft1.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *white;
    const uint8_t *black;
    CHECK(doc != NULL, "icc mft1 fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mft1 page rasterizes");
    white = pixel_at(&image, 30, 30);
    black = pixel_at(&image, 70, 30);
    CHECK(white[0] >= 250 && white[1] >= 250 && white[2] >= 200,
          "mft1 white corner stays white");
    CHECK(black[0] < 20 && black[1] < 20 && black[2] < 20,
          "mft1 black corner stays black");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mab(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mab.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *white;
    const uint8_t *black;
    CHECK(doc != NULL, "icc mab fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mab page rasterizes");
    white = pixel_at(&image, 30, 30);
    black = pixel_at(&image, 70, 30);
    CHECK(white[0] < 20 && white[1] > 200 && white[2] < 20,
          "mAB white CLUT corner renders green");
    CHECK(black[0] < 20 && black[1] < 20 && black[2] < 20,
          "mAB black corner stays black");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mba(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mba.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *white;
    const uint8_t *black;
    CHECK(doc != NULL, "icc mba fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mba page rasterizes");
    white = pixel_at(&image, 30, 30);
    black = pixel_at(&image, 70, 30);
    CHECK(white[0] < 20 && white[1] > 200 && white[2] < 20,
          "mBA white CLUT corner renders green");
    CHECK(black[0] < 20 && black[1] < 20 && black[2] < 20,
          "mBA black corner stays black");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mab_acurve(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mab-acurve.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;
    CHECK(doc != NULL, "icc mab acurve fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mab acurve page rasterizes");
    left = pixel_at(&image, 30, 30);
    right = pixel_at(&image, 70, 30);
    CHECK(left[0] < 20 && left[1] < 20 && left[2] < 20,
          "A curves invert CMYK 0 to the black corner");
    CHECK(right[0] < 20 && right[1] > 200 && right[2] < 20,
          "A curves invert CMYK 255 to the green corner");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mab_mcurve(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mab-mcurve.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;
    CHECK(doc != NULL, "icc mab mcurve fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mab mcurve page rasterizes");
    left = pixel_at(&image, 30, 30);
    right = pixel_at(&image, 70, 30);
    CHECK(left[0] > 240 && left[1] < 20 && left[2] > 240,
          "M curves invert green to magenta");
    CHECK(right[0] > 240 && right[1] > 240 && right[2] > 240,
          "M curves invert black to near white");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_rgb_mab(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-rgb-mab.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;
    CHECK(doc != NULL, "icc rgb mAB fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc rgb mAB page rasterizes");
    left = pixel_at(&image, 30, 30);
    right = pixel_at(&image, 70, 30);
    CHECK(left[0] < 20 && left[1] < 20 && left[2] < 20,
          "RGB mAB white CLUT corner maps to black");
    CHECK(right[0] > 240 && right[1] < 20 && right[2] > 50 && right[2] < 110,
          "RGB mAB matrix rotates the green PCS corner into red");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}


static void test_icc_mba_acurve(void) {
    QwPdfViewDoc *doc = open_fixture("image-icc-mba-acurve.pdf");
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    const uint8_t *left;
    const uint8_t *right;
    CHECK(doc != NULL, "icc mba acurve fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "icc mba acurve page rasterizes");
    left = pixel_at(&image, 30, 30);
    right = pixel_at(&image, 70, 30);
    CHECK(left[0] < 20 && left[1] < 20 && left[2] < 20,
          "mBA A curves invert CMYK 0 to the black corner");
    CHECK(right[0] < 20 && right[1] > 200 && right[2] < 20,
          "mBA A curves invert CMYK 255 to the green corner");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

int main(void) {
    test_options();
    test_fill_rect();
    test_clip();
    test_bezier();
    test_shading();
    test_budget_and_scale();
    test_locked();
    test_image();
    test_indexed_and_cmyk();
    test_image_smask();
    test_jpeg_image();
    test_jp2_image();
    test_stroke();
    test_viewport_and_truncation();
    test_alpha();
    test_blend_mode();
    test_text();
    test_form_text();
    test_annotation_appearance();
    test_text_render_modes();
    test_form_soft_mask();
    test_form_image();
    test_transparency_group();
    test_knockout_group();
    test_icc_image();
    test_type3_text();
    test_type3_invisible();
    test_jpx_alpha();
    test_jpx_alpha_smask();
    test_image_decode_flip();
    test_ocg_hidden();
    test_ocg_objects();
    test_ocg_softmask_pattern();
    test_lab_image();
    test_icc_cmyk();
    test_icc_gray();
    test_calrgb();
    test_icc_lab();
    test_calgray();
    test_icc_mft1();
    test_icc_mab();
    test_icc_mba();
    test_icc_mab_acurve();
    test_icc_mba_acurve();
    test_icc_rgb_mab();
    test_icc_mab_mcurve();
    test_thumbnail();
    test_combo_scene();
    test_annotation_types();
    test_page_rotation();
    test_annotated_rotation();
    test_repeated_text();
    test_text_differences();
    test_cff_text();
    test_subset_code_text();
    test_type0_text();
    test_type0_cff_text();
    test_soft_mask();
    test_radial_shading();
    test_mesh();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_test: ok\n");
    return 0;
}
