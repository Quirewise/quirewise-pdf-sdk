/*
 * Adapter: SDK raster extent/budget planning through standalone Raster.
 * Built only with QUIREWISE_PDF_SDK_USE_RASTER=ON (default retains
 * pdf_raster_plan.c). SDK status codes remain at the public boundary.
 */
#include "pdf_raster_plan.h"

#include "quirewise/raster/raster.h"

static QwStatus map_plan_status(QwrPlanStatus status) {
    if (status == QWR_PLAN_OK) return QW_STATUS_OK;
    if (status == QWR_PLAN_INVALID_ARGUMENT) return QW_STATUS_ERR_INVALID_ARGUMENT;
    return QW_STATUS_ERR_RESOURCE_LIMIT;
}

QwStatus qw_raster_plan_extent(double width, double height, double scale,
                               double user_unit, size_t max_pixels,
                               int allow_truncated, int *out_width,
                               int *out_height, int *out_truncated) {
    return map_plan_status(qwr_plan_extent(width, height, scale, user_unit,
                                           max_pixels, allow_truncated,
                                           out_width, out_height, out_truncated));
}

QwStatus qw_raster_plan_device_extent(int width, int height,
                                      size_t max_pixels, int allow_truncated,
                                      int *out_width, int *out_height,
                                      int *out_truncated) {
    return map_plan_status(qwr_plan_device_extent(width, height, max_pixels,
                                                  allow_truncated, out_width,
                                                  out_height, out_truncated));
}
