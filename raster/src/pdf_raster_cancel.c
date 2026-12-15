/*
 * Cancellable raster entry point (U07).
 *
 * qw_pdf_raster_page() already polls the cancel token bound to the calling
 * thread; this wrapper owns the single-operation state transition so callers
 * only pass an operation id.
 */

#include "quirewise/pdf_raster/pdf_raster.h"

#include <string.h>

QwStatus qw_pdf_raster_page_op(const QwPdfViewDoc *doc, size_t index,
                               const QwPdfRasterOptions *options,
                               QwPdfViewOpId op,
                               QwPdfRasterImage *out_image) {
    QwPdfViewCancel *previous = NULL;
    QwStatus status;

    if (op == QW_PDF_VIEW_OP_NONE) {
        return qw_pdf_raster_page(doc, index, options, out_image);
    }
    if (out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_op_enter(op, &previous);
    if (status != QW_STATUS_OK) {
        memset(out_image, 0, sizeof(*out_image));
        return status;
    }
    status = qw_pdf_raster_page(doc, index, options, out_image);
    qw_pdf_view_op_leave(op, previous, status);
    if (status == QW_STATUS_ERR_CANCELLED) {
        memset(out_image, 0, sizeof(*out_image));
    }
    return status;
}
