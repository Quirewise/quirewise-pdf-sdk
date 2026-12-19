/*
 * Minimal Quirewise shared-library consumer.
 *
 * Includes only the installed public header and links the dynamic library.
 * Usage: qwv_consumer <file.pdf> [password]
 *
 * The program demonstrates the ABI 3 version gate, document open, page
 * geometry, a text snapshot with clusters and selection, rasterization and
 * cooperative cancellation. It is deliberately independent of internal
 * headers and of Dart.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/qwv.h"

/* Largest prefix of `text` of at most `limit` bytes that ends on a UTF-8 code
 * point boundary. Used for the "text head" preview so the output stays valid
 * UTF-8 when the limit falls inside a multi-byte character. */
static size_t utf8_head_bytes(const char *text, size_t bytes, size_t limit) {
    size_t cut = limit < bytes ? limit : bytes;
    if (cut < bytes) {
        while (cut > 0u && ((unsigned char)text[cut] & 0xC0u) == 0x80u)
            --cut;
    }
    return cut;
}

int main(int argc, char **argv) {
    QwvOpenOptions open_options;
    QwvPageInfo page;
    QwvTextSnapshot *snapshot = NULL;
    QwvTextInfo info;
    QwvTextSelection *selection = NULL;
    QwvRasterReport report;
    QwvRasterRequest request;
    QwvOutlineEntry *outline = NULL;
    QwvPageAnalysis analysis;
    QwvFontDiagnostic *fonts = NULL;
    void *doc = NULL;
    const char *text;
    size_t bytes = 0u;
    size_t outline_count = 0u;
    size_t font_count = 0u;
    size_t page_count = 0u;
    uint64_t operation = 0u;
    int status;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.pdf> [password]\n", argv[0]);
        return 2;
    }

    /* Version gate: independent of every structure. */
    if (qwv_abi_version() != QWV_ABI_VERSION ||
        qwv_abi_check(QWV_ABI_VERSION) != 0) {
        fprintf(stderr, "qwv_consumer: incompatible library ABI %d (need %d)\n",
                qwv_abi_version(), QWV_ABI_VERSION);
        return 3;
    }
    printf("library: abi=%d version=%s capabilities=0x%X\n",
           qwv_abi_version(), qwv_version_string(), qwv_capabilities());

    qwv_open_options_init(&open_options);
    if (argc >= 3)
        open_options.password = argv[2];
    status = qwv_open_document(argv[1], &open_options, &doc);
    if (status != 0 || doc == NULL) {
        fprintf(stderr, "qwv_consumer: open failed: %s (%d)\n",
                qwv_status_name(status), status);
        return 1;
    }
    if (qwv_page_count(doc, &page_count) != 0 || page_count == 0u) {
        fprintf(stderr, "qwv_consumer: document has no pages\n");
        qwv_close(doc);
        return 1;
    }
    memset(&page, 0, sizeof(page));
    page.struct_size = sizeof(page);
    page.abi_version = QWV_ABI_VERSION;
    status = qwv_page_geometry(doc, 0u, &page);
    if (status != 0) {
        fprintf(stderr, "qwv_consumer: page geometry failed: %s (%d)\n",
                qwv_status_name(status), status);
        qwv_close(doc);
        return 1;
    }
    printf("page: 0/%zu %.3fx%.3f pt rotation=%d user_unit=%.3f\n", page_count,
           page.width, page.height, page.rotation, page.user_unit);

    memset(&analysis, 0, sizeof(analysis));
    analysis.struct_size = sizeof(analysis);
    analysis.abi_version = QWV_ABI_VERSION;
    if (qwv_page_analysis(doc, 0u, &analysis) == 0) {
        printf("analysis: class=%d confidence=%d hidden=%u ocr_bytes=%u "
               "images=%u\n",
               (int)analysis.page_class, (int)analysis.confidence,
               analysis.hidden_cluster_count, analysis.ocr_text_bytes,
               analysis.image_count);
    }

    status = qwv_text_snapshot_open(doc, 0u, QWV_TEXT_SNAPSHOT_READING_ORDER,
                                    &snapshot);
    if (status == 0 && snapshot != NULL) {
        memset(&info, 0, sizeof(info));
        info.struct_size = sizeof(info);
        info.abi_version = QWV_ABI_VERSION;
        if (qwv_text_info(snapshot, &info) == 0) {
            text = qwv_text_source_text(snapshot, &bytes);
            printf("text: lines=%zu clusters=%zu chars=%zu utf16=%zu bytes=%zu "
                   "reading_order=%u\n",
                   info.line_count, info.cluster_count, info.char_count,
                   qwv_text_source_utf16_units(snapshot), bytes,
                   info.reading_order_mode);
            if (bytes > 0u && qwv_text_select_logical(snapshot, 0u, 2u,
                                                      &selection) == 0 &&
                selection != NULL) {
                printf("selection: clusters=%zu text=%s\n",
                       qwv_text_selection_cluster_count(selection),
                       qwv_text_selection_text(selection, NULL));
                qwv_text_selection_close(selection);
            }
            if (text != NULL && bytes > 120u) {
                size_t head = utf8_head_bytes(text, bytes, 120u);
                printf("text head: %.*s...\n", (int)head, text);
            }
            else if (text != NULL)
                printf("text head: %s\n", text);
        }
        qwv_text_snapshot_close(snapshot);
    } else {
        printf("text: unavailable: %s (%d)\n", qwv_status_name(status),
               status);
    }

    if (qwv_outline(doc, &outline, &outline_count) == 0) {
        printf("outline: %zu entries\n", outline_count);
        qwv_outline_free(outline, outline_count);
    }
    if (qwv_font_diagnostics(doc, 0u, &fonts, &font_count) == 0) {
        printf("font diagnostics: %zu\n", font_count);
        qwv_font_diagnostics_free(fonts, font_count);
    }

    memset(&report, 0, sizeof(report));
    report.struct_size = sizeof(report);
    report.abi_version = QWV_ABI_VERSION;
    status = qwv_raster(doc, 0u, NULL, &report);
    if (status == 0) {
        printf("raster: %dx%d %zu bytes purpose=%d coverage=0x%X\n",
               report.width, report.height, report.bytes,
               (int)report.purpose, report.coverage);
        qwv_raster_free(&report);
    } else {
        printf("raster: unavailable: %s (%d)\n", qwv_status_name(status),
               status);
    }

    /* Cooperative cancellation: pre-cancel an operation, then observe it. */
    if (qwv_operation_open(&operation) == 0) {
        (void)qwv_operation_cancel(operation);
        memset(&request, 0, sizeof(request));
        request.struct_size = sizeof(request);
        request.abi_version = QWV_ABI_VERSION;
        request.purpose = QWV_RASTER_PURPOSE_VIEW;
        request.scale = 1.0;
        request.operation_id = operation;
        memset(&report, 0, sizeof(report));
        report.struct_size = sizeof(report);
        report.abi_version = QWV_ABI_VERSION;
        status = qwv_raster(doc, 0u, &request, &report);
        printf("cancelled raster: %s (%d)\n", qwv_status_name(status), status);
        qwv_raster_free(&report);
        (void)qwv_operation_release(operation);
    }

    qwv_close(doc);
    printf("qwv_consumer: ok\n");
    return 0;
}
