/*
 * Thumbnail sizing entry point, split out of pdf_raster.c so the page path
 * keeps its mechanical-audit size budget. It shares the public page path,
 * pixel budget and lock/security semantics.
 */

#include "quirewise/pdf_raster/pdf_raster.h"

#include <math.h>
#include <string.h>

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
    QwStatus status;

    if (doc == NULL || out_image == NULL || max_width == 0u ||
        max_height == 0u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    memset(&info, 0, sizeof(info));
    /* Preserve the page-query status: a locked document reports ERR_SECURITY,
     * not ERR_INVALID_ARGUMENT, matching qw_pdf_raster_page(). */
    status = qw_pdf_view_page_info(doc, index, &info);
    if (status != QW_STATUS_OK) {
        return status;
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
