#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#endif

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

/* Process private bytes, or -1 when the platform has no cheap counter. */
static long private_kb(void) {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters;
    memset(&counters, 0, sizeof(counters));
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              (PROCESS_MEMORY_COUNTERS *)&counters,
                              sizeof(counters))) {
        return -1;
    }
    return (long)(counters.PrivateUsage / 1024u);
#else
    FILE *file = fopen("/proc/self/statm", "r");
    long size = 0;
    long resident = 0;
    if (file == NULL) {
        return -1;
    }
    if (fscanf(file, "%ld %ld", &size, &resident) != 2) {
        resident = -1;
    }
    fclose(file);
    return resident < 0 ? -1 : resident * (long)(sysconf(_SC_PAGESIZE) / 1024);
#endif
}

/*
 * Writes a one-page coordinate PDF: CropBox [20 30 220 330] (non-zero origin),
 * five asymmetric colour blocks in user space and /Rotate = rotation. Returns
 * the path in a static buffer, or NULL.
 */
static char *write_coordinate_pdf(int rotation) {
    static const char *content =
        "1 0 0 rg 30 40 60 80 re f\n"
        "0.2 0.7 0.2 rg 150 240 60 80 re f\n"
        "0 0 1 rg 20 200 50 130 re f\n"
        "0 0 0 rg 100 30 40 60 re f\n"
        "1 0.85 0 rg 100 150 120 30 re f\n";
    static char path[512];
    char objects[4][1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[4];
    long xref;
    size_t i;

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-coords-%d.pdf", dir, rotation);
    snprintf(objects[0], sizeof(objects[0]),
             "<< /Type /Catalog /Pages 2 0 R >>");
    snprintf(objects[1], sizeof(objects[1]),
             "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2], sizeof(objects[2]),
             "<< /Type /Page /Parent 2 0 R /MediaBox [20 30 220 330] "
             "/CropBox [20 30 220 330] /Rotate %d /Contents 4 0 R "
             "/Resources << >> >>",
             rotation);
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

/*
 * One-page /UserUnit fixture: CropBox [10 20 110 70] (100x50 user units),
 * /UserUnit 2, /Rotate = rotation. Display size is 200x100 pt for 0/180 and
 * 100x200 pt for 90/270. Blocks in user space:
 *   red (20,30)-(50,60), blue (70,25)-(100,45), black (10,20)-(14,24).
 */
static char *write_userunit_pdf(int rotation) {
    static const char *content =
        "1 0 0 rg 20 30 30 30 re f\n"
        "0 0 1 rg 70 25 30 20 re f\n"
        "0 0 0 rg 10 20 4 4 re f\n";
    static char path[512];
    char objects[4][1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[4];
    long xref;
    size_t i;

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-uu-%d.pdf", dir, rotation);
    snprintf(objects[0], sizeof(objects[0]),
             "<< /Type /Catalog /Pages 2 0 R >>");
    snprintf(objects[1], sizeof(objects[1]),
             "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2], sizeof(objects[2]),
             "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 120 80] "
             "/CropBox [10 20 110 70] /Rotate %d /UserUnit 2 /Contents 4 0 R "
             "/Resources << >> >>",
             rotation);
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

/*
 * Band fixture: 120x90 pt page. Display top-down (rotation 0):
 *   red   x 10..20, y 70..80    green x 10..20, y 40..50
 *   blue  x 10..20, y 10..20
 *   black 1 pt rules at y 30..31 and y 60..61 (full width)
 *   black 1 pt rule at x 40..41 (full height)
 * At scale 2 the rules are exactly rows 60..61 / 120..121 and cols 80..81.
 */
static char *write_band_pdf(void) {
    static const char *content =
        "1 0 0 rg 10 10 10 10 re f\n"
        "0.2 0.7 0.2 rg 10 40 10 10 re f\n"
        "0 0 1 rg 10 70 10 10 re f\n"
        "0 0 0 rg 0 59 120 1 re f\n"
        "0 0 0 rg 0 29 120 1 re f\n"
        "0 0 0 rg 40 0 1 90 re f\n";
    static char path[512];
    char objects[4][1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[4];
    long xref;
    size_t i;

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-band.pdf", dir);
    snprintf(objects[0], sizeof(objects[0]),
             "<< /Type /Catalog /Pages 2 0 R >>");
    snprintf(objects[1], sizeof(objects[1]),
             "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2], sizeof(objects[2]),
             "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 120 90] "
             "/CropBox [0 0 120 90] /Rotate 0 /Contents 4 0 R "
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

/*
 * Helper display space here is the rotated CropBox with a lower-left origin and
 * y up. The public qwv_raster_page_ex() request instead uses display points
 * with a top-left origin and y down; the shim inverts that once. This helper
 * converts the public display rectangle into the unrotated user-space viewport
 * that qw_pdf_raster_page() itself accepts.
 */
static void display_rect_to_viewport(const QwPdfViewPageInfo *info, double x0,
                                     double y0, double x1, double y1,
                                     QwPdfRasterOptions *options) {
    const QwPdfViewBox *box = &info->crop_box;
    const double uu = info->user_unit > 0.0 ? info->user_unit : 1.0;
    double ux0;
    double uy0;
    double ux1;
    double uy1;

    /* The public display rectangle is in display points (user unit * UserUnit);
     * qw_pdf_raster_page() takes unrotated user units. */
    x0 /= uu;
    x1 /= uu;
    y0 /= uu;
    y1 /= uu;
    if (info->rotation == 90) {
        ux0 = box->x1 - y1;
        ux1 = box->x1 - y0;
        uy0 = box->y0 + x0;
        uy1 = box->y0 + x1;
    } else if (info->rotation == 180) {
        ux0 = box->x1 - x1;
        ux1 = box->x1 - x0;
        uy0 = box->y1 - y1;
        uy1 = box->y1 - y0;
    } else if (info->rotation == 270) {
        ux0 = box->x0 + y0;
        ux1 = box->x0 + y1;
        uy0 = box->y1 - x1;
        uy1 = box->y1 - x0;
    } else {
        ux0 = box->x0 + x0;
        ux1 = box->x0 + x1;
        uy0 = box->y0 + y0;
        uy1 = box->y0 + y1;
    }
    options->has_viewport = 1;
    options->viewport_x0 = ux0;
    options->viewport_y0 = uy0;
    options->viewport_x1 = ux1;
    options->viewport_y1 = uy1;
}

static QwStatus render_display_region(QwPdfViewDoc *doc,
                                      const QwPdfViewPageInfo *info, double x,
                                      double y, double width, double height,
                                      double scale, size_t max_pixels,
                                      int allow_truncated,
                                      QwPdfRasterImage *image) {
    QwPdfRasterOptions options;

    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.allow_truncated = allow_truncated;
    display_rect_to_viewport(info, x, y, x + width, y + height, &options);
    return qw_pdf_raster_page(doc, 0u, &options, image);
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
    CHECK(tl[0] > 200 && tl[1] < 60, "opaque red pixel");
    CHECK(tr[0] < 60 && tr[1] < 60, "opaque black pixel");
    CHECK(bl[0] > 200 && bl[1] > 150 && bl[1] < 230,
          "quarter alpha red is blended");
    CHECK(br[0] > 150 && br[0] < 230 && br[1] == br[0],
          "quarter alpha black is grey");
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
    CHECK(tl[0] > 200 && tl[1] > 100 && tl[1] < 160, "opaque red is halved");
    CHECK(tr[0] > 100 && tr[0] < 160 && tr[1] == tr[0],
          "opaque black with mask turns mid grey");
    CHECK(bl[0] > 200 && bl[1] > 190, "alpha and mask combine on the red half");
    CHECK(br[0] > 190 && br[1] == br[0], "translucent black turns light grey");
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
    CHECK(left[0] > 200 && left[2] < 60, "mirrored blue decodes to red");
    CHECK(right[0] < 60 && right[2] > 200, "mirrored red decodes to blue");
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

/*
 * Region invariant: a display-space region must return the same pixels as the
 * same-position crop of a full-page render. Covers a non-zero CropBox origin,
 * /Rotate 0/90/180/270, fractional scale, page edges (full quadrants touch
 * them), tiling and an insufficient pixel budget.
 */
static void test_region_invariant(void) {
    static const int rotations[4] = {0, 90, 180, 270};
    int r;

    for (r = 0; r < 4; ++r) {
        const int rotation = rotations[r];
        char label[128];
        char *path = write_coordinate_pdf(rotation);
        QwPdfViewDoc *doc = NULL;
        QwPdfViewPageInfo info;
        QwPdfRasterOptions options;
        QwPdfRasterImage full;
        double width;
        double height;
        const double scale = 2.0;
        double qx;
        double qy;
        int quadrants = 0;

        CHECK(path != NULL, "coordinate fixture is written");
        if (path == NULL) continue;
        CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
              "coordinate fixture opens");
        if (doc == NULL) {
            remove(path);
            continue;
        }

        memset(&info, 0, sizeof(info));
        CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
              "coordinate page info");
        CHECK(info.rotation == rotation, "coordinate /Rotate is normalized");
        CHECK(info.crop_box.x0 == 20.0 && info.crop_box.y0 == 30.0,
              "coordinate CropBox origin is non-zero");
        width = info.width;
        height = info.height;
        CHECK(width == (rotation == 90 || rotation == 270 ? 300.0 : 200.0),
              "rotated display width");
        CHECK(height == (rotation == 90 || rotation == 270 ? 200.0 : 300.0),
              "rotated display height");

        memset(&full, 0, sizeof(full));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
              "coordinate full page rasterizes");
        CHECK(full.width == (int)(width * scale), "full display width");
        CHECK(full.height == (int)(height * scale), "full display height");

        /* Four display-space quadrants: each equals its crop of the full
         * render and, together, the four crops partition the page. */
        for (qy = 0.0; qy < height; qy += height / 2.0) {
            for (qx = 0.0; qx < width; qx += width / 2.0) {
                QwPdfRasterImage region;
                int left = (int)(qx * scale);
                int top = (int)((height - qy - height / 2.0) * scale);
                QwStatus status;

                memset(&region, 0, sizeof(region));
                status = render_display_region(doc, &info, qx, qy,
                                               width / 2.0, height / 2.0,
                                               scale, 0u, 0, &region);
                snprintf(label, sizeof(label),
                         "rot%d quadrant %.0f,%.0f rasterizes", rotation, qx,
                         qy);
                CHECK(status == QW_STATUS_OK, label);
                if (status == QW_STATUS_OK) {
                    CHECK(region.width == (int)(width / 2.0 * scale),
                          "quadrant width");
                    CHECK(region.height == (int)(height / 2.0 * scale),
                          "quadrant height");
                    CHECK(region_equals_crop(&region, &full, left, top),
                          "quadrant equals the same crop of the full page");
                    ++quadrants;
                    qw_pdf_raster_image_free(&region);
                }
            }
        }
        CHECK(quadrants == 4, "four quadrants tile the page");

        if (rotation == 0) {
            /* Fractional scale keeps the crop offsets integral: a 40/60/120/90
             * pt rect at 1.5 px/pt lands on column 60, row 225. */
            QwPdfRasterImage fractional;
            QwPdfRasterImage region;
            const double fs = 1.5;

            memset(&fractional, 0, sizeof(fractional));
            qw_pdf_raster_options_init(&options);
            options.scale = fs;
            CHECK(qw_pdf_raster_page(doc, 0u, &options, &fractional) ==
                      QW_STATUS_OK,
                  "fractional full page rasterizes");
            memset(&region, 0, sizeof(region));
            CHECK(render_display_region(doc, &info, 40.0, 60.0, 120.0, 90.0,
                                        fs, 0u, 0, &region) == QW_STATUS_OK,
                  "fractional region rasterizes");
            CHECK(region.width == 180 && region.height == 135,
                  "fractional region dimensions");
            CHECK(region_equals_crop(&region, &fractional, 60, 225),
                  "fractional region equals the full-page crop");
            qw_pdf_raster_image_free(&region);
            qw_pdf_raster_image_free(&fractional);
        }

        {
            /* Insufficient budget: keep the top rows and report truncation. */
            QwPdfRasterImage region;
            int top = (int)((height - height / 2.0) * scale);

            memset(&region, 0, sizeof(region));
            CHECK(render_display_region(doc, &info, 0.0, 0.0, width / 2.0,
                                        height / 2.0, scale, 1500u, 1,
                                        &region) == QW_STATUS_OK,
                  "truncated region returns an image");
            CHECK(region.truncated == 1, "region reports truncation");
            CHECK(region.width == (int)(width / 2.0 * scale) &&
                      region.height >= 1,
                  "truncated region keeps its width");
            CHECK((size_t)region.width * (size_t)region.height <= 1500u,
                  "truncated region respects its pixel budget");
            CHECK(region_equals_crop(&region, &full, 0, top),
                  "truncated region matches the top of the full page");
            qw_pdf_raster_image_free(&region);

            memset(&region, 0, sizeof(region));
            CHECK(render_display_region(doc, &info, 0.0, 0.0, width / 2.0,
                                        height / 2.0, scale, 100u, 1,
                                        &region) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
                  "a budget below one row is refused, not overrun");
            CHECK(region.pixels == NULL,
                  "sub-row budget failure allocates nothing");
        }

        qw_pdf_raster_image_free(&full);
        qw_pdf_view_close(doc);
        remove(path);
    }
}

/*
 * /UserUnit must scale the display extent and the region mapping exactly
 * once: a 100x50 user-unit CropBox with /UserUnit 2 is 200x100 display
 * points, and every crop of that render keeps the same /UserUnit mapping.
 */
static void test_user_unit_regions(void) {
    static const int rotations[4] = {0, 90, 180, 270};
    /* Display pixel centres of the red / blue / black block centres at 1x. */
    static const int red_x[4] = {50, 50, 150, 50};
    static const int red_y[4] = {50, 50, 50, 150};
    static const int blue_x[4] = {150, 30, 50, 70};
    static const int blue_y[4] = {70, 150, 30, 50};
    static const int black_x[4] = {4, 4, 196, 96};
    static const int black_y[4] = {96, 4, 4, 196};
    static const int widths[4] = {200, 100, 200, 100};
    static const int heights[4] = {100, 200, 100, 200};
    int i;

    for (i = 0; i < 4; ++i) {
        const int rotation = rotations[i];
        char *path = write_userunit_pdf(rotation);
        QwPdfViewDoc *doc = NULL;
        QwPdfViewPageInfo info;
        QwPdfRasterImage one;
        QwPdfRasterImage twice;
        QwPdfRasterImage fractional;
        QwPdfRasterOptions options;
        int quadrants = 0;
        int qx;
        int qy;

        CHECK(path != NULL, "user-unit fixture is written");
        if (path == NULL) continue;
        CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
              "user-unit fixture opens");
        if (doc == NULL) {
            remove(path);
            continue;
        }
        memset(&info, 0, sizeof(info));
        CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
              "user-unit page info");
        CHECK(info.user_unit == 2.0, "UserUnit is reported");
        CHECK(info.rotation == rotation, "user-unit rotation normalized");
        CHECK(info.width == (double)widths[i] &&
                  info.height == (double)heights[i],
              "display extent includes UserUnit once");

        /* 1x full page: 200x100 (0/180) or 100x200 (90/270). */
        memset(&one, 0, sizeof(one));
        qw_pdf_raster_options_init(&options);
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &one) == QW_STATUS_OK,
              "user-unit page rasterizes at 1x");
        CHECK(one.width == widths[i] && one.height == heights[i],
              "1x raster extent includes UserUnit");
        CHECK(pixel_at(&one, red_x[i], red_y[i])[0] > 200 &&
                  pixel_at(&one, red_x[i], red_y[i])[1] < 60,
              "red block maps to the display position");
        CHECK(pixel_at(&one, blue_x[i], blue_y[i])[2] > 200 &&
                  pixel_at(&one, blue_x[i], blue_y[i])[0] < 60,
              "blue block maps to the display position");
        CHECK(pixel_at(&one, black_x[i], black_y[i])[0] < 40 &&
                  pixel_at(&one, black_x[i], black_y[i])[1] < 40 &&
                  pixel_at(&one, black_x[i], black_y[i])[2] < 40,
              "black block maps to the display position");

        /* 2x full page and four display quadrants must match exactly. */
        memset(&twice, 0, sizeof(twice));
        qw_pdf_raster_options_init(&options);
        options.scale = 2.0;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &twice) == QW_STATUS_OK,
              "user-unit page rasterizes at 2x");
        CHECK(twice.width == widths[i] * 2 && twice.height == heights[i] * 2,
              "2x raster extent includes UserUnit");
        CHECK(pixel_at(&twice, red_x[i] * 2, red_y[i] * 2)[0] > 200,
              "red block maps at 2x");
        for (qy = 0; qy < 2; ++qy) {
            for (qx = 0; qx < 2; ++qx) {
                QwPdfRasterImage region;
                double rw = (double)widths[i] / 2.0;
                double rh = (double)heights[i] / 2.0;
                int left = (int)(qx * rw * 2.0);
                int top = (int)(((double)heights[i] - qy * rh - rh) * 2.0);

                memset(&region, 0, sizeof(region));
                CHECK(render_display_region(doc, &info, qx * rw, qy * rh, rw,
                                            rh, 2.0, 0u, 0, &region) ==
                          QW_STATUS_OK,
                      "user-unit quadrant rasterizes");
                CHECK(region.width == (int)(rw * 2.0) &&
                          region.height == (int)(rh * 2.0),
                      "user-unit quadrant extent");
                CHECK(region_equals_crop(&region, &twice, left, top),
                      "user-unit quadrant equals the full-page crop");
                if (region.pixels != NULL) ++quadrants;
                qw_pdf_raster_image_free(&region);
            }
        }
        CHECK(quadrants == 4, "four user-unit quadrants tile the page");

        /* Fractional scale must keep UserUnit in the same crop position. */
        memset(&fractional, 0, sizeof(fractional));
        qw_pdf_raster_options_init(&options);
        options.scale = 1.5;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &fractional) ==
                  QW_STATUS_OK,
              "user-unit page rasterizes at 1.5x");
        {
            QwPdfRasterImage region;
            double rw = (double)widths[i] / 2.0;
            double rh = (double)heights[i] / 2.0;
            int top = (int)(((double)heights[i] - rh) * 1.5);

            memset(&region, 0, sizeof(region));
            CHECK(render_display_region(doc, &info, 0.0, 0.0, rw, rh, 1.5,
                                        0u, 0, &region) == QW_STATUS_OK,
                  "user-unit fractional region rasterizes");
            CHECK(region.width == (int)ceil(rw * 1.5) &&
                      region.height == (int)ceil(rh * 1.5),
                  "user-unit fractional region extent");
            CHECK(region_equals_crop(&region, &fractional, 0, top),
                  "user-unit fractional region equals the full-page crop");
            qw_pdf_raster_image_free(&region);
        }

        qw_pdf_raster_image_free(&fractional);
        qw_pdf_raster_image_free(&twice);
        qw_pdf_raster_image_free(&one);
        qw_pdf_view_close(doc);
        remove(path);
    }
}

/*
 * Stitch vertical bands [xs[i], starts[i] .. starts[i]+heights[i]) in
 * top-down display points and compare the concatenation byte-for-byte with the
 * full-page render. Returns 1 only when every band was full width, the rows are
 * contiguous, cover the full height, and the assembled pixels equal the
 * reference.
 */
static int stitch_bands(QwPdfViewDoc *doc, const QwPdfViewPageInfo *info,
                        const double *xs, const double *starts,
                        const double *heights, size_t count, double scale,
                        const QwPdfRasterImage *full, int *out_rows) {
    uint8_t *assembled;
    int row = 0;
    size_t i;
    int ok = 1;

    assembled = (uint8_t *)malloc(full->bytes);
    if (assembled == NULL) return 0;
    memset(assembled, 0, full->bytes);
    for (i = 0u; ok && i < count; ++i) {
        QwPdfRasterImage region;
        QwStatus status;
        double y_up = info->height - (starts[i] + heights[i]);

        memset(&region, 0, sizeof(region));
        status = render_display_region(doc, info, xs[i], y_up,
                                       info->width, heights[i], scale, 0u, 0,
                                       &region);
        if (status != QW_STATUS_OK || region.pixels == NULL ||
            region.width != full->width ||
            row + region.height > full->height) {
            ok = 0;
        } else {
            memcpy(assembled + (size_t)row * (size_t)full->width * 4u,
                   region.pixels, region.bytes);
            row += region.height;
        }
        qw_pdf_raster_image_free(&region);
    }
    if (out_rows != NULL) *out_rows = row;
    if (ok && (row != full->height ||
               memcmp(assembled, full->pixels, full->bytes) != 0)) {
        ok = 0;
    }
    free(assembled);
    return ok;
}

/*
 * Band stitching with thin rules exactly on the band boundaries. Also covers
 * 1-pixel top/bottom/left/right bands, uneven bands and a fractional scale.
 */
static void test_band_stitching(void) {
    char *path = write_band_pdf();
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    QwPdfRasterImage full;
    QwPdfRasterImage scaled;
    int rows = 0;

    CHECK(path != NULL, "band fixture is written");
    if (path == NULL) return;
    CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "band fixture opens");
    if (doc == NULL) {
        remove(path);
        return;
    }
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "band page info");
    CHECK(info.width == 120.0 && info.height == 90.0, "band display extent");

    memset(&full, 0, sizeof(full));
    qw_pdf_raster_options_init(&options);
    options.scale = 2.0;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
          "band page rasterizes at 2x");
    CHECK(full.width == 240 && full.height == 180, "band page 2x extent");
    /* Blocks: red rows 140..160, green 80..100, blue 20..40. */
    CHECK(pixel_at(&full, 30, 150)[0] > 200 &&
              pixel_at(&full, 30, 150)[1] < 60,
          "band red block lands at its 2x position");
    CHECK(pixel_at(&full, 30, 90)[1] > 150 &&
              pixel_at(&full, 30, 90)[0] < 100,
          "band green block lands at its 2x position");
    CHECK(pixel_at(&full, 30, 30)[2] > 200 &&
              pixel_at(&full, 30, 30)[0] < 60,
          "band blue block lands at its 2x position");
    /* Rule y=30..31 pt -> rows 60..61; y=60..61 pt -> rows 120..121. */
    CHECK(pixel_at(&full, 10, 59)[0] > 200, "row above the first rule is white");
    CHECK(pixel_at(&full, 10, 60)[0] < 40 &&
              pixel_at(&full, 10, 61)[0] < 40,
          "first rule covers rows 60..61");
    CHECK(pixel_at(&full, 10, 62)[0] > 200, "row below the first rule is white");
    CHECK(pixel_at(&full, 10, 119)[0] > 200,
          "row above the second rule is white");
    CHECK(pixel_at(&full, 10, 120)[0] < 40 &&
              pixel_at(&full, 10, 121)[0] < 40,
          "second rule covers rows 120..121");
    CHECK(pixel_at(&full, 10, 122)[0] > 200,
          "row below the second rule is white");
    /* Vertical rule x=40..41 pt -> cols 80..81 over the full height. */
    CHECK(pixel_at(&full, 79, 5)[0] > 200, "col before vertical rule is white");
    CHECK(pixel_at(&full, 80, 5)[0] < 40 &&
              pixel_at(&full, 81, 5)[0] < 40,
          "vertical rule covers cols 80..81");
    CHECK(pixel_at(&full, 82, 5)[0] > 200, "col after vertical rule is white");

    {
        const double xs3[3] = {0.0, 0.0, 0.0};
        const double starts3[3] = {0.0, 30.0, 60.0};
        const double heights3[3] = {30.0, 30.0, 30.0};
        CHECK(stitch_bands(doc, &info, xs3, starts3, heights3, 3u, 2.0,
                           &full, &rows) == 1,
              "three bands stitch to the full page");
        CHECK(rows == 180, "three bands cover every row exactly once");
    }
    {
        /* Boundaries at 30, 36 and 60 pt; the 30..36 band is 12 rows. */
        const double xs4[4] = {0.0, 0.0, 0.0, 0.0};
        const double starts4[4] = {0.0, 30.0, 36.0, 60.0};
        const double heights4[4] = {30.0, 6.0, 24.0, 30.0};
        CHECK(stitch_bands(doc, &info, xs4, starts4, heights4, 4u, 2.0,
                           &full, &rows) == 1,
              "uneven bands stitch to the full page");
        CHECK(rows == 180, "uneven bands cover every row exactly once");
    }
    {
        /* 1-row top band followed by a band starting on the rule boundary. */
        const double xs4[4] = {0.0, 0.0, 0.0, 0.0};
        const double starts4[4] = {0.0, 0.5, 30.0, 60.0};
        const double heights4[4] = {0.5, 29.5, 30.0, 30.0};
        CHECK(stitch_bands(doc, &info, xs4, starts4, heights4, 4u, 2.0,
                           &full, &rows) == 1,
              "one-row leading band stitches to the full page");
        CHECK(rows == 180, "one-row leading band keeps the row count");
    }
    {
        /* A single-row bottom band and single-column left/right bands. */
        QwPdfRasterImage edge;

        memset(&edge, 0, sizeof(edge));
        CHECK(render_display_region(doc, &info, 0.0, 89.5, 120.0, 0.5, 2.0,
                                    0u, 0, &edge) == QW_STATUS_OK,
              "one-row bottom band rasterizes");
        CHECK(edge.width == 240 && edge.height == 1,
              "one-row bottom band is 240x1");
        CHECK(region_equals_crop(&edge, &full, 0, 179),
              "bottom row equals the last full-page row");
        qw_pdf_raster_image_free(&edge);

        memset(&edge, 0, sizeof(edge));
        CHECK(render_display_region(doc, &info, 0.0, 0.0, 0.5, 90.0, 2.0,
                                    0u, 0, &edge) == QW_STATUS_OK,
              "one-column left band rasterizes");
        CHECK(edge.width == 1 && edge.height == 180,
              "one-column left band is 1x180");
        CHECK(region_equals_crop(&edge, &full, 0, 0),
              "left column equals the first full-page column");
        qw_pdf_raster_image_free(&edge);

        memset(&edge, 0, sizeof(edge));
        CHECK(render_display_region(doc, &info, 119.5, 0.0, 0.5, 90.0, 2.0,
                                    0u, 0, &edge) == QW_STATUS_OK,
              "one-column right band rasterizes");
        CHECK(edge.width == 1 && edge.height == 180,
              "one-column right band is 1x180");
        CHECK(region_equals_crop(&edge, &full, 239, 0),
              "right column equals the last full-page column");
        qw_pdf_raster_image_free(&edge);
    }
    {
        /* Fractional 1.5x scale: boundaries at 30/60 pt are rows 45/90. */
        const double xs3[3] = {0.0, 0.0, 0.0};
        const double starts3[3] = {0.0, 30.0, 60.0};
        const double heights3[3] = {30.0, 30.0, 30.0};

        memset(&scaled, 0, sizeof(scaled));
        qw_pdf_raster_options_init(&options);
        options.scale = 1.5;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &scaled) == QW_STATUS_OK,
              "band page rasterizes at 1.5x");
        CHECK(scaled.width == 180 && scaled.height == 135,
              "band page 1.5x extent");
        CHECK(stitch_bands(doc, &info, xs3, starts3, heights3, 3u, 1.5,
                           &scaled, &rows) == 1,
              "fractional-scale bands stitch to the full page");
        CHECK(rows == 135, "fractional-scale bands cover every row once");
        qw_pdf_raster_image_free(&scaled);
    }
    {
        /* Zero-height viewport is an argument error, not an empty image. */
        QwPdfRasterImage empty;
        QwPdfRasterOptions zero;

        memset(&empty, 0, sizeof(empty));
        qw_pdf_raster_options_init(&zero);
        zero.has_viewport = 1;
        zero.viewport_x0 = 10.0;
        zero.viewport_y0 = 10.0;
        zero.viewport_x1 = 10.0;
        zero.viewport_y1 = 20.0;
        CHECK(qw_pdf_raster_page(doc, 0u, &zero, &empty) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "zero-width viewport is rejected");
        CHECK(empty.pixels == NULL, "rejected viewport allocates nothing");
    }

    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
    remove(path);
}

/*
 * Repeatedly rendering the same page must not retain memory.
 *
 * Two leaks were real and are guarded here. The view layer copied every
 * embedded font program into the document arena once per text run, so a
 * document grew by its font size on every render. The raster never freed its
 * glyph mask or text clip on the successful exit, losing one byte per output
 * pixel per render. The arena must be stable after the first render, and
 * process private bytes must not accumulate across renders.
 */
static void test_render_memory(void) {
    QwPdfViewDoc *doc = open_fixture("text-lines.pdf");
    QwPdfRasterOptions options;
    size_t arena_first = 0u;
    size_t arena_last = 0u;
    long private_first;
    long private_last;
    int i;

    CHECK(doc != NULL, "render memory fixture opens");
    if (doc == NULL) {
        return;
    }
    qw_pdf_raster_options_init(&options);
    options.scale = 8.0;
    options.max_pixels = 4u * 1024u * 1024u;
    private_first = private_kb();
    for (i = 0; i < 30; ++i) {
        QwPdfRasterImage image;
        memset(&image, 0, sizeof(image));
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              "render memory iteration succeeds");
        qw_pdf_raster_image_free(&image);
        if (i == 1) {
            arena_first = qw_pdf_view_document_bytes(doc);
            private_first = private_kb();
        }
        arena_last = qw_pdf_view_document_bytes(doc);
        private_last = private_kb();
    }
    printf("render memory: arena %zu -> %zu bytes over 28 renders, "
           "private %ld -> %ld KiB\n",
           arena_first, arena_last, private_first, private_last);
    /*
     * The arena grows in whole 64 KiB blocks, so one late block is normal
     * housekeeping. The leak this guards used to add a whole font (megabytes)
     * per render, so a 1 MiB ceiling over 28 renders is decisive without being
     * sensitive to block granularity.
     */
    CHECK(arena_last <= arena_first + (1u * 1024u * 1024u),
          "document arena does not grow per render");
    if (private_first > 0 && private_last > 0) {
        /* 28 leaking renders of 800x480 would be ~10 MB; allow allocator noise. */
        CHECK(private_last - private_first < 4096,
              "repeated renders do not grow process private bytes");
    }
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
    test_region_invariant();
    test_user_unit_regions();
    test_band_stitching();
    test_render_memory();
    test_alpha();
    test_blend_mode();
    test_text();
    test_form_text();
    test_annotation_appearance();
    test_text_render_modes();
    test_form_soft_mask();
    test_form_image();
    test_scan_form_mask();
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
    test_glyph_winding();
    test_text_run_regressions();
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
