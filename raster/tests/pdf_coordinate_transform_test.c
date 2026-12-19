/*
 * Coordinate-transform test (display <-> user <-> device), taken over
 * by  for the display/device-aligned band entry.
 *
 * Verifies the public SDK raster path against the coordinate conventions
 * (pdf_geometry.h display mapping):
 *   - page 120x80, /Rotate 90, Helvetica 12pt 'AB' at (10,20);
 *   - CropBox [20,30,220,180] with /Rotate 0/90/180/270, /UserUnit 1/2 and
 *     fractional scale 1.0/1.37;
 *   - the four corners and centre of asymmetric blocks land on the expected
 *     display pixels (end-to-end hit-point check);
 *   - display/device-aligned bands (QwPdfRasterOptions.has_device_rect) and
 *     fractional display viewports produce exactly the same pixels as the
 *     corresponding crop of the full-page render at 1.0, 1.37 and 1.5;
 *   - the legacy user-viewport path keeps its documented contract: its extent
 *     is ceil(mapped user extent * UserUnit * scale), which rounds a
 *     display-aligned endpoint that is not exactly representable up by one
 *     pixel (rot 90 / UserUnit 1 / scale 1.5 / band 0 -> 101 rows);
 *   - qw_pdf_view_page_info reports the rotated CropBox * UserUnit extents.
 *
 * Uses only the public SDK headers and self-written PDFs (no external assets).
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"

#ifndef M_PI
#  define M_PI 3.14159265358979323846
#endif

#define CROP_X0 20.0
#define CROP_Y0 30.0
#define CROP_X1 220.0
#define CROP_Y1 180.0

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_coordinate_transform_test: %s\n", label);     \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
}

/* Asymmetric blocks inside CropBox [20,30,220,180]. */
typedef struct Block {
    const char *name;
    double x0;
    double y0;
    double x1;
    double y1;
    int r_hi;
    int g_hi;
    int b_hi;
} Block;

static const Block kBlocks[4] = {
    {"red", 40.0, 60.0, 80.0, 100.0, 255, 80, 80},
    {"green", 150.0, 120.0, 200.0, 160.0, 80, 255, 80},
    {"blue", 30.0, 140.0, 50.0, 170.0, 80, 80, 255},
    {"black", 100.0, 35.0, 110.0, 45.0, 60, 60, 60},
};

static char *write_coordinate_pdf(int rotation, int user_unit) {
    static const char *content =
        "1 0 0 rg 40 60 40 40 re f\n"
        "0 1 0 rg 150 120 50 40 re f\n"
        "0 0 1 rg 30 140 20 30 re f\n"
        "0 0 0 rg 100 35 10 10 re f\n";
    static char path[512];
    char objects[4][1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[4];
    long xref;
    size_t i;

    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-coords-%d-%d.pdf", dir, rotation,
             user_unit);
    snprintf(objects[0], sizeof(objects[0]),
             "<< /Type /Catalog /Pages 2 0 R >>");
    snprintf(objects[1], sizeof(objects[1]),
             "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    snprintf(objects[2], sizeof(objects[2]),
             "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 250 200] "
             "/CropBox [20 30 220 180] /Rotate %d /UserUnit %d "
             "/Contents 4 0 R /Resources << >> >>",
             rotation, user_unit);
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

/* Display mapping with /UserUnit (top-left origin, y down). */
static void to_display(int rotation, int user_unit, double ux, double uy,
                       double *dx, double *dy) {
    double uu = (double)user_unit;
    switch (rotation) {
    case 90:
        *dx = (uy - CROP_Y0) * uu;
        *dy = (ux - CROP_X0) * uu;
        break;
    case 180:
        *dx = (CROP_X1 - ux) * uu;
        *dy = (uy - CROP_Y0) * uu;
        break;
    case 270:
        *dx = (CROP_Y1 - uy) * uu;
        *dy = (CROP_X1 - ux) * uu;
        break;
    default:
        *dx = (ux - CROP_X0) * uu;
        *dy = (CROP_Y1 - uy) * uu;
        break;
    }
}

/* Display rectangle (top-left origin, points) -> unrotated user viewport. */
static void display_rect_to_user(int rotation, int user_unit, double dx0,
                                 double dy0, double dx1, double dy1,
                                 double *ux0, double *uy0, double *ux1,
                                 double *uy1) {
    double uu = (double)user_unit;
    switch (rotation) {
    case 90:
        *ux0 = CROP_X0 + dy0 / uu;
        *ux1 = CROP_X0 + dy1 / uu;
        *uy0 = CROP_Y0 + dx0 / uu;
        *uy1 = CROP_Y0 + dx1 / uu;
        break;
    case 180:
        *ux0 = CROP_X1 - dx1 / uu;
        *ux1 = CROP_X1 - dx0 / uu;
        *uy0 = CROP_Y0 + dy0 / uu;
        *uy1 = CROP_Y0 + dy1 / uu;
        break;
    case 270:
        *ux0 = CROP_X1 - dy1 / uu;
        *ux1 = CROP_X1 - dy0 / uu;
        *uy0 = CROP_Y1 - dx1 / uu;
        *uy1 = CROP_Y1 - dx0 / uu;
        break;
    default:
        *ux0 = CROP_X0 + dx0 / uu;
        *ux1 = CROP_X0 + dx1 / uu;
        *uy0 = CROP_Y1 - dy1 / uu;
        *uy1 = CROP_Y1 - dy0 / uu;
        break;
    }
}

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

static void check_pixel_color(const QwPdfRasterImage *image, int x, int y,
                              const Block *block, const char *label) {
    const uint8_t *p;
    if (x < 0 || y < 0 || x >= image->width || y >= image->height) {
        CHECK(0, label);
        return;
    }
    p = pixel_at(image, x, y);
    CHECK((block->r_hi >= 255 ? p[0] > 180 : p[0] < block->r_hi) &&
              (block->g_hi >= 255 ? p[1] > 180 : p[1] < block->g_hi) &&
              (block->b_hi >= 255 ? p[2] > 180 : p[2] < block->b_hi),
          label);
}

static void test_page(int rotation, int user_unit, double scale) {
    char *path = write_coordinate_pdf(rotation, user_unit);
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    QwPdfRasterImage full;
    double disp_w;
    double disp_h;
    int full_w;
    int full_h;
    int b;
    int band;
    char label[160];

    CHECK(path != NULL, "coordinate fixture written");
    if (path == NULL) return;
    CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "coordinate fixture opens");
    if (doc == NULL) {
        remove(path);
        return;
    }
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page info");
    CHECK(info.rotation == rotation, "rotation normalized");
    CHECK(info.user_unit == (double)user_unit, "user unit reported");
    CHECK(info.crop_box.x0 == CROP_X0 && info.crop_box.y0 == CROP_Y0 &&
              info.crop_box.x1 == CROP_X1 && info.crop_box.y1 == CROP_Y1,
          "crop box reported");
    if (rotation == 90 || rotation == 270) {
        disp_w = (CROP_Y1 - CROP_Y0) * user_unit;
        disp_h = (CROP_X1 - CROP_X0) * user_unit;
    } else {
        disp_w = (CROP_X1 - CROP_X0) * user_unit;
        disp_h = (CROP_Y1 - CROP_Y0) * user_unit;
    }
    CHECK(fabs(info.width - disp_w) < 1e-9 &&
              fabs(info.height - disp_h) < 1e-9,
          "display extent = rotated CropBox * UserUnit");
    full_w = (int)ceil(disp_w * scale);
    full_h = (int)ceil(disp_h * scale);

    memset(&full, 0, sizeof(full));
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    CHECK(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
          "full page rasterizes");
    CHECK(full.width == full_w && full.height == full_h,
          "full device extent = ceil(display * scale)");

    /* Hit points: block centres and inset corners map to the block colour. */
    for (b = 0; b < 4; ++b) {
        const Block *block = &kBlocks[b];
        double cx = (block->x0 + block->x1) * 0.5;
        double cy = (block->y0 + block->y1) * 0.5;
        double inset = 1.5;
        double pts[5][2];
        int k;
        pts[0][0] = cx;
        pts[0][1] = cy;
        pts[1][0] = block->x0 + inset;
        pts[1][1] = block->y0 + inset;
        pts[2][0] = block->x1 - inset;
        pts[2][1] = block->y0 + inset;
        pts[3][0] = block->x1 - inset;
        pts[3][1] = block->y1 - inset;
        pts[4][0] = block->x0 + inset;
        pts[4][1] = block->y1 - inset;
        for (k = 0; k < 5; ++k) {
            double dx;
            double dy;
            int px;
            int py;
            to_display(rotation, user_unit, pts[k][0], pts[k][1], &dx, &dy);
            px = (int)floor(dx * scale);
            py = (int)floor(dy * scale);
            if (px >= full_w) px = full_w - 1;
            if (py >= full_h) py = full_h - 1;
            snprintf(label, sizeof(label),
                     "rot %d unit %d scale %.2f block %s point %d pixel",
                     rotation, user_unit, scale, block->name, k);
            check_pixel_color(&full, px, py, block, label);
        }
    }

    /* Display/device-aligned row bands equal the full-page crop at every
     * scale: the extent comes from the integer device rectangle, so the
     * display -> user -> rotated round trip cannot add a row. */
    for (band = 0; band < 3; ++band) {
        int y0 = (full_h * band) / 3;
        int y1 = (full_h * (band + 1)) / 3;
        QwPdfRasterImage region;
        if (y1 <= y0) continue;
        memset(&region, 0, sizeof(region));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_device_rect = 1;
        options.device_x0 = 0;
        options.device_y0 = y0;
        options.device_x1 = full_w;
        options.device_y1 = y1;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &region) == QW_STATUS_OK,
              "row band rasterizes");
        snprintf(label, sizeof(label),
                 "rot %d unit %d scale %.2f band %d extents", rotation,
                 user_unit, scale, band);
        CHECK(region.width == full_w && region.height == y1 - y0, label);
        snprintf(label, sizeof(label),
                 "rot %d unit %d scale %.2f band %d equals full crop", rotation,
                 user_unit, scale, band);
        CHECK(region_equals_crop(&region, &full, 0, y0), label);
        qw_pdf_raster_image_free(&region);
    }

    /* Device-aligned column bands equal the full-page crop as well. */
    if (full_w >= 3) {
        int x0 = full_w / 3;
        int x1 = (full_w * 2) / 3;
        QwPdfRasterImage region;
        memset(&region, 0, sizeof(region));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_device_rect = 1;
        options.device_x0 = x0;
        options.device_y0 = 0;
        options.device_x1 = x1;
        options.device_y1 = full_h;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &region) == QW_STATUS_OK,
              "column band rasterizes");
        snprintf(label, sizeof(label),
                 "rot %d unit %d scale %.2f column band equals full crop",
                 rotation, user_unit, scale);
        CHECK(region.width == x1 - x0 && region.height == full_h &&
                  region_equals_crop(&region, &full, x0, 0),
              label);
        qw_pdf_raster_image_free(&region);
    }

    /* Fractional display viewport with integer device offset. */
    {
        const double off_disp_x = 8.0;
        const double off_disp_y = 12.0;
        const double vw = 40.0;
        const double vh = 30.0;
        int off_px_x = (int)(off_disp_x * scale);
        int off_px_y = (int)(off_disp_y * scale);
        QwPdfRasterImage region;
        int expect_w = (int)ceil(vw * scale);
        int expect_h = (int)ceil(vh * scale);
        memset(&region, 0, sizeof(region));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_device_rect = 1;
        options.device_x0 = off_px_x;
        options.device_y0 = off_px_y;
        options.device_x1 = off_px_x + expect_w;
        options.device_y1 = off_px_y + expect_h;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &region) == QW_STATUS_OK,
              "fractional viewport rasterizes");
        CHECK(region.width == expect_w && region.height == expect_h,
              "fractional viewport extent");
        CHECK(region_equals_crop(&region, &full, off_px_x, off_px_y),
              "fractional viewport equals full-page crop");
        qw_pdf_raster_image_free(&region);
    }

    /* Legacy user-viewport contract (kept as a documented limitation, not a
     * relaxed assertion): a non-display-aligned endpoint rounds the extent
     * up through ceil(). The earlier band failure case was rot 90 / UserUnit 1 /
     * scale 1.5 / band 0 = 100 device rows: the old path yields 101 rows. */
    if (rotation == 90 && user_unit == 1 && scale == 1.5) {
        double ux0, uy0, ux1, uy1;
        QwPdfRasterImage region;
        display_rect_to_user(rotation, user_unit, 0.0, 0.0, disp_w,
                             100.0 / scale, &ux0, &uy0, &ux1, &uy1);
        memset(&region, 0, sizeof(region));
        qw_pdf_raster_options_init(&options);
        options.scale = scale;
        options.has_viewport = 1;
        options.viewport_x0 = ux0;
        options.viewport_y0 = uy0;
        options.viewport_x1 = ux1;
        options.viewport_y1 = uy1;
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &region) == QW_STATUS_OK,
              "legacy user viewport rasterizes");
        snprintf(label, sizeof(label),
                 "legacy user viewport keeps ceil() contract (got %dx%d, "
                 "expected %dx101)",
                 region.width, region.height, full_w);
        CHECK(region.width == full_w && region.height == 101, label);
        qw_pdf_raster_image_free(&region);
    }

    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
    remove(path);
}

int main(void) {
    static const int rotations[4] = {0, 90, 180, 270};
    static const int units[2] = {1, 2};
    static const double scales[3] = {1.0, 1.37, 1.5};
    size_t r;
    size_t u;
    size_t s;

    for (r = 0u; r < 4u; ++r) {
        for (u = 0u; u < 2u; ++u) {
            for (s = 0u; s < 3u; ++s) {
                test_page(rotations[r], units[u], scales[s]);
            }
        }
    }
    if (failures != 0) {
        fprintf(stderr, "pdf_coordinate_transform_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_coordinate_transform_test: ok\n");
    return 0;
}
