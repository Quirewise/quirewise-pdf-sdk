/*
 * Public raster entry points: option defaults, thumbnails and the historical
 * plus purpose-aware page renderers. Kept out of pdf_raster.c so the rasterizer
 * unit does not grow.
 */

#include "quirewise/pdf_raster/pdf_raster.h"

#include "pdf_raster_internal.h"

#include <math.h>
#include <string.h>

QwStatus qw_pdf_raster_options_init(QwPdfRasterOptions *options) {
    if (options == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->scale = 1.0;
    options->background = 0xFFFFFFFFu;
    options->max_pixels = QW_RASTER_DEFAULT_PIXELS;
    options->has_viewport = 0;
    options->allow_truncated = 0;
    options->has_device_rect = 0;
    return QW_STATUS_OK;
}


QwStatus qw_pdf_raster_page(const QwPdfViewDoc *doc, size_t index,
                            const QwPdfRasterOptions *options,
                            QwPdfRasterImage *out_image) {
    return qw_pdf_raster_page_impl(doc, index, 1, QW_PDF_PURPOSE_VIEW,
                                   options, out_image, NULL);
}

QwStatus qw_pdf_raster_page_for_purpose(
    const QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    const QwPdfRasterOptions *options, QwPdfRasterImage *out_image,
    QwPdfRasterDiagnostics *out_diagnostics) {
    if (doc == NULL || out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
        if (out_diagnostics != NULL) {
            memset(out_diagnostics, 0, sizeof(*out_diagnostics));
            out_diagnostics->struct_size = sizeof(*out_diagnostics);
        }
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_raster_page_impl(doc, index, 0, purpose, options,
                                   out_image, out_diagnostics);
}
