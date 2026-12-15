#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_region_test: %s\n", label);            \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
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

int main(void) {
    test_region_invariant();
    test_user_unit_regions();
    test_band_stitching();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_region_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_region_test: ok\n");
    return 0;
}
