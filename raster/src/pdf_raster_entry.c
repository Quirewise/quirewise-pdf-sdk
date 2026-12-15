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
    return QW_STATUS_OK;
}


QwStatus qw_pdf_raster_thumbnail(const QwPdfViewDoc *doc, size_t index,
                                 uint32_t max_width, uint32_t max_height,
                                 const QwPdfRasterOptions *options,
                                 QwPdfRasterImage *out_image) {
    QwPdfViewPageInfo info;
    QwPdfRasterOptions local;
    double base_scale;
    double scale;
    int width_px;
    int height_px;

    if (doc == NULL || out_image == NULL || max_width == 0u ||
        max_height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&info, 0, sizeof(info));
    if (qw_pdf_view_page_info(doc, index, &info) != QW_STATUS_OK) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (!(info.width > 0.0) || !(info.height > 0.0)) {
        return QW_STATUS_ERR_FORMAT;
    }
    if (options != NULL) {
        local = *options;
    } else {
        (void)qw_pdf_raster_options_init(&local);
    }
    base_scale = local.scale > 0.0 ? local.scale : 1.0;
    scale = base_scale;
    if (scale * info.width > (double)max_width) {
        scale = (double)max_width / info.width;
    }
    if (scale * info.height > (double)max_height) {
        double by_height = (double)max_height / info.height;
        if (by_height < scale) {
            scale = by_height;
        }
    }
    if (!(scale > 0.0)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    width_px = (int)ceil(info.width * scale);
    height_px = (int)ceil(info.height * scale);
    while (width_px > (int)max_width || height_px > (int)max_height) {
        scale *= 0.999;
        width_px = (int)ceil(info.width * scale);
        height_px = (int)ceil(info.height * scale);
    }
    local.scale = scale;
    return qw_pdf_raster_page(doc, index, &local, out_image);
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
