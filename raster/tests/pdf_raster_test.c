/* pdf_raster_test behavior tests. Fixtures come from QW_PDF_RASTER_DATA_DIR. */
#define QW_RASTER_TEST_NAME "pdf_raster_test"

#include "pdf_raster_test_util.h"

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
    red = pixel_at(&image, 2, 2);
    green = pixel_at(&image, 7, 2);
    CHECK(red[0] > 200 && red[1] < 80 && red[2] < 80,
          "image left half is red");
    CHECK(green[1] > 200 && green[0] < 80 && green[2] < 80,
          "image right half is green");
    CHECK(pixel_at(&image, 2, 5)[2] > 200 && is_white(pixel_at(&image, 7, 5)),
          "the second scanline is blue and white");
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
    options.max_pixels = 24u;
    options.allow_truncated = 1;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "truncated raster returns an image");
    CHECK(image.truncated == 1, "truncated flag");
    CHECK(image.width == 12 && image.height == 2, "truncated height");
    CHECK(image.bytes <= 24u * 4u, "truncated image respects the budget");
    qw_pdf_raster_image_free(&image);

    memset(&image, 0, sizeof(image));
    qw_pdf_raster_options_init(&options);
    options.has_viewport = 1;
    options.viewport_x0 = 2.0;
    options.viewport_y0 = 2.0;
    options.viewport_x1 = 14.0;
    options.viewport_y1 = 6.0;
    options.max_pixels = 10u; /* less than one 12-pixel row */
    options.allow_truncated = 1;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "truncation never allocates past a sub-row budget");
    CHECK(image.pixels == NULL, "budget failure allocates no pixels");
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

/* The first row paints the glyphs, the second uses them as a clipping path.
 * The embedded test font has overlapping strokes, a reversed counter,
 * a contour of four off-curve points and a 0.12-pixel horizontal stem. */
static void test_text_run_regressions(void) {
    static const struct {
        const char *name;
        const char *expectation;
        size_t count;
        struct { int x, y, value; } samples[6];
    } cases[] = {
        {"clip-runs.pdf", "TJ and Tj contribute to the same text clip", 3,
         {{15, 20, 0}, {35, 20, 0}, {75, 20, 0}}},
        {"glyph-position.pdf", "scale, rise and advances follow Tm", 3,
         {{14, 11, 0}, {73, 31, 0}, {70, 42, 0}}},
        {"glyph-state.pdf", "Q restores font, leading and rendering mode", 3,
         {{15, 20, 0}, {5, 60, 0}, {15, 60, 255}}},
        {"glyph-stroke.pdf", "closed contours and restored stroke state", 3,
         {{15, 32, 0}, {30, 55, 0}, {30, 57, 255}}},
        {"glyph-long.pdf", "hex and escaped strings advance past byte 512", 6,
         {{3, 25, 0}, {10, 25, 255}, {30, 25, 0},
          {3, 65, 0}, {10, 65, 255}, {30, 65, 0}}},
        {"glyph-signed.pdf", "negative and zero font sizes are preserved", 2,
         {{20, 25, 0}, {5, 70, 255}}},
        {"glyph-forms.pdf", "same font name in separate Form resources", 4,
         {{15, 25, 0}, {95, 25, 0}, {55, 25, 255}, {45, 25, 0}}},
        {"glyph-cff-scale.pdf", "CFF optional width and independent axes", 2,
         {{30, 55, 0}, {90, 25, 255}}},
        {"glyph-cff-skew.pdf", "CFF shear moves both sides of the glyph", 3,
         {{20, 25, 255}, {40, 25, 0}, {80, 25, 0}}},
        {"glyph-type3-state.pdf", "Type 3 paint stays inside the CharProc", 2,
         {{40, 25, 0}, {70, 25, 0}}}
    };
    QwPdfRasterOptions options;
    size_t i, j;
    qw_pdf_raster_options_init(&options);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        QwPdfViewDoc *doc = open_fixture(cases[i].name);
        QwPdfRasterImage image = {0};
        CHECK(doc != NULL, cases[i].name);
        if (doc == NULL) continue;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              cases[i].name);
        CHECK(image.width == 120 && image.height == 80 && image.pixels != NULL,
              cases[i].name);
        if (image.width == 120 && image.height == 80 && image.pixels != NULL) {
            for (j = 0; j < cases[i].count; ++j) {
                const uint8_t *p = pixel_at(&image, cases[i].samples[j].x,
                                            cases[i].samples[j].y);
                int value = cases[i].samples[j].value;
                CHECK(p[0] == value && p[1] == value && p[2] == value,
                      cases[i].expectation);
            }
            if (strcmp(cases[i].name, "clip-runs.pdf") == 0) {
                CHECK(memcmp(image.pixels, pixel_at(&image, 0, 40),
                             40u * 120u * 4u) == 0,
                      "splitting a text clip across runs preserves its coverage");
            } else if (strcmp(cases[i].name, "glyph-type3-state.pdf") == 0) {
                const uint8_t *p = pixel_at(&image, 10, 25);
                CHECK(p[0] == 255 && p[1] == 0 && p[2] == 0,
                      "Type 3 color applies inside the CharProc");
            }
        }
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
}

static void test_glyph_winding(void) {
    QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
    QwPdfRasterImage image = {0};
    QwPdfRasterOptions options;
    int y;
    CHECK(doc != NULL, "glyph winding fixture opens");
    if (doc == NULL) return;
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "glyph winding page rasterizes");
    CHECK(image.width == 120 && image.height == 80 && image.pixels != NULL,
          "glyph winding page dimensions");
    if (image.width == 120 && image.height == 80 && image.pixels != NULL) {
        CHECK(pixel_at(&image, 15, 20)[0] == 0,
              "overlapping strokes retain their intersection");
        CHECK(pixel_at(&image, 35, 20)[0] == 0 &&
                  pixel_at(&image, 45, 20)[0] == 255,
              "opposite winding leaves a counter open");
        CHECK(pixel_at(&image, 75, 20)[0] == 0 &&
                  abs((int)pixel_at(&image, 66, 29)[0] -
                      (int)pixel_at(&image, 83, 29)[0]) <= 2 &&
                  abs((int)pixel_at(&image, 66, 10)[0] -
                      (int)pixel_at(&image, 66, 29)[0]) <= 2,
              "implicit endpoints preserve all four curve quadrants");
        CHECK(pixel_at(&image, 105, 19)[0] >= 220 &&
                  pixel_at(&image, 105, 19)[0] <= 226,
              "thin stem gets fractional coverage");
        for (y = 0; y < 40; ++y) {
            CHECK(memcmp(pixel_at(&image, 0, y), pixel_at(&image, 0, y + 40),
                         120u * 4u) == 0, "glyph fill and clip agree");
        }
    }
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
    CHECK(pixel_at(&image, 22, 13)[0] < 80u,
          "Identity-H selects glyph 1 in a name-keyed CFF");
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
    size_t ink = 0u;
    size_t edges = 0u;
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
        ink += 255u - p[0];
        if (p[0] > 0u && p[0] < 255u) ++edges;
    }
    CHECK(ink > 60u * 255u && ink < 80u * 255u, "five glyphs retain their ink");
    CHECK(edges > 0u, "glyph boundaries have partial pixel coverage");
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
    top_left = pixel_at(&image, 15, 15);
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

static void test_scan_form_mask(void) {
    QwPdfViewDoc *doc = open_fixture("scan-form-mask.pdf");
    QwPdfRasterImage image = {0};
    QwPdfRasterOptions options;
    const uint8_t *pixel;
    CHECK(doc != NULL, "scan with a masked form opens");
    if (doc == NULL) return;
    qw_pdf_raster_options_init(&options);
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
          "scan and masked form rasterize");
    if (image.pixels != NULL) {
        CHECK(image.ops_skipped == 0u, "both JBIG2 images and the form draw");
        CHECK(pixel_at(&image, 10, 10)[0] == 0 &&
                  pixel_at(&image, 70, 10)[0] == 255 &&
                  pixel_at(&image, 110, 10)[0] == 0,
              "JBIG2 first row, polarity and inverse Decode");
        pixel = pixel_at(&image, 10, 60);
        CHECK(pixel[0] >= 127 && pixel[0] <= 128,
              "one-pixel stripes retain half their ink at half size");
        pixel = pixel_at(&image, 35, 10);
        CHECK(pixel[0] == 255 && pixel[1] == 191 && pixel[2] == 191,
              "form-local Im0 applies half mask and half group opacity once");
        CHECK(pixel_at(&image, 55, 10)[1] == 255,
              "transparent half of the form preserves the scan");
    }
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
    test_scan_form_mask();
    test_icc_image();
    test_type3_text();
    test_repeated_text();
    test_text_differences();
    test_cff_text();
    test_subset_code_text();
    test_glyph_winding();
    test_text_run_regressions();
    test_type0_text();
    test_type0_cff_text();
    test_soft_mask();
    test_radial_shading();
    test_mesh();
    if (failures != 0) {
        fprintf(stderr, "%s: %d failure(s)\n", QW_RASTER_TEST_NAME, failures);
        return 1;
    }
    printf("%s: ok\n", QW_RASTER_TEST_NAME);
    return 0;
}

