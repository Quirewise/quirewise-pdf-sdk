/*
 * Non-embedded fonts and rotated watermarks across the view, render and
 * raster layers.
 *
 * The deterministic fixtures live under tests/data/pdf/font/ and are generated
 * by the embedded sample generator:
 *
 *   watermark-nonembedded.pdf         Helvetica (no /Widths, no descriptor),
 *                                     rotated 90 degrees in the left margin,
 *                                     clipped to x 0..40 / y 60..240, with a
 *                                     later white rectangle over y 150..170.
 *   watermark-nonembedded-widths.pdf  same, with a descriptor (no FontFile)
 *                                     and /Widths.
 *   watermark-embedded.pdf            embedded CFF "AB" with the same rotated
 *                                     geometry, clip and later white rect.
 *   body-nonembedded.pdf              horizontal Helvetica text beside a grey
 *                                     vector block.
 *   mixed-nonembedded.pdf             black image + horizontal Helvetica text.
 *   blank.pdf                         an empty content stream.
 *
 * non-embedded standard-14 text now resolves through the unified
 * unified layout and the 内置 deterministic Noto replacement. The TEXT op carries
 * QW_PDF_RENDER_TEXT_FLAG_LAYOUT and its glyphs live in the display list's
 * layout_glyphs table; the legacy font/glyph tables stay empty. The raster
 * draws the fallback glyphs (substituted, not missing) and reports the
 * counts through QwPdfRasterDiagnostics; ops_skipped stays zero. The
 * embedded CFF fixture is the transform control: its ink must appear as a
 * tall, narrow band inside the left-margin clip, must stay out of the later
 * white rectangle and outside the clip, and must leave the vector body
 * untouched. Embedded text from text-truetype.pdf and the truly blank page
 * are checked as controls as well.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf/pdf_layout.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view_layout.h"
#include "quirewise/pdf_view/pdf_view.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_font_test: %s\n", label);             \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static char *fixture_path(const char *name) {
    static char buffer[1024];
    snprintf(buffer, sizeof(buffer), "%s/%s", data_dir(), name);
    return buffer;
}

static QwPdfViewDoc *open_fixture(const char *name) {
    QwPdfViewDoc *doc = NULL;
    if (qw_pdf_view_open_file(fixture_path(name), NULL, &doc, NULL) !=
        QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
}

static int is_white(const uint8_t *p) {
    return p[0] >= 250u && p[1] >= 250u && p[2] >= 250u;
}

/* The fixtures are unrotated 200x300 pages, so image row = height - PDF y.
 * Rectangles below use PDF user-space coordinates: [x0,x1) x [y0,y1). */
static int count_nonwhite_pdf(const QwPdfRasterImage *image, int x0, int y0,
                              int x1, int y1) {
    int x, y;
    int count = 0;
    for (y = image->height - y1; y < image->height - y0; ++y) {
        for (x = x0; x < x1; ++x) {
            if (!is_white(pixel_at(image, x, y))) {
                ++count;
            }
        }
    }
    return count;
}

static int count_dark_pdf(const QwPdfRasterImage *image, int x0, int y0,
                          int x1, int y1) {
    int x, y;
    int count = 0;
    for (y = image->height - y1; y < image->height - y0; ++y) {
        for (x = x0; x < x1; ++x) {
            const uint8_t *p = pixel_at(image, x, y);
            if (p[0] < 128u && p[1] < 128u && p[2] < 128u) {
                ++count;
            }
        }
    }
    return count;
}

/* Ink bounding box of a PDF-space rectangle, reported in PDF space. */
static int ink_bbox_pdf(const QwPdfRasterImage *image, int x0, int y0, int x1,
                        int y1, int *out_x0, int *out_y0, int *out_x1,
                        int *out_y1) {
    int x, y;
    int min_x = 1000000, min_y = 1000000, max_x = -1, max_y = -1;
    for (y = image->height - y1; y < image->height - y0; ++y) {
        for (x = x0; x < x1; ++x) {
            if (!is_white(pixel_at(image, x, y))) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    if (max_x < 0) {
        return 0;
    }
    *out_x0 = min_x;
    *out_x1 = max_x + 1;
    *out_y1 = image->height - min_y;
    *out_y0 = image->height - (max_y + 1);
    return 1;
}

static int rasterize_fixture(const char *name, QwPdfRasterImage *image) {
    QwPdfViewDoc *doc = open_fixture(name);
    QwPdfRasterOptions options;
    int ok;
    if (doc == NULL) {
        return 0;
    }
    qw_pdf_raster_options_init(&options);
    memset(image, 0, sizeof(*image));
    ok = qw_pdf_raster_page(doc, 0u, &options, image) == QW_STATUS_OK;
    qw_pdf_view_close(doc);
    return ok;
}

static void check_watermark_regions(const QwPdfRasterImage *image,
                                    int expect_ink) {
    if (expect_ink) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        int band = count_nonwhite_pdf(image, 0, 110, 40, 130);
        int low = count_nonwhite_pdf(image, 0, 90, 40, 99);
        CHECK(band >= 300 && band <= 450,
              "embedded watermark paints its rotated band");
        CHECK(count_dark_pdf(image, 0, 110, 40, 130) >= 250,
              "embedded watermark band has dark glyph ink");
        CHECK(low >= 120, "embedded watermark reaches the clip start");
        CHECK(ink_bbox_pdf(image, 0, 60, 40, 240, &x0, &y0, &x1, &y1),
              "embedded watermark ink exists in the left margin");
        CHECK(x0 >= 0 && x0 <= 4 && x1 >= 28 && x1 <= 40,
              "embedded watermark stays in the left margin");
        CHECK(y0 >= 90 && y0 <= 92 && y1 >= 126 && y1 <= 131,
              "embedded watermark spans the expected vertical range");
        CHECK((y1 - y0) > (x1 - x0),
              "rotated watermark is taller than wide (text runs upward)");
    } else {
        CHECK(count_nonwhite_pdf(image, 0, 75, 40, 145) == 0,
              "non-embedded watermark leaves the visible band white");
        CHECK(count_nonwhite_pdf(image, 0, 60, 40, 240) == 0,
              "non-embedded watermark paints nothing in the margin");
    }
    CHECK(count_nonwhite_pdf(image, 0, 151, 40, 169) == 0,
          "later white rectangle covers the watermark band (draw order)");
    CHECK(count_nonwhite_pdf(image, 0, 70, 40, 88) == 0,
          "watermark is clipped below the clip start");
    CHECK(count_nonwhite_pdf(image, 0, 140, 40, 230) == 0,
          "watermark does not paint above its text extent");
    CHECK(count_nonwhite_pdf(image, 130, 80, 170, 220) == 5600,
          "grey vector body is unaffected");
    CHECK(count_nonwhite_pdf(image, 130, 265, 170, 278) == 520,
          "blue vector body is unaffected");
}

static void test_nonembedded_watermark(const char *fixture, int with_widths) {
    QwPdfViewDoc *doc = open_fixture(fixture);
    QwPdfViewPageInfo info;
    QwPdfViewPageFonts fonts;
    QwPdfViewPageText text;
    QwPdfViewScope *scope = NULL;
    QwPdfViewFontProgram program;
    QwPdfViewGlyph *glyphs = NULL;
    size_t glyph_count = 0u;
    QwPdfDisplayList list;
    QwPdfRasterImage image;
    size_t i;
    int seen_text = 0;
    int seen_op = 0;
    QwStatus status;

    CHECK(doc != NULL, "non-embedded watermark fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "non-embedded watermark page info");
    CHECK(info.rotation == 0 && info.width == 200.0 && info.height == 300.0,
          "non-embedded watermark page geometry");

    memset(&fonts, 0, sizeof(fonts));
    CHECK(qw_pdf_view_page_fonts(doc, 0u, &fonts) == QW_STATUS_OK,
          "non-embedded page fonts snapshot");
    CHECK(fonts.count == 1u, "non-embedded page has one font resource");
    if (fonts.count == 1u) {
        CHECK(fonts.items[0].embedded == 0, "Helvetica is reported non-embedded");
        CHECK(fonts.items[0].subtype != NULL &&
                  strcmp(fonts.items[0].subtype, "Type1") == 0,
              "watermark font subtype is Type1");
        CHECK(strcmp(fonts.items[0].name != NULL ? fonts.items[0].name : "",
                     "Helvetica") == 0,
              "watermark font resource name");
        if (with_widths) {
            CHECK(fonts.items[0].glyph_count == 95,
                  "descriptor/widths variant reports /Widths range");
            CHECK(fabs(fonts.items[0].ascent - 0.718) < 0.001,
                  "descriptor ascent is read");
        }
    }

    memset(&text, 0, sizeof(text));
    CHECK(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "non-embedded page text snapshot");
    for (i = 0u; i < text.run_count; ++i) {
        const QwPdfViewRun *run = &text.runs[i];
        if (run->text != NULL && !run->is_image &&
            strstr(run->text, "WATERMARK") != NULL) {
            seen_text = 1;
            CHECK(run->font_name != NULL &&
                      strcmp(run->font_name, "Helvetica") == 0,
                  "text layer keeps the non-embedded font name");
            CHECK(fabs(run->font_size - 18.0) < 0.01,
                  "text layer keeps the watermark font size");
            CHECK(fabs(run->origin_x - 30.0) < 0.01 &&
                      fabs(run->origin_y - 70.0) < 0.01,
                  "text layer keeps the rotated baseline origin");
            CHECK(fabs(run->tm_a) < 0.001 && fabs(run->tm_b - 1.0) < 0.001 &&
                      fabs(run->tm_c + 1.0) < 0.001 && fabs(run->tm_d) < 0.001,
                  "text layer keeps the 90 degree text matrix");
        }
    }
    CHECK(seen_text, "PDF/view text layer still extracts the watermark string");
    qw_pdf_view_page_text_free(&text);

    CHECK(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK &&
              scope != NULL,
          "non-embedded page scope opens");
    if (scope != NULL) {
        memset(&program, 0, sizeof(program));
        CHECK(qw_pdf_view_font_program_in_scope(doc, scope, "F1", &program) ==
                  QW_STATUS_ERR_UNSUPPORTED,
              "view cannot supply a program for a non-embedded font");
        memset(&program, 0, sizeof(program));
        status = qw_pdf_view_text_run_in_scope(
            doc, scope, "F1", (const uint8_t *)"WATERMARK", 9u, &program,
            &glyphs, &glyph_count);
        CHECK(status == QW_STATUS_ERR_UNSUPPORTED && glyph_count == 0u,
              "view text run reports unsupported for a non-embedded font");
        free(glyphs);
        qw_pdf_view_scope_free(scope);
    }

    memset(&list, 0, sizeof(list));
    CHECK(qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK,
          "non-embedded watermark renders a display list");
    CHECK(list.text_count == 1u, "one TEXT entry is still emitted");
    CHECK(list.font_count == 0u, "layout text does not fill the legacy font table");
    CHECK(list.glyph_count == 0u, "layout text does not fill the legacy glyph table");
    CHECK(list.layout != NULL && list.layout_glyph_count == 19u,
          "unified layout resolves the 19 non-space watermark glyphs");
    for (i = 0u; i < list.op_count; ++i) {
        const QwPdfRenderOp *op = &list.ops[i];
        if (op->kind != QW_PDF_RENDER_OP_TEXT) continue;
        seen_op = 1;
        CHECK(fabs(op->data.text.matrix.a) < 0.001 &&
                  fabs(op->data.text.matrix.b - 1.0) < 0.001 &&
                  fabs(op->data.text.matrix.c + 1.0) < 0.001 &&
                  fabs(op->data.text.matrix.d) < 0.001 &&
                  fabs(op->data.text.matrix.e - 30.0) < 0.001 &&
                  fabs(op->data.text.matrix.f - 70.0) < 0.001,
              "TEXT op keeps the rotated placement matrix");
        if (op->data.text.text_index < list.text_count) {
            const QwPdfRenderTextEntry *entry =
                &list.texts[op->data.text.text_index];
            CHECK(entry->font_index == UINT32_MAX,
                  "TEXT entry has no font index");
            CHECK((entry->flags & QW_PDF_RENDER_TEXT_FLAG_LAYOUT) != 0u &&
                      entry->layout_glyph_count == 19u,
                  "TEXT entry carries the unified layout glyph slice");
        }
    }
    CHECK(seen_op, "watermark TEXT op is present in the display list");
    qw_pdf_display_list_free(&list);

    memset(&image, 0, sizeof(image));
    {
        QwPdfRasterDiagnostics diagnostics;
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_raster_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_VIEW, NULL, &image,
                  &diagnostics) == QW_STATUS_OK,
              "non-embedded watermark rasterizes");
        CHECK((diagnostics.flags & QW_PDF_RASTER_DIAG_FLAG_TEXT_LAYOUT) != 0u,
              "watermark raster reports the unified text layout");
        CHECK(diagnostics.text_glyphs_total == 19u &&
                  diagnostics.text_glyphs_drawn == 19u,
              "fallback watermark draws all 19 non-space glyphs");
        CHECK(diagnostics.text_glyphs_substituted == 19u,
              "standard-14 glyphs are reported as substituted");
        CHECK(diagnostics.text_glyphs_missing == 0u &&
                  diagnostics.text_missing_unmapped == 0u &&
                  diagnostics.text_missing_no_glyph == 0u,
              "fallback text is a substitution, not a missing glyph");
        CHECK(diagnostics.text_clusters_blank == 1u,
              "the space is a real blank, not a missing glyph");
        CHECK(diagnostics.text_ops_with_missing == 0u,
              "the watermark op has no missing glyph");
    }
    if (image.pixels != NULL) {
        CHECK(image.width == 200 && image.height == 300,
              "non-embedded watermark raster extent");
        CHECK(image.ops_skipped == 0u,
              "fallback text is not counted as a skipped operation");
        CHECK(image.truncated == 0, "non-embedded watermark is not truncated");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 200, 300) > 12000,
              "fallback watermark adds ink beside the vector body");
        CHECK(count_nonwhite_pdf(&image, 0, 60, 40, 240) >= 500,
              "fallback watermark paints inside the left-margin clip");
        CHECK(count_nonwhite_pdf(&image, 0, 151, 40, 169) == 0,
              "later white rectangle covers the fallback watermark");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 40, 60) == 0,
              "fallback watermark is clipped at the lower clip bound");
        CHECK(count_nonwhite_pdf(&image, 40, 60, 120, 240) == 0,
              "fallback watermark stays inside the left-margin clip");
        CHECK(count_nonwhite_pdf(&image, 130, 80, 170, 220) == 5600,
              "grey vector body is unaffected by fallback text");
        CHECK(count_nonwhite_pdf(&image, 130, 265, 170, 278) == 520,
              "blue vector body is unaffected by fallback text");
        {
            const uint8_t *blue = pixel_at(&image, 150, image.height - 270);
            CHECK(blue[0] == 51u && blue[1] == 102u && blue[2] == 204u,
                  "vector body colour is unchanged");
        }
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_page_fonts_free(&fonts);
    qw_pdf_view_close(doc);
}

static void test_embedded_watermark(void) {
    QwPdfViewDoc *doc = open_fixture("font/watermark-embedded.pdf");
    QwPdfViewPageInfo info;
    QwPdfViewPageFonts fonts;
    QwPdfViewScope *scope = NULL;
    QwPdfViewFontProgram program;
    QwPdfViewGlyph *glyphs = NULL;
    size_t glyph_count = 0u;
    QwPdfDisplayList list;
    QwPdfRasterImage image;
    size_t i;
    int seen_op = 0;

    CHECK(doc != NULL, "embedded watermark fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "embedded watermark page info");
    CHECK(info.rotation == 0 && info.width == 200.0 && info.height == 300.0,
          "embedded watermark page geometry");

    memset(&fonts, 0, sizeof(fonts));
    CHECK(qw_pdf_view_page_fonts(doc, 0u, &fonts) == QW_STATUS_OK,
          "embedded page fonts snapshot");
    CHECK(fonts.count == 1u, "embedded page has one font resource");
    if (fonts.count == 1u) {
        CHECK(fonts.items[0].embedded == 1, "CFF control font is embedded");
        CHECK(strcmp(fonts.items[0].subtype != NULL ? fonts.items[0].subtype
                                                    : "",
                     "Type1") == 0,
              "embedded control font subtype is Type1");
    }

    CHECK(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK &&
              scope != NULL,
          "embedded page scope opens");
    if (scope != NULL) {
        memset(&program, 0, sizeof(program));
        CHECK(qw_pdf_view_font_program_in_scope(doc, scope, "F1", &program) ==
                  QW_STATUS_OK,
              "view supplies the embedded font program");
        CHECK(program.size == 4639u && program.is_cff == 1,
              "embedded CFF program bytes are exposed");
        memset(&program, 0, sizeof(program));
        CHECK(qw_pdf_view_text_run_in_scope(
                  doc, scope, "F1", (const uint8_t *)"AB", 2u, &program,
                  &glyphs, &glyph_count) == QW_STATUS_OK,
              "embedded text run maps glyphs");
        CHECK(glyph_count == 2u && glyphs != NULL,
              "embedded run has two glyphs");
        if (glyph_count == 2u && glyphs != NULL) {
            CHECK(glyphs[0].gid == 1u && glyphs[1].gid == 2u,
                  "embedded CFF maps A/B to gid 1/2");
            CHECK(glyphs[0].advance == 874u && glyphs[1].advance == 847u,
                  "embedded run keeps the PDF /Widths advances");
        }
        free(glyphs);
        qw_pdf_view_scope_free(scope);
    }

    memset(&list, 0, sizeof(list));
    CHECK(qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK,
          "embedded watermark renders a display list");
    CHECK(list.text_count == 1u, "embedded text emits one TEXT entry");
    CHECK(list.font_count == 0u, "layout text does not fill the legacy font table");
    CHECK(list.glyph_count == 0u, "layout text does not fill the legacy glyph table");
    CHECK(list.layout != NULL && list.layout_glyph_count == 2u,
          "embedded text resolves two layout glyphs");
    if (list.layout != NULL && list.layout_glyphs != NULL &&
        list.layout_glyph_count == 2u) {
        const QwPdfLayoutSnapshot *snap =
            qw_pdf_view_layout_snapshot(list.layout);
        const QwPdfLayoutGlyph *g0 =
            snap != NULL ? qw_pdf_layout_glyph(
                               snap, list.layout_glyphs[0].glyph_id)
                         : NULL;
        const QwPdfLayoutGlyph *g1 =
            snap != NULL ? qw_pdf_layout_glyph(
                               snap, list.layout_glyphs[1].glyph_id)
                         : NULL;
        CHECK(g0 != NULL && g1 != NULL && g0->gid == 1u && g1->gid == 2u,
              "layout glyph ids match the embedded CFF mapping");
    }
    for (i = 0u; i < list.op_count; ++i) {
        const QwPdfRenderOp *op = &list.ops[i];
        if (op->kind != QW_PDF_RENDER_OP_TEXT) continue;
        seen_op = 1;
        CHECK(fabs(op->data.text.matrix.a) < 0.001 &&
                  fabs(op->data.text.matrix.b - 1.0) < 0.001 &&
                  fabs(op->data.text.matrix.c + 1.0) < 0.001 &&
                  fabs(op->data.text.matrix.d) < 0.001 &&
                  fabs(op->data.text.matrix.e - 30.0) < 0.001 &&
                  fabs(op->data.text.matrix.f - 60.0) < 0.001,
              "embedded TEXT op keeps the rotated placement matrix");
        if (op->data.text.text_index < list.text_count) {
            const QwPdfRenderTextEntry *entry =
                &list.texts[op->data.text.text_index];
            CHECK((entry->flags & QW_PDF_RENDER_TEXT_FLAG_LAYOUT) != 0u &&
                      entry->layout_glyph_count == 2u,
                  "embedded TEXT entry carries its layout glyph slice");
        }
    }
    CHECK(seen_op, "embedded watermark TEXT op is present");
    qw_pdf_display_list_free(&list);

    memset(&image, 0, sizeof(image));
    CHECK(qw_pdf_raster_page(doc, 0u, NULL, &image) == QW_STATUS_OK,
          "embedded watermark rasterizes");
    if (image.pixels != NULL) {
        CHECK(image.width == 200 && image.height == 300,
              "embedded watermark raster extent");
        CHECK(image.ops_skipped == 0u,
              "embedded watermark has no skipped text op");
        CHECK(image.truncated == 0, "embedded watermark is not truncated");
        check_watermark_regions(&image, 1);
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_page_fonts_free(&fonts);
    qw_pdf_view_close(doc);
}

static void test_nonembedded_body_and_image(void) {
    QwPdfViewDoc *doc = open_fixture("font/body-nonembedded.pdf");
    QwPdfDisplayList list;
    QwPdfRasterImage image;
    QwPdfViewPageText text;
    size_t i;
    int seen_text = 0;

    CHECK(doc != NULL, "non-embedded body fixture opens");
    if (doc == NULL) return;
    memset(&text, 0, sizeof(text));
    CHECK(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "non-embedded body text snapshot");
    for (i = 0u; i < text.run_count; ++i) {
        if (text.runs[i].text != NULL && !text.runs[i].is_image &&
            strcmp(text.runs[i].text, "Hello PDF") == 0) {
            seen_text = 1;
        }
    }
    CHECK(seen_text, "PDF text layer extracts non-embedded body text");
    qw_pdf_view_page_text_free(&text);

    memset(&list, 0, sizeof(list));
    CHECK(qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK,
          "non-embedded body renders a display list");
    CHECK(list.text_count == 1u && list.font_count == 0u &&
              list.glyph_count == 0u,
          "body text keeps its TEXT op without filling legacy tables");
    CHECK(list.layout != NULL && list.layout_glyph_count == 8u,
          "body text resolves eight layout glyphs (one real blank)");
    qw_pdf_display_list_free(&list);

    memset(&image, 0, sizeof(image));
    CHECK(qw_pdf_raster_page(doc, 0u, NULL, &image) == QW_STATUS_OK,
          "non-embedded body rasterizes");
    if (image.pixels != NULL) {
        CHECK(image.ops_skipped == 0u,
              "fallback body text is not reported as skipped");
        CHECK(count_nonwhite_pdf(&image, 10, 130, 160, 160) > 300,
              "fallback body text paints its band");
        CHECK(count_nonwhite_pdf(&image, 10, 40, 190, 50) == 1800,
              "fallback body still paints its grey vector block");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 200, 300) >= 2500 &&
                  count_nonwhite_pdf(&image, 0, 0, 200, 300) <= 2700,
              "fallback body has only the body text and vector block ink");
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_close(doc);

    doc = open_fixture("font/mixed-nonembedded.pdf");
    CHECK(doc != NULL, "mixed non-embedded fixture opens");
    if (doc == NULL) return;
    memset(&list, 0, sizeof(list));
    CHECK(qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK,
          "mixed page renders a display list");
    CHECK(list.text_count == 1u && list.image_count == 1u &&
              list.font_count == 0u && list.glyph_count == 0u,
          "mixed page keeps its image and layout text");
    CHECK(list.layout != NULL && list.layout_glyph_count == 8u,
          "mixed page resolves eight layout text glyphs");
    qw_pdf_display_list_free(&list);

    memset(&image, 0, sizeof(image));
    CHECK(qw_pdf_raster_page(doc, 0u, NULL, &image) == QW_STATUS_OK,
          "mixed page rasterizes");
    if (image.pixels != NULL) {
        CHECK(image.ops_skipped == 0u, "mixed fallback text is not skipped");
        CHECK(count_nonwhite_pdf(&image, 10, 220, 74, 284) == 4096,
              "image is painted beside the fallback text");
        CHECK(count_nonwhite_pdf(&image, 10, 150, 160, 180) > 300,
              "fallback mixed text paints its band");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 200, 300) >= 4800 &&
                  count_nonwhite_pdf(&image, 0, 0, 200, 300) <= 5000,
              "mixed page has image and text ink only");
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_close(doc);
}

static void test_blank_and_embedded_body(void) {
    QwPdfRasterImage image;
    QwPdfViewDoc *doc;
    QwPdfViewPageFonts fonts;

    CHECK(rasterize_fixture("font/blank.pdf", &image),
          "blank fixture rasterizes");
    if (image.pixels != NULL) {
        CHECK(image.ops_skipped == 0u, "blank page skips no ops");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 200, 300) == 0,
              "blank page stays white");
        qw_pdf_raster_image_free(&image);
    }

    doc = open_fixture("text-truetype.pdf");
    CHECK(doc != NULL, "embedded TrueType control opens");
    if (doc == NULL) return;
    memset(&fonts, 0, sizeof(fonts));
    CHECK(qw_pdf_view_page_fonts(doc, 0u, &fonts) == QW_STATUS_OK,
          "embedded control fonts snapshot");
    CHECK(fonts.count == 1u && fonts.items[0].embedded == 1,
          "embedded control font is reported embedded");
    qw_pdf_view_page_fonts_free(&fonts);
    memset(&image, 0, sizeof(image));
    CHECK(qw_pdf_raster_page(doc, 0u, NULL, &image) == QW_STATUS_OK,
          "embedded TrueType control rasterizes");
    if (image.pixels != NULL) {
        CHECK(image.ops_skipped == 0u,
              "embedded TrueType text is not counted as skipped");
        CHECK(count_nonwhite_pdf(&image, 0, 0, 120, 60) >= 80,
              "embedded TrueType glyph is still painted");
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_view_close(doc);
}

#ifdef QUIREWISE_PDF_USE_GRAPHICS
#include "../src/pdf_raster_private.h"
#endif

int main(void) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    if (getenv("QW_TEST_GRAPHICS_TEXT")) qw_raster_graphics_set_text_enabled(1);
#endif
    test_nonembedded_watermark("font/watermark-nonembedded.pdf", 0);
    test_nonembedded_watermark("font/watermark-nonembedded-widths.pdf", 1);
    test_embedded_watermark();
    test_nonembedded_body_and_image();
    test_blank_and_embedded_body();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_font_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_font_test: ok\n");
    return 0;
}
