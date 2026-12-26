/* Production PDF -> Graphics pattern -> Render -> Raster checks for
 * uncolored fill and colored stroke patterns that the legacy CPU executor
 * rejects. Synthetic PDFs keep the expected pixels independent. */
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "../src/pdf_raster_private.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef QW_PDF_TEST_FONT_PATH
#define QW_PDF_TEST_FONT_PATH "libraries/quirewise-pdf/assets/font.ttf"
#endif

static int checks;
static int failures;

#define CHECK(condition, message)                                             \
    do {                                                                      \
        ++checks;                                                             \
        if (!(condition)) {                                                   \
            ++failures;                                                       \
            fprintf(stderr, "graphics_pattern: %s\n", message);              \
        }                                                                     \
    } while (0)

typedef struct Buffer {
    char data[8192];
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

static int build_pdf(int width, int height, int paint_type,
                     const char *page_stream, const char *tile_stream,
                     Buffer *pdf) {
    size_t offset[6];
    size_t xref;
    int i;
    if (!append(pdf, "%%PDF-1.4\n")) return 0;
    offset[1] = pdf->used;
    if (!append(pdf, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"))
        return 0;
    offset[2] = pdf->used;
    if (!append(pdf, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
                     "endobj\n")) return 0;
    offset[3] = pdf->used;
    if (!append(pdf, "3 0 obj\n<< /Type /Page /Parent 2 0 R"
                     " /MediaBox [0 0 %d %d]"
                     " /Resources << /Pattern << /P1 5 0 R >> >>"
                     " /Contents 4 0 R >>\nendobj\n", width, height)) return 0;
    offset[4] = pdf->used;
    if (!append(pdf, "4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\n"
                     "endobj\n", strlen(page_stream), page_stream)) return 0;
    offset[5] = pdf->used;
    if (!append(pdf, "5 0 obj\n<< /Type /Pattern /PatternType 1"
                     " /PaintType %d /TilingType 1"
                     " /BBox [0 0 8 8] /XStep 8 /YStep 8"
                     " /Matrix [1 0 0 1 0 0] /Resources << >> /Length %zu >>\n"
                     "stream\n%s\nendstream\nendobj\n",
                paint_type, strlen(tile_stream), tile_stream)) return 0;
    xref = pdf->used;
    if (!append(pdf, "xref\n0 6\n0000000000 65535 f \n")) return 0;
    for (i = 1; i <= 5; ++i) {
        if (!append(pdf, "%010zu 00000 n \n", offset[i])) return 0;
    }
    return append(pdf, "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n"
                       "%zu\n%%%%EOF\n", xref);
}

static int open_and_render(const Buffer *pdf, QwPdfViewDoc **out_doc,
                           QwPdfRasterImage *out_image,
                           QwPdfRasterGraphicsStats *out_stats) {
    QwPdfRasterOptions options;
    QwStatus status;
    *out_doc = NULL;
    memset(out_image, 0, sizeof(*out_image));
    status = qw_pdf_view_open_memory(pdf->data, pdf->used, NULL, out_doc, NULL);
    if (status != QW_STATUS_OK || *out_doc == NULL) return 0;
    if (qw_pdf_raster_options_init(&options) != QW_STATUS_OK) return 0;
    options.scale = 1.0;
    options.background = UINT32_C(0xFFFFFFFF);
    qw_pdf_raster_graphics_reset_stats();
    status = qw_pdf_raster_page(*out_doc, 0u, &options, out_image);
    if (out_stats != NULL) {
        memset(out_stats, 0, sizeof(*out_stats));
        out_stats->struct_size = sizeof(*out_stats);
        if (qw_pdf_raster_graphics_stats_get(out_stats) != QW_STATUS_OK)
            return 0;
    }
    if (status != QW_STATUS_OK)
        fprintf(stderr, "graphics_pattern: render status=%d attempts=%llu accepted=%llu fallbacks=%llu commands=%zu\n",
                (int)status,
                out_stats != NULL ? (unsigned long long)out_stats->attempts : 0ull,
                out_stats != NULL ? (unsigned long long)out_stats->accepted : 0ull,
                out_stats != NULL ? (unsigned long long)out_stats->fallbacks : 0ull,
                out_stats != NULL ? out_stats->commands : 0u);
    return status == QW_STATUS_OK && out_image->pixels != NULL &&
           out_image->width > 0 && out_image->height > 0 &&
           out_image->bytes ==
               (size_t)out_image->width * (size_t)out_image->height * 4u;
}

static int pixel_is(const QwPdfRasterImage *image, int x, int y,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const uint8_t *pixel = image->pixels +
                           ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
    return pixel[0] == r && pixel[1] == g && pixel[2] == b && pixel[3] == a;
}

static void run_uncolored_fill(void) {
    Buffer pdf = {{0}, 0};
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    int x, y, ok = 1;
    CHECK(build_pdf(16, 16, 2,
                    "/Pattern cs 0 0 1 /P1 scn 0 0 16 16 re f",
                    "0 0 8 8 re f", &pdf),
          "uncolored fill fixture builds");
    if (!open_and_render(&pdf, &doc, &image, &stats)) {
        CHECK(0, "uncolored pattern page renders through the product route");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
        return;
    }
    CHECK(stats.enabled == 1 && stats.attempts == 1u &&
              stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u,
          "uncolored fill is accepted by the Graphics route");
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            if (!pixel_is(&image, x, y, 0, 0, 255, 255)) ok = 0;
        }
    }
    CHECK(ok, "uncolored fill paints the supplied blue across every pixel");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static void run_colored_stroke(void) {
    Buffer pdf = {{0}, 0};
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    int x, y, row_red = 1, far_white = 1, red_outside = 0;
    CHECK(build_pdf(32, 24, 1,
                    "/Pattern CS /P1 SCN 2 w 4 8 m 28 8 l S",
                    "1 0 0 rg 0 0 8 8 re f", &pdf),
          "colored stroke fixture builds");
    if (!open_and_render(&pdf, &doc, &image, &stats)) {
        CHECK(0, "colored stroke pattern page renders through the product route");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
        return;
    }
    CHECK(stats.enabled == 1 && stats.attempts == 1u &&
              stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u,
          "colored stroke pattern is accepted by the Graphics route");
    for (x = 8; x < 24; ++x) {
        if (!pixel_is(&image, x, 15, 255, 0, 0, 255) ||
            !pixel_is(&image, x, 16, 255, 0, 0, 255))
            row_red = 0;
    }
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            int red = pixel_is(&image, x, y, 255, 0, 0, 255);
            if ((y <= 12 || y >= 19) && !red) {
                /* white or near-white is expected far from the stroke */
            } else if (y <= 12 || y >= 19) {
                red_outside = 1;
            }
            if ((y <= 12 || y >= 19) &&
                !pixel_is(&image, x, y, 255, 255, 255, 255))
                far_white = 0;
        }
    }
    CHECK(row_red, "stroke pattern paints both central rows red");
    CHECK(far_white && !red_outside,
          "stroke pattern stays inside the stroked band");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static int build_text_pattern_pdf(Buffer *pdf) {
    static const char page_stream[] =
        "/Pattern cs /P1 scn 0 0 20 20 re f";
    static const char tile_stream[] =
        "0 0 1 rg BT /F3 8 Tf 1 1 Td (A) Tj ET";
    static const char char_proc[] = "0 0 1 1 re f";
    size_t offset[8];
    size_t xref;
    int i;
    if (!append(pdf, "%%PDF-1.4\n")) return 0;
    offset[1] = pdf->used;
    if (!append(pdf, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"))
        return 0;
    offset[2] = pdf->used;
    if (!append(pdf, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
                     "endobj\n")) return 0;
    offset[3] = pdf->used;
    if (!append(pdf, "3 0 obj\n<< /Type /Page /Parent 2 0 R"
                     " /MediaBox [0 0 20 20]"
                     " /Resources << /Pattern << /P1 5 0 R >> >>"
                     " /Contents 4 0 R >>\nendobj\n")) return 0;
    offset[4] = pdf->used;
    if (!append(pdf, "4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\n"
                     "endobj\n", strlen(page_stream), page_stream)) return 0;
    offset[5] = pdf->used;
    if (!append(pdf, "5 0 obj\n<< /Type /Pattern /PatternType 1"
                     " /PaintType 1 /TilingType 1"
                     " /BBox [0 0 10 10] /XStep 10 /YStep 10"
                     " /Matrix [1 0 0 1 0 0]"
                     " /Resources << /Font << /F3 6 0 R >> >>"
                     " /Length %zu >>\nstream\n%s\nendstream\nendobj\n",
                strlen(tile_stream), tile_stream)) return 0;
    offset[6] = pdf->used;
    if (!append(pdf, "6 0 obj\n<< /Type /Font /Subtype /Type3"
                     " /FontBBox [0 0 1 1] /FontMatrix [1 0 0 1 0 0]"
                     " /CharProcs << /A 7 0 R >>"
                     " /Encoding << /Type /Encoding"
                     " /Differences [65 /A] >>"
                     " /FirstChar 65 /LastChar 65 /Widths [500]"
                     " /Resources << >> >>\nendobj\n")) return 0;
    offset[7] = pdf->used;
    if (!append(pdf, "7 0 obj\n<< /Length %zu >>\nstream\n%s\n"
                     "endstream\nendobj\n",
                strlen(char_proc), char_proc)) return 0;
    xref = pdf->used;
    if (!append(pdf, "xref\n0 8\n0000000000 65535 f \n")) return 0;
    for (i = 1; i <= 7; ++i) {
        if (!append(pdf, "%010zu 00000 n \n", offset[i])) return 0;
    }
    return append(pdf, "trailer\n<< /Size 8 /Root 1 0 R >>\nstartxref\n"
                       "%zu\n%%%%EOF\n", xref);
}

static void run_text_inside_pattern(void) {
    Buffer pdf = {{0}, 0};
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    int x, y, ok = 1;
    CHECK(build_text_pattern_pdf(&pdf), "Type3 text pattern fixture builds");
    if (!open_and_render(&pdf, &doc, &image, &stats)) {
        CHECK(0, "Type3 text inside a pattern renders through the product route");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
        return;
    }
    CHECK(stats.enabled == 1 && stats.attempts == 1u &&
              stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u,
          "pattern-contained text is accepted by the Graphics route");
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            int local_x = x % 10, local_y = (image.height - 1 - y) % 10;
            int blue = local_x >= 1 && local_x < 9 &&
                       local_y >= 1 && local_y < 9;
            if (blue && !pixel_is(&image, x, y, 0, 0, 255, 255)) ok = 0;
            if (!blue && !pixel_is(&image, x, y, 255, 255, 255, 255)) ok = 0;
        }
    }
    CHECK(ok, "Type3 text is rasterized inside each tiled cell");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

static int write_widths(FILE *out) {
    int i;
    if (fputs("/Widths [", out) == EOF) return 0;
    for (i = 0; i < 95; ++i) {
        if (fputs("500 ", out) == EOF) return 0;
    }
    return fputs("]", out) != EOF;
}

static int build_ttf_pdf(const char *path, int patterned) {
    static const char page_text[] =
        "0 0 1 rg BT /F1 8 Tf 1 1 Td (A) Tj ET";
    static const char page_pattern[] =
        "/Pattern cs /P1 scn 0 0 20 20 re f";
    static const char tile_text[] = "0 0 1 rg BT /F1 8 Tf 1 1 Td (A) Tj ET";
    long offset[9], xref, font_size;
    FILE *out = NULL, *font = NULL;
    int ok = 0, i;
    out = fopen(path, "wb");
    font = fopen(QW_PDF_TEST_FONT_PATH, "rb");
    if (out == NULL || font == NULL) goto cleanup;
    if (fseek(font, 0, SEEK_END) != 0) goto cleanup;
    font_size = ftell(font);
    if (font_size <= 0 || fseek(font, 0, SEEK_SET) != 0) goto cleanup;
    if (fputs("%PDF-1.4\n", out) == EOF) goto cleanup;
    offset[1] = ftell(out);
    if (fputs("1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n",
              out) == EOF) goto cleanup;
    offset[2] = ftell(out);
    if (fputs("2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
              "endobj\n", out) == EOF) goto cleanup;
    offset[3] = ftell(out);
    if (patterned) {
        if (fputs("3 0 obj\n<< /Type /Page /Parent 2 0 R"
                  " /MediaBox [0 0 20 20]"
                  " /Resources << /Pattern << /P1 5 0 R >> >>"
                  " /Contents 4 0 R >>\nendobj\n", out) == EOF)
            goto cleanup;
    } else {
        if (fputs("3 0 obj\n<< /Type /Page /Parent 2 0 R"
                  " /MediaBox [0 0 10 10]"
                  " /Resources << /Font << /F1 6 0 R >> >>"
                  " /Contents 4 0 R >>\nendobj\n", out) == EOF)
            goto cleanup;
    }
    offset[4] = ftell(out);
    {
        const char *content = patterned ? page_pattern : page_text;
        if (fprintf(out, "4 0 obj\n<< /Length %zu >>\nstream\n%s\n"
                         "endstream\nendobj\n", strlen(content), content) < 0)
            goto cleanup;
    }
    offset[5] = ftell(out);
    if (fprintf(out, "5 0 obj\n<< /Type /Pattern /PatternType 1"
                     " /PaintType 1 /TilingType 1"
                     " /BBox [0 0 10 10] /XStep 10 /YStep 10"
                     " /Matrix [1 0 0 1 0 0]"
                     " /Resources << /Font << /F1 6 0 R >> >>"
                     " /Length %zu >>\nstream\n%s\nendstream\nendobj\n",
                strlen(tile_text), tile_text) < 0) goto cleanup;
    offset[6] = ftell(out);
    if (fprintf(out, "6 0 obj\n<< /Type /Font /Subtype /TrueType"
                     " /BaseFont /QwTest /FirstChar 32 /LastChar 126 ") < 0 ||
        !write_widths(out) ||
        fputs(" /Encoding /WinAnsiEncoding /FontDescriptor 7 0 R >>\n"
              "endobj\n", out) == EOF) goto cleanup;
    offset[7] = ftell(out);
    if (fputs("7 0 obj\n<< /Type /FontDescriptor /FontName /QwTest"
              " /Flags 32 /FontBBox [-200 -300 1200 900] /ItalicAngle 0"
              " /Ascent 800 /Descent -200 /CapHeight 700 /StemV 80"
              " /FontFile2 8 0 R >>\nendobj\n", out) == EOF) goto cleanup;
    offset[8] = ftell(out);
    if (fprintf(out, "8 0 obj\n<< /Length %ld /Length1 %ld >>\nstream\n",
                font_size, font_size) < 0) goto cleanup;
    {
        unsigned char chunk[65536];
        size_t got;
        while ((got = fread(chunk, 1u, sizeof(chunk), font)) > 0u) {
            if (fwrite(chunk, 1u, got, out) != got) goto cleanup;
        }
        if (ferror(font)) goto cleanup;
    }
    if (fputs("\nendstream\nendobj\n", out) == EOF) goto cleanup;
    xref = ftell(out);
    if (fprintf(out, "xref\n0 9\n0000000000 65535 f \n") < 0) goto cleanup;
    for (i = 1; i <= 8; ++i) {
        if (fprintf(out, "%010ld 00000 n \n", offset[i]) < 0) goto cleanup;
    }
    if (fprintf(out, "trailer\n<< /Size 9 /Root 1 0 R >>\nstartxref\n"
                     "%ld\n%%%%EOF\n", xref) < 0) goto cleanup;
    ok = 1;
cleanup:
    if (font != NULL) fclose(font);
    if (out != NULL && fclose(out) != 0) ok = 0;
    if (!ok) remove(path);
    return ok;
}

static int render_pdf_file(const char *path, QwPdfRasterImage *out_image,
                           QwPdfRasterGraphicsStats *out_stats) {
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwStatus status;
    memset(out_image, 0, sizeof(*out_image));
    if (qw_pdf_raster_options_init(&options) != QW_STATUS_OK) return 0;
    options.scale = 1.0;
    options.background = UINT32_C(0xFFFFFFFF);
    status = qw_pdf_view_open_file(path, NULL, &doc, NULL);
    if (status != QW_STATUS_OK || doc == NULL) return 0;
    qw_pdf_raster_graphics_reset_stats();
    status = qw_pdf_raster_page(doc, 0u, &options, out_image);
    memset(out_stats, 0, sizeof(*out_stats));
    out_stats->struct_size = sizeof(*out_stats);
    (void)qw_pdf_raster_graphics_stats_get(out_stats);
    qw_pdf_view_close(doc);
    if (status != QW_STATUS_OK)
        fprintf(stderr, "graphics_pattern: file render status=%d\n",
                (int)status);
    return status == QW_STATUS_OK && out_image->pixels != NULL;
}

static void run_ttf_text_inside_pattern(void) {
    static const char pattern_path[] = "graphics_pattern_ttf.pdf";
    static const char reference_path[] = "graphics_pattern_ttf_ref.pdf";
    QwPdfRasterImage image, reference;
    QwPdfRasterGraphicsStats stats, ref_stats;
    int built_pattern, built_reference, rendered_pattern, rendered_reference;
    int mismatch = 0, tiles = 0, empty_tiles = 0;
    qw_raster_graphics_set_text_enabled(1);
    built_pattern = build_ttf_pdf(pattern_path, 1);
    built_reference = build_ttf_pdf(reference_path, 0);
    CHECK(built_pattern && built_reference,
          "TrueType pattern and reference PDFs build");
    if (!built_pattern || !built_reference) {
        remove(pattern_path);
        remove(reference_path);
        qw_raster_graphics_set_text_enabled(0);
        return;
    }
    qw_raster_graphics_set_enabled(0);
    rendered_reference =
        render_pdf_file(reference_path, &reference, &ref_stats);
    qw_raster_graphics_set_enabled(1);
    rendered_pattern = render_pdf_file(pattern_path, &image, &stats);
    CHECK(rendered_reference && reference.width == 10 &&
              reference.height == 10,
          "legacy CPU renders the 10x10 embedded TrueType reference");
    CHECK(rendered_pattern && image.width == 20 && image.height == 20,
          "Graphics route renders the 20x20 embedded TrueType pattern page");
    if (rendered_pattern) {
        CHECK(stats.enabled == 1 && stats.attempts == 1u &&
                  stats.accepted == 1u && stats.fallbacks == 0u &&
                  stats.commands > 0u,
              "embedded TrueType text inside a pattern is accepted by Graphics");
    }
    if (rendered_reference && rendered_pattern) {
        int ty, tx, ry, rx;
        for (ty = 0; ty < 20; ty += 10) {
            for (tx = 0; tx < 20; tx += 10) {
                int blue = 0;
                ++tiles;
                for (ry = 0; ry < 10; ++ry) {
                    for (rx = 0; rx < 10; ++rx) {
                        const uint8_t *a = image.pixels +
                            ((size_t)(ty + ry) * 20u + (size_t)(tx + rx)) * 4u;
                        const uint8_t *b = reference.pixels +
                            ((size_t)ry * 10u + (size_t)rx) * 4u;
                        if (memcmp(a, b, 4u) != 0) ++mismatch;
                        if (b[0] == 255u) ++blue;
                    }
                }
                if (blue == 0) ++empty_tiles;
            }
        }
        CHECK(mismatch == 0,
              "every tiled cell matches the legacy CPU reference glyph pixels");
        CHECK(empty_tiles == 0,
              "every tiled cell contains embedded TrueType glyph ink");
    }
    qw_pdf_raster_image_free(&reference);
    qw_pdf_raster_image_free(&image);
    remove(pattern_path);
    remove(reference_path);
    qw_raster_graphics_set_text_enabled(0);
}

static int build_nested_pattern_pdf(Buffer *pdf) {
    static const char page_stream[] =
        "/Pattern cs /P1 scn 0 0 20 20 re f";
    static const char outer_stream[] =
        "0 0 0 rg /Pattern cs /P2 scn 0 0 10 10 re f";
    static const char inner_stream[] = "1 0 0 rg 0 0 2 2 re f";
    size_t offset[7];
    size_t xref;
    int i;
    if (!append(pdf, "%%PDF-1.4\n")) return 0;
    offset[1] = pdf->used;
    if (!append(pdf, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n"))
        return 0;
    offset[2] = pdf->used;
    if (!append(pdf, "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
                     "endobj\n")) return 0;
    offset[3] = pdf->used;
    if (!append(pdf, "3 0 obj\n<< /Type /Page /Parent 2 0 R"
                     " /MediaBox [0 0 20 20]"
                     " /Resources << /Pattern << /P1 5 0 R >> >>"
                     " /Contents 4 0 R >>\nendobj\n")) return 0;
    offset[4] = pdf->used;
    if (!append(pdf, "4 0 obj\n<< /Length %zu >>\nstream\n%s\nendstream\n"
                     "endobj\n", strlen(page_stream), page_stream)) return 0;
    offset[5] = pdf->used;
    if (!append(pdf, "5 0 obj\n<< /Type /Pattern /PatternType 1"
                     " /PaintType 1 /TilingType 1"
                     " /BBox [0 0 10 10] /XStep 10 /YStep 10"
                     " /Matrix [1 0 0 1 0 0]"
                     " /Resources << /Pattern << /P2 6 0 R >> >>"
                     " /Length %zu >>\nstream\n%s\nendstream\nendobj\n",
                strlen(outer_stream), outer_stream)) return 0;
    offset[6] = pdf->used;
    if (!append(pdf, "6 0 obj\n<< /Type /Pattern /PatternType 1"
                     " /PaintType 1 /TilingType 1"
                     " /BBox [0 0 5 5] /XStep 5 /YStep 5"
                     " /Matrix [1 0 0 1 0 0] /Resources << >>"
                     " /Length %zu >>\nstream\n%s\nendstream\nendobj\n",
                strlen(inner_stream), inner_stream)) return 0;
    xref = pdf->used;
    if (!append(pdf, "xref\n0 7\n0000000000 65535 f \n")) return 0;
    for (i = 1; i <= 6; ++i) {
        if (!append(pdf, "%010zu 00000 n \n", offset[i])) return 0;
    }
    return append(pdf, "trailer\n<< /Size 7 /Root 1 0 R >>\nstartxref\n"
                       "%zu\n%%%%EOF\n", xref);
}

static void run_nested_pattern(void) {
    Buffer pdf = {{0}, 0};
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image;
    QwPdfRasterGraphicsStats stats;
    int x, y, ok = 1;
    CHECK(build_nested_pattern_pdf(&pdf), "nested pattern fixture builds");
    if (!open_and_render(&pdf, &doc, &image, &stats)) {
        CHECK(0, "nested pattern renders through the product route");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
        return;
    }
    CHECK(stats.enabled == 1 && stats.attempts == 1u &&
              stats.accepted == 1u && stats.fallbacks == 0u &&
              stats.commands > 0u,
          "nested pattern is accepted by the Graphics route");
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            int local_x = x % 5, local_y = (image.height - 1 - y) % 5;
            int red = local_x < 2 && local_y < 2;
            if (red && !pixel_is(&image, x, y, 255, 0, 0, 255)) ok = 0;
            if (!red && !pixel_is(&image, x, y, 255, 255, 255, 255)) ok = 0;
        }
    }
    CHECK(ok, "nested pattern paints expected red squares at the inner step");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
}

int main(void) {
    run_uncolored_fill();
    run_colored_stroke();
    run_text_inside_pattern();
    run_ttf_text_inside_pattern();
    run_nested_pattern();
    printf("pdf_raster_graphics_pattern_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
