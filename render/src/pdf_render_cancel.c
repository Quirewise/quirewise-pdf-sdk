/*
 * Cancellable render entry point (U07).
 *
 * The interpreter itself polls qw_pdf_view_cancel_poll(); this wrapper owns the
 * operation state transition so callers only pass a single-operation id.
 */

#include "quirewise/pdf_render/pdf_render.h"

#include <string.h>

QwStatus qw_pdf_render_page_op(QwPdfViewDoc *doc, size_t index,
                               QwPdfViewOpId op, QwPdfDisplayList *out_list) {
    QwPdfViewCancel *previous = NULL;
    QwStatus status;

    if (op == QW_PDF_VIEW_OP_NONE) {
        return qw_pdf_render_page(doc, index, out_list);
    }
    if (out_list == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_op_enter(op, &previous);
    if (status != QW_STATUS_OK) {
        memset(out_list, 0, sizeof(*out_list));
        return status;
    }
    status = qw_pdf_render_page(doc, index, out_list);
    qw_pdf_view_op_leave(op, previous, status);
    if (status == QW_STATUS_ERR_CANCELLED) {
        memset(out_list, 0, sizeof(*out_list));
    }
    return status;
}
