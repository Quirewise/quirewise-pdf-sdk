#ifndef QW_PDF_RASTER_SAMPLE_H
#define QW_PDF_RASTER_SAMPLE_H

/*
 * Generic device sampler (generic sampler conventions, integration).
 *
 * This is the raster component's device sampling entry. It implements the
 * generic sampling algorithm agreed with the generic sampler inside the SDK (no Image
 * private header or  link dependency), with these locked conventions:
 *
 * Coordinates
 * - Destination pixel (x, y) is sampled at its centre (x + 0.5, y + 0.5).
 * - source pixel (i, j) covers [i, i+1) x [j, j+1); row 0 is the top row.
 * - The affine maps destination centre coordinates to source pixel
 *   coordinates:
 *       sx = m00 * (x + 0.5) + m01 * (y + 0.5) + m02
 *       sy = m10 * (x + 0.5) + m11 * (y + 0.5) + m12
 *   which is the source-pixel form of the generic affine
 *   (m00 = W*by/det, m01 = -W*bx/det, m02 = W*(bx*ey - by*ex)/det,
 *    m10 = H*ay/det, m11 = -H*ax/det, m12 = H - H*(ay*ex - ax*ey)/det).
 *
 * Alpha
 * - Sources are straight (non-premultiplied): 1 = grey, 3 = RGB, 4 = RGBA
 *   with `has_alpha`. Filtering integrates in premultiplied space
 *   (colour * alpha); the returned alpha is coverage in [0, 1] and the
 *   returned colour is un-premultiplied (straight). A fully transparent
 *   sample contributes coverage but no colour.
 * - QW_RASTER_SAMPLE_TRANSPARENT treats the source as transparent outside
 *   [0, width) x [0, height); QW_RASTER_SAMPLE_CLAMP extends the edge.
 *
 * Modes
 * - NEAREST: one tap at floor(sx), floor(sy).
 * - BILINEAR: one premultiplied bilinear tap; transparent outside drops the
 *   pixel. BILINEAR is provided for explicit callers and is not the default
 *   page-image mode.
 * - AREA: exact area integration for axis-aligned footprints and an area
 *   supersampling estimator for rotated/sheared footprints. This is the
 *   locked generic mode for page image sampling: it agrees with the 既有采样
 *   filtered path (which it replaces for generic straight RGB/RGBA/grey
 *   payloads), while BILINEAR does not.
 */

#include <stddef.h>
#include <stdint.h>

#define QW_RASTER_SAMPLE_NEAREST 0
#define QW_RASTER_SAMPLE_BILINEAR 1
#define QW_RASTER_SAMPLE_AREA 2

#define QW_RASTER_SAMPLE_CLAMP 0
#define QW_RASTER_SAMPLE_TRANSPARENT 1

typedef struct QwRasterSampleSource {
    const uint8_t *pixels; /* straight samples, top row first */
    size_t width;
    size_t height;
    size_t channels; /* 1, 3 or 4 */
    int has_alpha;   /* 1 when channels == 4 carries straight alpha */
} QwRasterSampleSource;

typedef struct QwRasterSampleAffine {
    double m00;
    double m01;
    double m02;
    double m10;
    double m11;
    double m12;
} QwRasterSampleAffine;

/*
 * Samples destination pixel (x, y). rgb receives straight colour and *alpha
 * the coverage in [0, 1]. Returns 1 when *alpha > 0, 0 for an empty pixel.
 * Invalid arguments return 0 with rgb zeroed and *alpha = 0.
 */
int qw_raster_sample_pixel(const QwRasterSampleSource *source,
                           const QwRasterSampleAffine *affine, int x, int y,
                           int mode, int outside, double rgb[3],
                           double *alpha);

#endif /* QW_PDF_RASTER_SAMPLE_H */
