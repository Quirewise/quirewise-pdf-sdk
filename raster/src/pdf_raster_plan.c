#include "pdf_raster_plan.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>

QwStatus qw_raster_plan_extent(double width, double height, double scale,
                               double user_unit, size_t max_pixels,
                               int allow_truncated, int *out_width,
                               int *out_height, int *out_truncated) {
    double effective_scale;
    double dw;
    double dh;
    size_t pixels;
    int device_width;
    int device_height;

    /*
     * /UserUnit scales user units to 72-dpi points. The view already reports
     * display dimensions multiplied by it, while the raster extent and the
     * viewport stay in raw user space, so apply it once here: every device
     * coordinate is (user - origin) * user_unit * scale.
     */
    effective_scale = scale * (user_unit > 0.0 ? user_unit : 1.0);
    dw = ceil(width * effective_scale);
    dh = ceil(height * effective_scale);
    if (!(width > 0.0) || !(height > 0.0) || !(effective_scale > 0.0) ||
        !(dw >= 1.0) || !(dh >= 1.0) || !isfinite(dw) || !isfinite(dh)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (dw > (double)INT_MAX || dh > (double)INT_MAX) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    device_width = (int)dw;
    device_height = (int)dh;
    if ((size_t)device_height > SIZE_MAX / (size_t)device_width) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixels = (size_t)device_width * (size_t)device_height;
    if (pixels > max_pixels) {
        /* Truncation only drops whole bottom rows. If not even one full row
         * fits the budget, refuse instead of allocating past it. */
        if (!allow_truncated || (size_t)device_width > max_pixels) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        device_height = (int)(max_pixels / (size_t)device_width);
        if (device_height < 1) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        *out_truncated = 1;
    }
    *out_width = device_width;
    *out_height = device_height;
    return QW_STATUS_OK;
}

QwStatus qw_raster_plan_device_extent(int width, int height,
                                      size_t max_pixels, int allow_truncated,
                                      int *out_width, int *out_height,
                                      int *out_truncated) {
    int device_width = width;
    int device_height = height;
    size_t pixels;

    if (out_width == NULL || out_height == NULL || out_truncated == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (device_width <= 0 || device_height <= 0)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    pixels = (size_t)device_width * (size_t)device_height;
    if (pixels > max_pixels) {
        if (!allow_truncated || (size_t)device_width > max_pixels)
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        device_height = (int)(max_pixels / (size_t)device_width);
        if (device_height < 1)
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        *out_truncated = 1;
    }
    *out_width = device_width;
    *out_height = device_height;
    return QW_STATUS_OK;
}
