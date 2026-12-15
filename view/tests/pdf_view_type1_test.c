/*
 * Type 1 glyph-name mapping through the view layer.
 *
 * The deterministic three-page fixture embeds a 363-byte Type 1 font whose
 * /Differences names are square, two and curve. The feature gate
 * QW_PDF_TYPE1_GLYPHS lives in the pinned PDF library and is read by
 * view/src/pdf_glyph_map.c. On a PDF that advertises it the view maps each
 * name to the charstring index (1, 2, 3); on an older PDF the same font falls
 * back to gid 0 without breaking the build.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/pdf/internal/pdf_internal.h"

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_type1_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

int main(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    static const char *codes[] = {"A", "B", "C"};
    static const char *names[] = {"square", "two", "curve"};
#if defined(QW_PDF_TYPE1_GLYPHS)
    static const uint32_t gids[] = {1u, 2u, 3u};
#endif
    size_t page;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    snprintf(path, sizeof(path), "%s/type1/type1-geometry.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "type1 fixture opens");
    if (doc == NULL) return 1;
    check(qw_pdf_view_page_count(doc) == 3u, "type1 fixture has three pages");
    for (page = 0u; page < 3u; ++page) {
        QwPdfViewScope *scope = NULL;
        QwPdfViewFontProgram program;
        QwPdfViewGlyph *glyphs = NULL;
        size_t glyph_count = 0u;
        char glyph_name[64];
        QwStatus status;

        check(qw_pdf_view_font_glyph_name(doc, page, "F1",
                                          (uint32_t)codes[page][0],
                                          glyph_name,
                                          sizeof(glyph_name)) == QW_STATUS_OK &&
                  strcmp(glyph_name, names[page]) == 0,
              "type1 /Differences name resolves");
        memset(&program, 0, sizeof(program));
        check(qw_pdf_view_scope_page(doc, page, &scope) == QW_STATUS_OK,
              "type1 page scope opens");
        if (scope == NULL) continue;
        status = qw_pdf_view_text_run_in_scope(
            doc, scope, "F1", (const uint8_t *)codes[page], 1u, &program,
            &glyphs, &glyph_count);
        check(status == QW_STATUS_OK, "type1 text run maps");
        check(glyph_count == 1u, "type1 run has one glyph");
        check(program.is_cff == 0, "type1 program is not flagged as CFF");
        check(program.size == 363u, "type1 program has the embedded bytes");
        check(program.units_per_em == 1000u, "type1 units per em is 1000");
        if (glyph_count == 1u) {
            check(glyphs[0].advance == 500u, "type1 /Widths advance is kept");
#if defined(QW_PDF_TYPE1_GLYPHS)
            check(glyphs[0].gid == gids[page],
                  "type1 glyph id follows the charstring name");
#else
            check(glyphs[0].gid == 0u,
                  "type1 mapping is inert without the PDF feature gate");
#endif
        }
        free(glyphs);
        qw_pdf_view_scope_free(scope);
    }
    qw_pdf_view_close(doc);
    if (failures != 0) {
        fprintf(stderr, "pdf_view_type1_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_view_type1_test: all checks passed");
    return 0;
}
