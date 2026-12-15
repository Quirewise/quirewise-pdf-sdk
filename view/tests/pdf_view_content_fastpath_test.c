/*
 * U09 fast-path proof: the geometry read (qw_pdf_view_page_info) and the
 * content-flag scan (qw_pdf_view_page_content_flags) must not invoke the text
 * extractor.  This executable links the view library with counting stubs for
 * the three symbols the extractor unit exports (qw_pdf_extract_text,
 * qw_pdf_extract_text_ex and qw_pdf_clear_font_cache), so any call from the
 * fast path or the flag scan is observed directly.  A final call to
 * qw_pdf_view_page_text() proves that the probe is wired: it increments the
 * counter.
 *
 * Rasterisation cannot run here at all: Quirewise::PdfView links only
 * Quirewise::Pdf (no render or raster target), so neither path can allocate a
 * page bitmap.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "quirewise/pdf/internal/pdf_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_extract_calls = 0;

int qw_pdf_extract_text(QwPdfDocument *document, const QwPdfPage *page,
                        QwArena *arena, QwPdfPageText *text, QwReport *report) {
    (void)document;
    (void)page;
    (void)arena;
    (void)report;
    g_extract_calls++;
    if (text != NULL) {
        text->runs = NULL;
        text->run_count = 0u;
    }
    return QW_STATUS_OK;
}

int qw_pdf_extract_text_ex(QwPdfDocument *document, const QwPdfPage *page,
                           QwArena *arena, QwPdfPageText *text,
                           unsigned flags, QwReport *report) {
    (void)flags;
    return qw_pdf_extract_text(document, page, arena, text, report);
}

void qw_pdf_clear_font_cache(QwPdfDocument *document) {
    (void)document;
}

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, message)                                              \
    do {                                                                  \
        g_checks++;                                                       \
        if (!(cond)) {                                                    \
            g_failures++;                                                 \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,       \
                    (message));                                           \
        }                                                                 \
    } while (0)

static const char *g_data_dir = "tests/data/pdf";

static QwPdfViewDoc *open_pdf(const char *relative) {
    char path[1024];
    QwPdfViewOptions options;
    QwPdfViewDoc *doc = NULL;

    snprintf(path, sizeof(path), "%s/%s", g_data_dir, relative);
    qw_pdf_view_options_init(&options);
    if (qw_pdf_view_open_file(path, &options, &doc, NULL) != QW_STATUS_OK ||
        doc == NULL) {
        fprintf(stderr, "open failed for %s\n", path);
        return NULL;
    }
    return doc;
}

int main(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    QwPdfViewDoc *doc;
    QwPdfViewPageContentFlags flags;
    QwPdfViewPageInfo info;
    QwPdfViewPageText text;
    size_t bytes_before;

    if (dir != NULL && dir[0] != '\0') {
        g_data_dir = dir;
    }

    /* Ordinary text page: geometry and flags must not reach the extractor. */
    doc = open_pdf("content-flags/03-normal-text.pdf");
    if (doc == NULL) {
        return 2;
    }
    bytes_before = qw_pdf_view_document_bytes(doc);
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page_info text page");
    CHECK(info.width == 300.0 && info.height == 200.0, "geometry text page");
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page_info repeat");
    CHECK(g_extract_calls == 0, "page_info must not call the text extractor");

    memset(&flags, 0, sizeof(flags));
    CHECK(qw_pdf_view_page_content_flags(doc, 0u, &flags) == QW_STATUS_OK,
          "content flags text page");
    CHECK(flags.has_text == 1 && flags.has_visible_text == 1 &&
              flags.has_searchable_text == 1 && flags.has_transparency == 0,
          "text page flags");
    CHECK(g_extract_calls == 0,
          "content flags must not call the text extractor");
    CHECK(qw_pdf_view_document_bytes(doc) == bytes_before,
          "content flags must not grow the document arena");

    memset(&flags, 0, sizeof(flags));
    CHECK(qw_pdf_view_page_content_flags(doc, 0u, &flags) == QW_STATUS_OK,
          "content flags repeat");
    CHECK(g_extract_calls == 0, "repeated flag scan stays extraction-free");

    /* Prove the probe is wired: page_text does call the extractor. */
    memset(&text, 0, sizeof(text));
    CHECK(qw_pdf_view_page_text(doc, 0u, &text) == QW_STATUS_OK,
          "page_text runs through the stub");
    CHECK(text.run_count == 0u, "stub extraction returns no runs");
    qw_pdf_view_page_text_free(&text);
    CHECK(g_extract_calls == 1, "page_text must call the extractor once");

    /* Reading geometry/flags after page_text still does not extract. */
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page_info after page_text");
    memset(&flags, 0, sizeof(flags));
    CHECK(qw_pdf_view_page_content_flags(doc, 0u, &flags) == QW_STATUS_OK,
          "content flags after page_text");
    CHECK(g_extract_calls == 1, "only the explicit page_text extracted");
    qw_pdf_view_close(doc);

    /* Unknown page: geometry still succeeds without decoding the content. */
    doc = open_pdf("content-flags/05-unknown.pdf");
    if (doc == NULL) {
        return 2;
    }
    CHECK(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
          "page_info on undecodable content");
    CHECK(info.width == 300.0 && info.height == 200.0,
          "geometry independent of content decoding");
    memset(&flags, 0, sizeof(flags));
    CHECK(qw_pdf_view_page_content_flags(doc, 0u, &flags) == QW_STATUS_OK,
          "content flags on undecodable content");
    CHECK(flags.has_text == -1 && flags.has_visible_text == -1 &&
              flags.has_searchable_text == -1 && flags.has_transparency == -1,
          "undecodable content stays unknown");
    CHECK((flags.unknown_reason &
           QW_PDF_VIEW_CONTENT_UNKNOWN_CONTENT_FILTER) != 0u,
          "content filter reason recorded");
    CHECK(g_extract_calls == 1,
          "undecodable page geometry/flags must not extract text");
    qw_pdf_view_close(doc);

    /* Form text: form scanning decodes the form but not the text extractor. */
    doc = open_pdf("content-flags/06-form-annot.pdf");
    if (doc == NULL) {
        return 2;
    }
    memset(&flags, 0, sizeof(flags));
    CHECK(qw_pdf_view_page_content_flags(doc, 0u, &flags) == QW_STATUS_OK,
          "form page flags");
    CHECK(flags.has_text == 1 && flags.has_visible_text == 1 &&
              flags.has_searchable_text == 0 && flags.has_transparency == 0,
          "form page flags values");
    CHECK(g_extract_calls == 1, "form scan must not call the extractor");
    qw_pdf_view_close(doc);

    printf("pdf_view_content_fastpath_test: %d checks, %d failure(s), "
           "extract_calls=%d\n",
           g_checks, g_failures, g_extract_calls);
    return g_failures == 0 ? 0 : 1;
}
