/*
 * Type 1 glyph geometry through the view mapping and the rasterizer.
 *
 * The deterministic fixture has three pages: square, two contours, curve.
 * Page-space regions (image y = 360 - PDF y):
 *   page 0: filled square x 120..240, y 120..240, area 14,400;
 *   page 1: squares x 120..240/y 120..240 and x 280..320/y 80..120,
 *           total area 16,000;
 *   page 2: arch x 120..240, y 150..240, area about 8,584.
 * The old three-point contour filled a right triangle of area 7,200 on page 0
 * and left (130,140) and (125,235) blank, so the area and corner samples keep
 * the two shapes apart. With a PDF that does not advertise
 * QW_PDF_TYPE1_GLYPHS the view resolves gid 0 and the page stays blank. No
 * golden is refreshed and the existing CFF/TrueType fixtures are untouched.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf/pdf_layout.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf/internal/pdf_internal.h"
#include "quirewise/pdf_view/pdf_view_layout.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_type1_test: %s\n", label);             \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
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

/* Sum of ink coverage over the page; unlike a binary pixel count it is not
 * sensitive to antialiased glyph edges. */
static double coverage_area(const QwPdfRasterImage *image) {
    size_t i;
    double area = 0.0;
    for (i = 0u; i < (size_t)image->width * (size_t)image->height; ++i) {
        const uint8_t *p = image->pixels + i * 4u;
        area += (double)(255u - p[0]) / 255.0;
    }
    return area;
}

int main(void) {
#if defined(QW_PDF_TYPE1_GLYPHS)
    static const struct {
        int gid;
        int inside_x, inside_y;
        int corner_x, corner_y;
        int outside_x, outside_y;
        double area;
        double tolerance;
    } pages[] = {
        {1, 180, 180, 130, 140, 110, 110, 14400.0, 144.0},
        {2, 180, 180, 130, 140, 250, 250, 16000.0, 160.0},
        {3, 180, 180, 125, 235, 180, 240, 8584.0, 172.0}
    };
#endif
    QwPdfRasterOptions options;
    QwPdfViewDoc *doc = open_fixture("type1/type1-geometry.pdf");
    size_t page;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    CHECK(doc != NULL, "type1 geometry fixture opens");
    if (doc == NULL) return 1;
    CHECK(qw_pdf_view_page_count(doc) == 3u, "type1 fixture has three pages");
    qw_pdf_raster_options_init(&options);
    for (page = 0u; page < 3u; ++page) {
        QwPdfRasterImage image;
        QwPdfDisplayList list;
        QwStatus status;

        memset(&list, 0, sizeof(list));
        status = qw_pdf_render_page(doc, page, &list);
        CHECK(status == QW_STATUS_OK, "type1 page builds a display list");
        if (status == QW_STATUS_OK) {
            const QwPdfLayoutSnapshot *snap =
                qw_pdf_view_layout_snapshot(list.layout);
            const QwPdfLayoutGlyph *glyph =
                snap != NULL && list.layout_glyphs != NULL &&
                        list.layout_glyph_count == 1u
                    ? qw_pdf_layout_glyph(snap,
                                          list.layout_glyphs[0].glyph_id)
                    : NULL;
            CHECK(list.layout_glyph_count == 1u && glyph != NULL,
                  "type1 page maps one layout glyph");
            if (glyph != NULL) {
#if defined(QW_PDF_TYPE1_GLYPHS)
                CHECK(glyph->gid == (uint32_t)pages[page].gid,
                      "type1 glyph id comes from the glyph-name mapping");
#else
                CHECK(glyph->gid == 0u,
                      "type1 mapping falls back to gid 0 without the gate");
#endif
            }
            qw_pdf_display_list_free(&list);
        }

        memset(&image, 0, sizeof(image));
        status = qw_pdf_raster_page(doc, page, &options, &image);
        CHECK(status == QW_STATUS_OK && image.pixels != NULL,
              "type1 page rasterizes");
        if (status != QW_STATUS_OK || image.pixels == NULL) {
            qw_pdf_raster_image_free(&image);
            continue;
        }
        CHECK(image.width == 360 && image.height == 360,
              "type1 page extents are 360x360");
        CHECK(image.ops_skipped == 0u, "type1 glyph op is applied");
#if defined(QW_PDF_TYPE1_GLYPHS)
        CHECK(fabs(coverage_area(&image) - pages[page].area) <=
                  pages[page].tolerance,
              "type1 filled area keeps the full contour");
        CHECK(pixel_at(&image, pages[page].inside_x,
                       pages[page].inside_y)[0] < 80u,
              "type1 interior is filled");
        CHECK(pixel_at(&image, pages[page].corner_x,
                       pages[page].corner_y)[0] < 80u,
              "type1 near-edge corner is filled");
        CHECK(is_white(pixel_at(&image, pages[page].outside_x,
                                pages[page].outside_y)),
              "type1 background stays clear");
        if (page == 1u) {
            CHECK(pixel_at(&image, 300, 100)[0] < 80u,
                  "type1 second contour is filled");
            CHECK(is_white(pixel_at(&image, 300, 260)) &&
                      is_white(pixel_at(&image, 250, 250)),
                  "type1 gap between contours stays clear");
        } else if (page == 2u) {
            CHECK(pixel_at(&image, 180, 210)[0] < 80u,
                  "type1 curve interior keeps the arch");
        }
#else
        CHECK(coverage_area(&image) == 0.0 &&
                  is_white(pixel_at(&image, 180, 180)),
              "type1 glyph stays undrawn without the PDF feature gate");
#endif
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_close(doc);
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_type1_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_raster_type1_test: all checks passed");
    return 0;
}
