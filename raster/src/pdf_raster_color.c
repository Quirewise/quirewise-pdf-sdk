/*
 * PDF raster colour: channel quantisation, luminance/saturation helpers and
 * the PDF blend-mode formulas.
 */

#include "quirewise/pdf_raster/pdf_raster.h"
#include "pdf_raster_private.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef QUIREWISE_PDF_USE_RASTER
#include "quirewise/raster/raster.h"
#endif

#ifdef QUIREWISE_PDF_USE_COLOR

#include "quirewise/color/color.h"

uint8_t qw_raster_channel(double value) {
    return qwc_channel_u8(value);
}

void qw_raster_blend_mode(int mode, const double backdrop[3],
                          const double source[3], double out[3]) {
    qwc_blend_rgb(mode, backdrop, source, out);
}

#else

uint8_t qw_raster_channel(double value) {
    double scaled = value * 255.0 + 0.5;
    if (scaled <= 0.0) return 0u;
    if (scaled >= 255.0) return 255u;
    return (uint8_t)scaled;
}

static double qw_raster_lum(const double c[3]) {
    return 0.3 * c[0] + 0.59 * c[1] + 0.11 * c[2];
}

static double qw_raster_sat(const double c[3]) {
    double max = c[0] > c[1] ? c[0] : c[1];
    double min = c[0] < c[1] ? c[0] : c[1];
    if (c[2] > max) max = c[2];
    if (c[2] < min) min = c[2];
    return max - min;
}

static void qw_raster_clip_color(double c[3]) {
    double l = qw_raster_lum(c);
    double n = c[0] < c[1] ? c[0] : c[1];
    double x = c[0] > c[1] ? c[0] : c[1];
    int i;
    if (c[2] < n) n = c[2];
    if (c[2] > x) x = c[2];
    if (n < 0.0) {
        for (i = 0; i < 3; ++i) {
            c[i] = l + ((c[i] - l) * l) / (l - n);
        }
    }
    if (x > 1.0) {
        for (i = 0; i < 3; ++i) {
            c[i] = l + ((c[i] - l) * (1.0 - l)) / (x - l);
        }
    }
}

static void qw_raster_set_lum(double c[3], double l) {
    double d = l - qw_raster_lum(c);
    int i;
    for (i = 0; i < 3; ++i) {
        c[i] += d;
    }
    qw_raster_clip_color(c);
}

static void qw_raster_set_sat(double c[3], double s) {
    double max = c[0];
    double min = c[0];
    double mid;
    int max_i = 0;
    int min_i = 0;
    int mid_i = 1;
    int i;
    for (i = 1; i < 3; ++i) {
        if (c[i] > max) {
            max = c[i];
            max_i = i;
        }
        if (c[i] < min) {
            min = c[i];
            min_i = i;
        }
    }
    for (i = 0; i < 3; ++i) {
        if (i != max_i && i != min_i) {
            mid_i = i;
        }
    }
    if (max > min) {
        mid = (c[mid_i] - min) * s / (max - min);
    } else {
        mid = 0.0;
    }
    c[max_i] = s;
    c[mid_i] = mid;
    c[min_i] = 0.0;
}

void qw_raster_blend_mode(int mode, const double backdrop[3],
                                 const double source[3], double out[3]) {
    int i;
    switch (mode) {
    case QW_PDF_BLEND_MULTIPLY:
        for (i = 0; i < 3; ++i) out[i] = backdrop[i] * source[i];
        return;
    case QW_PDF_BLEND_SCREEN:
        for (i = 0; i < 3; ++i) {
            out[i] = backdrop[i] + source[i] - backdrop[i] * source[i];
        }
        return;
    case QW_PDF_BLEND_OVERLAY:
        for (i = 0; i < 3; ++i) {
            out[i] = backdrop[i] <= 0.5
                         ? 2.0 * backdrop[i] * source[i]
                         : 1.0 - 2.0 * (1.0 - backdrop[i]) *
                                     (1.0 - source[i]);
        }
        return;
    case QW_PDF_BLEND_DARKEN:
        for (i = 0; i < 3; ++i) {
            out[i] = backdrop[i] < source[i] ? backdrop[i] : source[i];
        }
        return;
    case QW_PDF_BLEND_LIGHTEN:
        for (i = 0; i < 3; ++i) {
            out[i] = backdrop[i] > source[i] ? backdrop[i] : source[i];
        }
        return;
    case QW_PDF_BLEND_COLOR_DODGE:
        for (i = 0; i < 3; ++i) {
            if (backdrop[i] <= 0.0) {
                out[i] = 0.0;
            } else if (source[i] >= 1.0) {
                out[i] = 1.0;
            } else {
                double v = backdrop[i] / (1.0 - source[i]);
                out[i] = v > 1.0 ? 1.0 : v;
            }
        }
        return;
    case QW_PDF_BLEND_COLOR_BURN:
        for (i = 0; i < 3; ++i) {
            if (backdrop[i] >= 1.0) {
                out[i] = 1.0;
            } else if (source[i] <= 0.0) {
                out[i] = 0.0;
            } else {
                double v = 1.0 - (1.0 - backdrop[i]) / source[i];
                out[i] = v < 0.0 ? 0.0 : v;
            }
        }
        return;
    case QW_PDF_BLEND_HARD_LIGHT:
        for (i = 0; i < 3; ++i) {
            out[i] = source[i] <= 0.5
                         ? 2.0 * backdrop[i] * source[i]
                         : 1.0 - 2.0 * (1.0 - backdrop[i]) *
                                     (1.0 - source[i]);
        }
        return;
    case QW_PDF_BLEND_SOFT_LIGHT:
        for (i = 0; i < 3; ++i) {
            double b = backdrop[i];
            double s = source[i];
            if (s <= 0.5) {
                out[i] = b - (1.0 - 2.0 * s) * b * (1.0 - b);
            } else {
                double d = b <= 0.25
                               ? ((16.0 * b - 12.0) * b + 4.0) * b
                               : sqrt(b);
                out[i] = b + (2.0 * s - 1.0) * (d - b);
            }
        }
        return;
    case QW_PDF_BLEND_DIFFERENCE:
        for (i = 0; i < 3; ++i) {
            out[i] = fabs(backdrop[i] - source[i]);
        }
        return;
    case QW_PDF_BLEND_EXCLUSION:
        for (i = 0; i < 3; ++i) {
            out[i] = backdrop[i] + source[i] -
                     2.0 * backdrop[i] * source[i];
        }
        return;
    case QW_PDF_BLEND_HUE: {
        double tmp[3] = {source[0], source[1], source[2]};
        qw_raster_set_sat(tmp, qw_raster_sat(backdrop));
        qw_raster_set_lum(tmp, qw_raster_lum(backdrop));
        for (i = 0; i < 3; ++i) out[i] = tmp[i];
        return;
    }
    case QW_PDF_BLEND_SATURATION: {
        double tmp[3] = {backdrop[0], backdrop[1], backdrop[2]};
        qw_raster_set_sat(tmp, qw_raster_sat(source));
        qw_raster_set_lum(tmp, qw_raster_lum(backdrop));
        for (i = 0; i < 3; ++i) out[i] = tmp[i];
        return;
    }
    case QW_PDF_BLEND_COLOR: {
        double tmp[3] = {source[0], source[1], source[2]};
        qw_raster_set_lum(tmp, qw_raster_lum(backdrop));
        for (i = 0; i < 3; ++i) out[i] = tmp[i];
        return;
    }
    case QW_PDF_BLEND_LUMINOSITY: {
        double tmp[3] = {backdrop[0], backdrop[1], backdrop[2]};
        qw_raster_set_lum(tmp, qw_raster_lum(source));
        for (i = 0; i < 3; ++i) out[i] = tmp[i];
        return;
    }
    default:
        for (i = 0; i < 3; ++i) out[i] = source[i];
        return;
    }
}

#endif /* QUIREWISE_PDF_USE_COLOR */

void qw_raster_blend(RasterCtx *ctx, int x, int y, const double rgb[3],
                            int coverage) {
    size_t offset;
    int alpha;
    uint8_t *pixel;
    if (x < 0 || y < 0 || x >= ctx->width || y >= ctx->height ||
        coverage <= 0) {
        return;
    }
    offset = (size_t)y * (size_t)ctx->width + (size_t)x;
    if (ctx->mask != NULL && ctx->mask->bytes != NULL) {
        coverage = (coverage * (int)ctx->mask->bytes[offset] + 127) / 255;
        if (coverage <= 0) {
            return;
        }
    }
    if (ctx->clip != NULL) {
        int clip = ctx->clip[offset];
        if (clip == 0) {
            return;
        }
        coverage = (coverage * clip + 127) / 255;
    }
    alpha = coverage;
    pixel = ctx->pixels + offset * 4u;
#ifdef QUIREWISE_PDF_USE_RASTER
    if ((ctx->blend_mode == QW_PDF_BLEND_NORMAL ||
         ctx->blend_mode == QW_PDF_BLEND_UNKNOWN) &&
        qwr_blend_rgba8_inline(pixel, rgb, alpha)) {
        return;
    }
#endif
    pixel[3] = (uint8_t)(alpha + pixel[3] * (255 - alpha) / 255);
    if (ctx->blend_mode != QW_PDF_BLEND_NORMAL &&
        ctx->blend_mode != QW_PDF_BLEND_UNKNOWN) {
        double backdrop[3];
        double source[3];
        double blended[3];
        int c;
        backdrop[0] = (double)pixel[0] / 255.0;
        backdrop[1] = (double)pixel[1] / 255.0;
        backdrop[2] = (double)pixel[2] / 255.0;
        source[0] = rgb[0];
        source[1] = rgb[1];
        source[2] = rgb[2];
        qw_raster_blend_mode(ctx->blend_mode, backdrop, source, blended);
        for (c = 0; c < 3; ++c) {
            double value = (blended[c] * alpha +
                            backdrop[c] * (255 - alpha)) /
                           255.0;
            pixel[c] = qw_raster_channel(value);
        }
        return;
    }
    pixel[0] = (uint8_t)((qw_raster_channel(rgb[0]) * alpha +
                          pixel[0] * (255 - alpha)) /
                         255);
    pixel[1] = (uint8_t)((qw_raster_channel(rgb[1]) * alpha +
                          pixel[1] * (255 - alpha)) /
                         255);
    pixel[2] = (uint8_t)((qw_raster_channel(rgb[2]) * alpha +
                          pixel[2] * (255 - alpha)) /
                         255);
}
