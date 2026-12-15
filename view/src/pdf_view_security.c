/*
 * Independent encryption facts and effective print permission.
 *
 * Kept outside pdf_view.c so the existing handle unit does not grow.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_view_internal.h"

#include <string.h>

QwStatus qw_pdf_view_security_info(const QwPdfViewDoc *doc,
                                   QwPdfViewSecurityInfo *out_info) {
    if (out_info == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    /* Conservative defaults: never zero-initialize the unlock state, because
     * QW_PDF_VIEW_UNLOCKED is also zero. */
    out_info->encryption = QW_PDF_VIEW_ENCRYPTION_UNKNOWN;
    out_info->lock_state = QW_PDF_VIEW_LOCKED;
    out_info->print_permission = QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN;
    out_info->session = QW_PDF_VIEW_SESSION_UNKNOWN;
    if (doc == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }

    out_info->encryption = qw_pdf_is_encrypted(doc->document)
                               ? QW_PDF_VIEW_ENCRYPTION_ENCRYPTED
                               : QW_PDF_VIEW_ENCRYPTION_NONE;
    out_info->lock_state = doc->lock;
    switch (qw_pdf_crypt_session(doc->document)) {
        case QW_PDF_CRYPT_SESSION_USER:
            out_info->session = QW_PDF_VIEW_SESSION_USER;
            break;
        case QW_PDF_CRYPT_SESSION_OWNER:
            out_info->session = QW_PDF_VIEW_SESSION_OWNER;
            break;
        case QW_PDF_CRYPT_SESSION_NONE:
        default:
            out_info->session = QW_PDF_VIEW_SESSION_NONE;
            break;
    }
    switch (qw_pdf_crypt_print_permission(doc->document)) {
        case QW_PDF_PRINT_PERMISSION_ALLOWED:
            out_info->print_permission =
                QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED;
            break;
        case QW_PDF_PRINT_PERMISSION_REDUCED_QUALITY:
            out_info->print_permission =
                QW_PDF_VIEW_PRINT_PERMISSION_REDUCED_QUALITY;
            break;
        case QW_PDF_PRINT_PERMISSION_DENIED:
            out_info->print_permission =
                QW_PDF_VIEW_PRINT_PERMISSION_DENIED;
            break;
        case QW_PDF_PRINT_PERMISSION_UNKNOWN:
        default:
            out_info->print_permission =
                QW_PDF_VIEW_PRINT_PERMISSION_UNKNOWN;
            break;
    }
    return QW_STATUS_OK;
}
