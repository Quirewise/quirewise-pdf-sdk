/*
 * Page classification and hidden-text analysis exposed by the view handle.
 * The analysis itself belongs to the PDF component; this unit owns only the
 * short-lived arena and copy-out boundary.
 */

#include "pdf_view_internal.h"

#include <string.h>

#include "quirewise/pdf/pdf_page_analysis.h"

QwStatus qw_pdf_view_page_analysis(const QwPdfViewDoc *doc, size_t page_index,
                                   QwPdfPageAnalysisInfo *out_info,
                                   QwError *error) {
    QwArena *arena;
    QwPdfPageAnalysis *analysis = NULL;
    QwError local_error;
    const QwPdfPage *page;
    QwStatus status;

    if (doc == NULL || doc->document == NULL || out_info == NULL ||
        out_info->struct_size != sizeof(*out_info)) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "page analysis needs a handle and an initialised "
                         "output structure");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_SECURITY, "pdf/view/locked",
                         "the document is locked");
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, page_index);
    if (page == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "page index is out of range");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                         "pdf/view/out_of_memory",
                         "cannot allocate page analysis scratch");
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_error_clear(&local_error);
    status = qw_pdf_analyze_page(doc->document, page, arena, 0u, NULL,
                                 &analysis, &local_error);
    if (status == QW_STATUS_OK)
        status = qw_pdf_page_analysis_info(analysis, out_info);
    qw_pdf_page_analysis_destroy(analysis);
    qw_arena_destroy(arena);
    if (status != QW_STATUS_OK) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->struct_size = sizeof(*out_info);
        if (error != NULL) {
            if (qw_error_is_set(&local_error))
                *error = local_error;
            else
                qw_error_set(error, status, "pdf/view/analysis_failed",
                             "cannot analyse the page");
        }
        return status;
    }
    if (error != NULL)
        qw_error_clear(error);
    return QW_STATUS_OK;
}
