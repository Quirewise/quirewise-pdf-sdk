/* Generic device sampler: generic affine sampling with locked straight
 * Alpha and centre-based coordinates. See pdf_sample.h for the contract. */

#include "pdf_sample.h"

#include <math.h>
#include <string.h>

static double sample_clamp(double value, double low, double high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void sample_read(const QwRasterSampleSource *source, size_t i,
                        size_t j, double rgb[3], double *alpha) {
    const uint8_t *p =
        source->pixels + (j * source->width + i) * source->channels;
    rgb[0] = (double)p[0] / 255.0;
    if (source->channels == 1u) {
        rgb[1] = rgb[0];
        rgb[2] = rgb[0];
        *alpha = 1.0;
        return;
    }
    rgb[1] = (double)p[1] / 255.0;
    rgb[2] = (double)p[2] / 255.0;
    *alpha = source->channels == 4u && source->has_alpha
                 ? (double)p[3] / 255.0
                 : 1.0;
}

/* One premultiplied bilinear tap at source pixel coordinates (px, py). */
static void sample_bilinear(const QwRasterSampleSource *source, double px,
                            double py, double rgb[3], double *alpha) {
    double x = sample_clamp(px - 0.5, 0.0, (double)(source->width - 1u));
    double y = sample_clamp(py - 0.5, 0.0, (double)(source->height - 1u));
    size_t x0 = (size_t)x;
    size_t y0 = (size_t)y;
    size_t x1 = x0 + 1u < source->width ? x0 + 1u : x0;
    size_t y1 = y0 + 1u < source->height ? y0 + 1u : y0;
    double ax = x - (double)x0;
    double ay = y - (double)y0;
    double weight[4];
    size_t ii[4];
    size_t jj[4];
    double premultiplied[3] = {0.0, 0.0, 0.0};
    double coverage = 0.0;
    int k;
    weight[0] = (1.0 - ax) * (1.0 - ay);
    weight[1] = ax * (1.0 - ay);
    weight[2] = (1.0 - ax) * ay;
    weight[3] = ax * ay;
    ii[0] = x0; jj[0] = y0;
    ii[1] = x1; jj[1] = y0;
    ii[2] = x0; jj[2] = y1;
    ii[3] = x1; jj[3] = y1;
    for (k = 0; k < 4; ++k) {
        double tap_rgb[3];
        double tap_alpha;
        double w;
        sample_read(source, ii[k], jj[k], tap_rgb, &tap_alpha);
        w = weight[k] * tap_alpha;
        coverage += w;
        premultiplied[0] += w * tap_rgb[0];
        premultiplied[1] += w * tap_rgb[1];
        premultiplied[2] += w * tap_rgb[2];
    }
    *alpha = coverage;
    if (coverage > 0.0) {
        rgb[0] = premultiplied[0] / coverage;
        rgb[1] = premultiplied[1] / coverage;
        rgb[2] = premultiplied[2] / coverage;
    } else {
        rgb[0] = rgb[1] = rgb[2] = 0.0;
    }
}

/* Axis-aligned exact box area: integrate the source pixels overlapping the
 * destination pixel's footprint. Premultiplied weights; coverage is the
 * integrated alpha divided by the full footprint area (transparent outside). */
static int sample_area_axis(const QwRasterSampleSource *source, double sx0,
                            double sy0, double m00, double m11, double rgb[3],
                            double *alpha) {
    double xa = sx0 - 0.5 * m00;
    double xb = sx0 + 0.5 * m00;
    double ya = sy0 - 0.5 * m11;
    double yb = sy0 + 0.5 * m11;
    double area = fabs(m00 * m11);
    double premultiplied[3] = {0.0, 0.0, 0.0};
    double sum_alpha = 0.0;
    size_t i, j;
    if (xa > xb) {
        double t = xa;
        xa = xb;
        xb = t;
    }
    if (ya > yb) {
        double t = ya;
        ya = yb;
        yb = t;
    }
    if (area <= 0.0)
        return 0;
    xa = sample_clamp(xa, 0.0, (double)source->width);
    xb = sample_clamp(xb, 0.0, (double)source->width);
    ya = sample_clamp(ya, 0.0, (double)source->height);
    yb = sample_clamp(yb, 0.0, (double)source->height);
    if (xb <= xa || yb <= ya)
        return 0;
    for (j = (size_t)floor(ya); j < (size_t)ceil(yb); ++j) {
        double y_overlap = fmin(yb, (double)j + 1.0) -
                           fmax(ya, (double)j);
        if (y_overlap <= 0.0)
            continue;
        for (i = (size_t)floor(xa); i < (size_t)ceil(xb); ++i) {
            double x_overlap = fmin(xb, (double)i + 1.0) -
                               fmax(xa, (double)i);
            double w;
            double tap_rgb[3];
            double tap_alpha;
            if (x_overlap <= 0.0)
                continue;
            sample_read(source, i, j, tap_rgb, &tap_alpha);
            w = x_overlap * y_overlap * tap_alpha;
            sum_alpha += w;
            premultiplied[0] += w * tap_rgb[0];
            premultiplied[1] += w * tap_rgb[1];
            premultiplied[2] += w * tap_rgb[2];
        }
    }
    *alpha = sum_alpha / area;
    if (sum_alpha > 0.0) {
        rgb[0] = premultiplied[0] / sum_alpha;
        rgb[1] = premultiplied[1] / sum_alpha;
        rgb[2] = premultiplied[2] / sum_alpha;
    } else {
        rgb[0] = rgb[1] = rgb[2] = 0.0;
    }
    return *alpha > 0.0;
}

/* Rotated/sheared footprint: area supersampling estimator (same structure as
 * the existing filtered path, expressed in source pixel coordinates). */
static int sample_area_general(const QwRasterSampleSource *source,
                               const QwRasterSampleAffine *a, double sx0,
                               double sy0, double rgb[3], double *alpha) {
    double ru = 0.5 * (fabs(a->m00) + fabs(a->m01)) / (double)source->width;
    double rv = 0.5 * (fabs(a->m10) + fabs(a->m11)) / (double)source->height;
    double un = sx0 / (double)source->width;
    double vn = sy0 / (double)source->height;
    int nx = (int)ceil(hypot(a->m00, a->m10));
    int ny = (int)ceil(hypot(a->m01, a->m11));
    double inv;
    double premultiplied[3] = {0.0, 0.0, 0.0};
    double coverage = 0.0;
    int i, j;
    if (nx < 1) nx = 1;
    if (ny < 1) ny = 1;
    if (nx > 16) nx = 16;
    if (ny > 16) ny = 16;
    if (un < ru || un > 1.0 - ru || vn < rv || vn > 1.0 - rv) {
        if (nx < 4) nx = 4;
        if (ny < 4) ny = 4;
    }
    inv = 1.0 / ((double)nx * (double)ny);
    for (j = 0; j < ny; ++j) {
        double dy = ((double)j + 0.5) / (double)ny - 0.5;
        for (i = 0; i < nx; ++i) {
            double dx = ((double)i + 0.5) / (double)nx - 0.5;
            double s = sx0 + dx * a->m00 + dy * a->m01;
            double t = sy0 + dx * a->m10 + dy * a->m11;
            double tap_rgb[3];
            double tap_alpha;
            if (!(s >= 0.0 && s < (double)source->width && t >= 0.0 &&
                  t < (double)source->height))
                continue;
            sample_bilinear(source, s, t, tap_rgb, &tap_alpha);
            coverage += inv * tap_alpha;
            premultiplied[0] += inv * tap_alpha * tap_rgb[0];
            premultiplied[1] += inv * tap_alpha * tap_rgb[1];
            premultiplied[2] += inv * tap_alpha * tap_rgb[2];
        }
    }
    *alpha = coverage;
    if (coverage > 0.0) {
        rgb[0] = premultiplied[0] / coverage;
        rgb[1] = premultiplied[1] / coverage;
        rgb[2] = premultiplied[2] / coverage;
    } else {
        rgb[0] = rgb[1] = rgb[2] = 0.0;
    }
    return *alpha > 0.0;
}

int qw_raster_sample_pixel(const QwRasterSampleSource *source,
                           const QwRasterSampleAffine *affine, int x, int y,
                           int mode, int outside, double rgb[3],
                           double *alpha) {
    double cx;
    double cy;
    double sx;
    double sy;
    if (rgb == NULL || alpha == NULL)
        return 0;
    rgb[0] = rgb[1] = rgb[2] = 0.0;
    *alpha = 0.0;
    if (source == NULL || affine == NULL || source->pixels == NULL ||
        source->width == 0u || source->height == 0u ||
        (source->channels != 1u && source->channels != 3u &&
         source->channels != 4u))
        return 0;
    cx = (double)x + 0.5;
    cy = (double)y + 0.5;
    sx = affine->m00 * cx + affine->m01 * cy + affine->m02;
    sy = affine->m10 * cx + affine->m11 * cy + affine->m12;
    if (mode == QW_RASTER_SAMPLE_AREA) {
        if (affine->m01 == 0.0 && affine->m10 == 0.0)
            return sample_area_axis(source, sx, sy, affine->m00, affine->m11,
                                    rgb, alpha);
        return sample_area_general(source, affine, sx, sy, rgb, alpha);
    }
    if (mode == QW_RASTER_SAMPLE_BILINEAR) {
        if (outside == QW_RASTER_SAMPLE_TRANSPARENT &&
            (sx < 0.0 || sx >= (double)source->width || sy < 0.0 ||
             sy >= (double)source->height))
            return 0;
        if (outside == QW_RASTER_SAMPLE_CLAMP) {
            sx = sample_clamp(sx, 0.0, (double)source->width);
            sy = sample_clamp(sy, 0.0, (double)source->height);
        }
        sample_bilinear(source, sx, sy, rgb, alpha);
        return *alpha > 0.0;
    }
    if (mode == QW_RASTER_SAMPLE_NEAREST) {
        long i;
        long j;
        if (outside == QW_RASTER_SAMPLE_TRANSPARENT &&
            (sx < 0.0 || sx >= (double)source->width || sy < 0.0 ||
             sy >= (double)source->height))
            return 0;
        i = (long)floor(sx);
        j = (long)floor(sy);
        if (i < 0) i = 0;
        if (j < 0) j = 0;
        if (i >= (long)source->width) i = (long)source->width - 1;
        if (j >= (long)source->height) j = (long)source->height - 1;
        sample_read(source, (size_t)i, (size_t)j, rgb, alpha);
        return *alpha > 0.0;
    }
    return 0;
}
