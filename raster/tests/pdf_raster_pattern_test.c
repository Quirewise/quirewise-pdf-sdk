/* Public PDF raster test. The oracle works in page coordinates, using
 * modular arithmetic on pixel centres rather than drawing repeated tiles. */
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"
#ifdef QUIREWISE_PDF_USE_GRAPHICS
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#endif

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { WIDTH = 32, HEIGHT = 24 };
enum Scenario { BASIC, OUTER_CLIP, RESTORE_COLOR, UNUSED, PAGE_FILL, CROP_TILE, REJECT };
typedef struct PatternCase {
    const char *name;
    int dx, dy;
    int step_x, step_y;
    enum Scenario scenario;
} PatternCase;

typedef struct Buffer {
    char data[4096];
    size_t used;
} Buffer;

static int append(Buffer *out, const char *format, ...) {
    size_t room = sizeof(out->data) - out->used;
    int count;
    va_list args;
    va_start(args, format);
    count = vsnprintf(out->data + out->used, room, format, args);
    va_end(args);
    if (count < 0 || (size_t)count >= room) return 0;
    out->used += (size_t)count;
    return 1;
}

static int build_pdf(const PatternCase *sample, Buffer *pdf) {
    static const char tile[] = "1 0 0 rg 1 1 4 3 re f";
    const char *bbox = sample->scenario == CROP_TILE ? "0 0 4 3" : "0 0 8 6";
    Buffer page = {{0}, 0};
    size_t offset[6], xref;
    int i;
    if (sample->scenario == RESTORE_COLOR &&
        !append(&page, "0 0 1 rg 0 0 2 2 re f q ")) return 0;
    /* Complete a solid paint before hitting the unsupported pattern. */
    if (sample->scenario == REJECT &&
        !append(&page, "0 0 1 rg 0 0 2 2 re f ")) return 0;
    if (sample->scenario == OUTER_CLIP &&
        !append(&page, "7 5 17 12 re W n ")) return 0;
    if (!append(&page, "/Pattern cs /P1 scn ")) return 0;
    if (sample->scenario == UNUSED) {
        if (!append(&page, "0 0 1 rg 12 7 5 4 re f")) return 0;
    } else if (sample->scenario == PAGE_FILL) {
        if (!append(&page, "0 0 32 24 re f")) return 0;
    } else if (!append(&page, "3 2 26 20 re f")) return 0;
    if (sample->scenario == RESTORE_COLOR &&
        !append(&page, " Q 30 22 2 2 re f")) return 0;

    if (!append(pdf, "%%PDF-1.4\n")) return 0;
    offset[1] = pdf->used;
    if (!append(pdf, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"))
        return 0;
    offset[2] = pdf->used;
    if (!append(pdf, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
                     "endobj\n")) return 0;
    offset[3] = pdf->used;
    if (!append(pdf, "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %d %d]"
                     " /Resources << /Pattern << /P1 5 0 R >> >>"
                     " /Contents 4 0 R >>\nendobj\n", WIDTH, HEIGHT)) return 0;
    offset[4] = pdf->used;
    if (!append(pdf, "4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\n"
                     "endobj\n", page.used, page.data)) return 0;
    offset[5] = pdf->used;
    if (!append(pdf, "5 0 obj\n<< /Type /Pattern /PatternType 1 /PaintType 1"
                     " /TilingType 1 /BBox [%s] /XStep %d /YStep %d"
                     " /Matrix [1 0 0 1 %d %d] /Resources << >> /Length %zu >>\n"
                     "stream\n%s\nendstream\nendobj\n",
                bbox, sample->step_x, sample->step_y, sample->dx, sample->dy,
                sizeof(tile) - 1, tile)) return 0;
    xref = pdf->used;
    if (!append(pdf, "xref\n0 6\n0000000000 65535 f \n")) return 0;
    for (i = 1; i <= 5; ++i) {
        if (!append(pdf, "%010zu 00000 n \n", offset[i])) return 0;
    }
    return append(pdf, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n"
                       "%zu\n%%%%EOF\n", xref);
}

static int positive_mod(int x, int period) {
    int r = x % period;
    return r < 0 ? r + period : r;
}

enum { WHITE, RED, BLUE };
static const uint8_t colors[][4] = {
    {255, 255, 255, 255}, {255, 0, 0, 255}, {0, 0, 255, 255}
};

static int expected_color(const PatternCase *sample, int x, int row) {
    /* Pixel centres are half-integers and all rectangle edges are integral.
     * Reversing either step sign preserves the same two-sided lattice. */
    int y = HEIGHT - 1 - row;
    int u = positive_mod(x - sample->dx, 8);
    int v = positive_mod(y - sample->dy, 6);
    if (sample->scenario == UNUSED)
        return x >= 12 && x < 17 && y >= 7 && y < 11 ? BLUE : WHITE;
    if (sample->scenario == RESTORE_COLOR &&
        ((x < 2 && y < 2) || (x >= 30 && y >= 22))) return BLUE;
    if (sample->scenario != PAGE_FILL &&
        (x < 3 || x >= 29 || y < 2 || y >= 22)) return WHITE;
    if (sample->scenario == OUTER_CLIP &&
        (x < 7 || x >= 24 || y < 5 || y >= 17)) return WHITE;
    if (sample->scenario == CROP_TILE && (u >= 4 || v >= 3)) return WHITE;
    return u >= 1 && u < 5 && v >= 1 && v < 4 ? RED : WHITE;
}

static int run_case(const PatternCase *sample) {
    Buffer pdf = {{0}, 0};
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image = {0};
    QwPdfRasterOptions options;
    QwStatus status;
    uint8_t stale[4] = {0};
    int x, row, mismatches = 0, red = 0, actual_red = 0;
    int ok = 0;
    int route_ok = 1;
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    QwPdfRasterGraphicsStats stats;
#endif
    if (!build_pdf(sample, &pdf)) {
        fprintf(stderr, "%s: fixture construction failed\n", sample->name);
        return 0;
    }
    status = qw_pdf_view_open_memory(pdf.data, pdf.used, NULL, &doc, NULL);
    if (status != QW_STATUS_OK || !doc) {
        fprintf(stderr, "%s: open failed (%d)\n", sample->name, (int)status);
        return 0;
    }
    if (qw_pdf_raster_options_init(&options) != QW_STATUS_OK) goto done;
    options.scale = 1.0;
    options.background = UINT32_C(0xFFFFFFFF);
    if (sample->scenario == REJECT) {
        image.pixels = stale;
        image.bytes = sizeof(stale);
    }
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    qw_pdf_raster_graphics_reset_stats();
#endif
    status = qw_pdf_raster_page(doc, 0, &options, &image);
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    memset(&stats, 0, sizeof(stats));
    stats.struct_size = sizeof(stats);
    route_ok = qw_pdf_raster_graphics_stats_get(&stats) == QW_STATUS_OK &&
               (sample->scenario == REJECT
                    ? (stats.accepted == 0u && stats.commands == 0u &&
                       (stats.attempts == 0u ||
                        (stats.attempts == 1u && stats.fallbacks == 1u)))
                    : (stats.attempts == 1u && stats.accepted == 1u &&
                       stats.fallbacks == 0u &&
                       stats.commands > 0u));
    if (!route_ok) {
        fprintf(stderr, "%s: unexpected route stats attempts=%llu accepted=%llu "
                "fallbacks=%llu commands=%zu\n", sample->name,
                (unsigned long long)stats.attempts,
                (unsigned long long)stats.accepted,
                (unsigned long long)stats.fallbacks, stats.commands);
    }
#endif
    if (sample->scenario == REJECT) {
        ok = route_ok && status == QW_STATUS_ERR_UNSUPPORTED &&
             image.pixels == NULL && image.bytes == 0;
        printf("%s: status %d, expected %d, pixels %s, %zu bytes\n",
               sample->name, (int)status, (int)QW_STATUS_ERR_UNSUPPORTED,
               image.pixels ? "present" : "null", image.bytes);
        if (image.pixels == stale) image.pixels = NULL;
        goto done;
    }
    if (status != QW_STATUS_OK || !image.pixels || image.truncated ||
        image.width != WIDTH || image.height != HEIGHT ||
        image.bytes != WIDTH * HEIGHT * 4u) {
        fprintf(stderr, "%s: incomplete raster (%d) %dx%d, %zu bytes\n",
                sample->name, (int)status, image.width, image.height, image.bytes);
        goto done;
    }
    for (row = 0; row < HEIGHT; ++row) {
        for (x = 0; x < WIDTH; ++x) {
            int color = expected_color(sample, x, row);
            const uint8_t *want = colors[color];
            const uint8_t *got = image.pixels + 4 * (row * WIDTH + x);
            red += color == RED;
            actual_red += memcmp(got, colors[RED], 4) == 0;
            if (memcmp(got, want, 4) != 0 && ++mismatches == 1) {
                fprintf(stderr, "%s: first mismatch at column %d row %d, "
                        "expected RGBA (%d,%d,%d,%d), got (%d,%d,%d,%d)\n",
                        sample->name, x, row, want[0], want[1], want[2], want[3],
                        got[0], got[1], got[2], got[3]);
            }
        }
    }
    printf("%s: %dx%d, %d pixels, %d mismatches, red %d expected %d\n",
           sample->name, WIDTH, HEIGHT, WIDTH * HEIGHT, mismatches, actual_red, red);
    ok = route_ok && !mismatches &&
         (sample->scenario == UNUSED ? red == 0 : red > 0);
done:
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
    return ok;
}

int main(void) {
    static const PatternCase samples[] = {
        {"identity", 0, 0, 8, 6, BASIC},
        {"phase", 5, -3, 8, 6, BASIC},
        {"outer-clip", 0, 0, 8, 6, OUTER_CLIP},
        {"negative-x", 0, 0, -8, 6, BASIC},
        {"negative-y", 0, 0, 8, -6, BASIC},
        {"restore-color", 0, 0, 8, 6, RESTORE_COLOR},
        {"unused-pattern", 0, 0, 8, 6, UNUSED},
        {"negative-phase", -3, -2, 8, 6, PAGE_FILL},
        {"tile-bbox", 0, 0, 8, 6, CROP_TILE},
        {"overlapping-step", 0, 0, 4, 6, REJECT},
        {"zero-step", 0, 0, 0, 6, REJECT},
        {"recovery", 0, 0, 8, 6, BASIC}
    };
    size_t i;
    int failed = 0;
    for (i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
        failed += !run_case(&samples[i]);
    return failed ? 1 : 0;
}
