/* pdf_raster_layers_test behavior tests. Fixtures come from QW_PDF_RASTER_DATA_DIR. */
#define QW_RASTER_TEST_NAME "pdf_raster_layers_test"

#include "pdf_raster_test_util.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#if defined(__APPLE__)
#include "darwin_memory.h"
#endif
#endif

/* ASan shadow/quarantine growth is observed in process-private pages even
 * when the document arena and application allocations are stable. Only an
 * explicit sanitizer run may defer this OS-level threshold; functional and
 * arena assertions remain active. Release/default runs keep the bound. */
static int sanitizer_metrics_deferred(void) {
    const char *mode = getenv("QUIREWISE_SANITIZER_METRICS");
    return mode != NULL && strcmp(mode, "defer") == 0;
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
#elif defined(__APPLE__)
    return darwin_resident_kb(NULL);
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

/*
 * Display space is the rotated CropBox with a lower-left origin and y up; this
 * is the mapping the Engine shim applies for qwv_raster_page_ex(). The raster
 * entry point itself only accepts unrotated user-space viewports.
 */

/* Exact byte comparison of a region against the same-position crop of a full
 * page render. */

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

/* Change only the layer visibility and rectangle extents in memory.
 * Equal-length edits preserve all xref offsets and the tile stream length. */
static void test_tiled_layer_coverage(void) {
    unsigned char input[2048];
    const char *path = fixture_path("ocg-pattern.pdf");
    FILE *file = path ? fopen(path, "rb") : NULL;
    size_t size, i, toggle = 0, matches = 0;
    int gaps, visible;
    CHECK(file != NULL, "open the optional-content tile fixture");
    if (!file) return;
    size = fread(input, 1, sizeof(input), file);
    fclose(file);
    for (i = 0; i + 4 <= size; ++i) {
        if (memcmp(input + i, "/OFF", 4) == 0) {
            toggle = i;
            ++matches;
        }
    }
    CHECK(size < sizeof(input) && matches == 1, "unique layer toggle");
    if (size == sizeof(input) || matches != 1) return;
    for (gaps = 0; gaps < 2; ++gaps) {
        if (gaps) {
            matches = 0;
            for (i = 0; i + 10 <= size; ++i) {
                if (memcmp(input + i, "10 10 re f", 10) == 0) {
                    memcpy(input + i, " 6  4 re f", 10);
                    ++matches;
                }
            }
            CHECK(matches == 2, "resize both layer rectangles");
            if (matches != 2) return;
        }
        for (visible = 0; visible < 2; ++visible) {
            QwPdfViewDoc *doc = NULL;
            QwPdfRasterImage image = {0};
            QwPdfRasterOptions options;
            size_t mismatches = 0;
            int x, y;
            memcpy(input + toggle, visible ? "/ON " : "/OFF", 4);
            CHECK(qw_pdf_view_open_memory(input, size, NULL, &doc, NULL) ==
                  QW_STATUS_OK && doc, "open in-memory tile variant");
            if (!doc) continue;
            qw_pdf_raster_options_init(&options);
            options.scale = 1.0;
            CHECK(qw_pdf_raster_page(doc, 0, &options, &image) == QW_STATUS_OK &&
                  image.width == 100 && image.height == 60 &&
                  image.bytes == 24000 && image.pixels && !image.truncated,
                  "render all sixty pattern cells");
            if (image.pixels && image.width == 100 && image.height == 60 &&
                image.bytes == 24000) {
                for (y = 0; y < 60; ++y) {
                    for (x = 0; x < 100; ++x) {
                        const uint8_t *p = pixel_at(&image, x, y);
                        int ink = !gaps || (x % 10 < 6 && (59 - y) % 10 < 4);
                        if (p[0] != (ink && visible ? 0 : 255) ||
                            p[1] != (ink ? 0 : 255) ||
                            p[2] != (ink && !visible ? 0 : 255) || p[3] != 255)
                            ++mismatches;
                    }
                }
                printf("tile coverage: visible=%d gaps=%d mismatches=%zu/6000\n",
                       visible, gaps, mismatches);
                CHECK(mismatches == 0, "layer visibility and tile gaps at every pixel");
            }
            qw_pdf_raster_image_free(&image);
            qw_pdf_view_close(doc);
        }
    }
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
        if (sanitizer_metrics_deferred() &&
            private_last - private_first >= 4096) {
            printf("QUIREWISE_SANITIZER_METRICS=defer: private-byte bound "
                   "not asserted in this instrumented run (arena bound checked)\n");
        } else {
            CHECK(private_last - private_first < 4096,
                  "repeated renders do not grow process private bytes");
        }
    }
    qw_pdf_view_close(doc);
}

int main(void) {
    test_render_memory();
    test_transparency_group();
    test_knockout_group();
    test_type3_invisible();
    test_jpx_alpha();
    test_jpx_alpha_smask();
    test_image_decode_flip();
    test_ocg_hidden();
    test_ocg_objects();
    test_ocg_softmask_pattern();
    test_tiled_layer_coverage();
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
    if (failures != 0) {
        fprintf(stderr, "%s: %d failure(s)\n", QW_RASTER_TEST_NAME, failures);
        return 1;
    }
    printf("%s: ok\n", QW_RASTER_TEST_NAME);
    return 0;
}
