/*
 * Adapter: SDK filtered-image resampling through standalone Quirewise::Raster.
 * Built only with QUIREWISE_PDF_SDK_USE_RASTER=ON (default OFF retains
 * pdf_resample.c). SDK render/image structures stay SDK-owned.
 */
#include "pdf_raster_private.h"

#include "quirewise/raster/raster.h"

QW_PDF_RASTER_LOCAL double qw_filter_image(const ImageFilter *filter, double u,
                                           double v, double rgb[3]) {
    QwrResampleImage image;
    QwrResampleFootprint footprint;
    if (filter == NULL || filter->entry == NULL) {
        return 0.0;
    }
    image.samples = filter->samples;
    image.bits = filter->bits;
    image.width = filter->width;
    image.height = filter->height;
    image.channels = filter->channels;
    image.stride = filter->stride;
    image.rgba = filter->rgba;
    image.mask = filter->entry->mask;
    image.mask_size = filter->entry->mask_size;
    image.mask_width = filter->entry->mask_width;
    image.mask_height = filter->entry->mask_height;
    image.has_decode = filter->entry->has_decode;
    for (int i = 0; i < 6; i++) {
        image.decode[i] = filter->entry->decode[i];
    }
    footprint.du_dx = filter->du_dx;
    footprint.dv_dx = filter->dv_dx;
    footprint.du_dy = filter->du_dy;
    footprint.dv_dy = filter->dv_dy;
    footprint.nx = filter->nx;
    footprint.ny = filter->ny;
    return qwr_filter_image(&image, &footprint, u, v, rgb);
}
