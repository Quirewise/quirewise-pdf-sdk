/*
 * Adapter: SDK generic sampler API through standalone Quirewise::Raster.
 * Built only with QUIREWISE_PDF_SDK_USE_RASTER=ON (default OFF retains
 * pdf_sample.c). Boundary conversion preserves the SDK public structure ABI.
 */
#include "pdf_sample.h"

#include "quirewise/raster/raster.h"

_Static_assert(sizeof(QwrSampleSource) == sizeof(QwRasterSampleSource),
               "sample source layout size mismatch");
_Static_assert(sizeof(QwrSampleAffine) == sizeof(QwRasterSampleAffine),
               "sample affine layout size mismatch");

int qw_raster_sample_pixel(const QwRasterSampleSource *source,
                           const QwRasterSampleAffine *affine, int x, int y,
                           int mode, int outside, double rgb[3],
                           double *alpha) {
    QwrSampleSource converted_source;
    QwrSampleAffine converted_affine;
    QwrSampleSource *source_ptr = NULL;
    QwrSampleAffine *affine_ptr = NULL;
    if (source != NULL) {
        converted_source.pixels = source->pixels;
        converted_source.width = source->width;
        converted_source.height = source->height;
        converted_source.channels = source->channels;
        converted_source.has_alpha = source->has_alpha;
        source_ptr = &converted_source;
    }
    if (affine != NULL) {
        converted_affine.m00 = affine->m00;
        converted_affine.m01 = affine->m01;
        converted_affine.m02 = affine->m02;
        converted_affine.m10 = affine->m10;
        converted_affine.m11 = affine->m11;
        converted_affine.m12 = affine->m12;
        affine_ptr = &converted_affine;
    }
    return qwr_sample_pixel(source_ptr, affine_ptr, x, y, mode, outside,
                            rgb, alpha);
}
