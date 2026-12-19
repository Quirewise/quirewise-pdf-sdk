/* Filter in premultiplied space. A fully transparent source sample must
 * never tint its opaque neighbours, even when the soft mask differs in size. */
#include <math.h>
#include "pdf_raster_private.h"

static double mask_alpha(const QwPdfRenderImageEntry *e, double u, double v) {
    size_t w = e->mask_width, h = e->mask_height;
    if (!e->mask || !w || !h || w > e->mask_size / h) return 1.0;
    double x = fmin(w - 1, fmax(0, u * w - 0.5));
    double y = fmin(h - 1, fmax(0, v * h - 0.5));
    size_t i = (size_t)x, j = (size_t)y;
    size_t k = i + (i + 1 < w), l = j + (j + 1 < h);
    double a = x - i, b = y - j;
    return ((1 - b) * ((1 - a) * e->mask[j*w+i] + a * e->mask[j*w+k]) +
            b * ((1 - a) * e->mask[l*w+i] + a * e->mask[l*w+k])) / 255.0;
}

static void add_sample(const ImageFilter *f, size_t x, size_t y, double weight,
                       double sum[4]) {
    const QwPdfRenderImageEntry *e = f->entry;
    double rgb[3];
    if (weight <= 0.0) return;
    if (f->bits) {
        int ink = f->bits[y * f->stride + x / 8] & (0x80u >> (x & 7));
        rgb[0] = rgb[1] = rgb[2] = ink ? 0 : 1;
    } else {
        const uint8_t *p = f->samples + (y * f->width + x) * f->channels;
        if (f->rgba) weight *= p[3] / 255.0;
        if (f->channels == 4 && !f->rgba) {
            for (int c = 0; c < 3; ++c)
                rgb[c] = (1.0 - p[c] / 255.0) * (1.0 - p[3] / 255.0);
        } else {
            for (int c = 0; c < 3; ++c)
                rgb[c] = p[f->channels == 1 ? 0 : c] / 255.0;
        }
    }
    if (e->mask && e->mask_width == f->width && e->mask_height == f->height &&
        f->width <= e->mask_size / f->height)
        weight *= e->mask[y * f->width + x] / 255.0;
    for (int c = 0; c < 3; ++c) {
        if (e->has_decode) {
            const double *d = e->decode + (f->channels == 1 ? 0 : 2*c);
            rgb[c] = fmin(1, fmax(0, d[0] + (d[1] - d[0]) * rgb[c]));
        }
        sum[c] += weight * rgb[c];
    }
    sum[3] += weight;
}

/* Exact box filtering is inexpensive for rectangular footprints. Integrate
 * a matching mask at the source samples; this also preserves sharp boundaries
 * in greatly magnified low-resolution stencils. */
static double box_filter(const ImageFilter *f, double u, double v, double ru,
                         double rv, double rgb[3]) {
    double x0 = fmax(0, (u - ru) * f->width);
    double x1 = fmin(f->width, (u + ru) * f->width);
    double y0 = fmax(0, (v - rv) * f->height);
    double y1 = fmin(f->height, (v + rv) * f->height);
    double sum[4] = {0};
    for (size_t y = (size_t)y0; y < y1; ++y) {
        double h = fmin(y + 1.0, y1) - fmax(y, y0);
        for (size_t x = (size_t)x0; x < x1; ++x) {
            double w = fmin(x + 1.0, x1) - fmax(x, x0);
            add_sample(f, x, y, w * h, sum);
        }
    }
    if (sum[3] <= 0) return 0;
    for (int c = 0; c < 3; ++c) rgb[c] = sum[c] / sum[3];
    return sum[3] / (4.0 * ru * rv * f->width * f->height);
}

QW_PDF_RASTER_LOCAL double qw_filter_image(
    const ImageFilter *f, double u, double v, double rgb[3]) {
    double sum[4] = {0};
    double ru = 0.5 * (fabs(f->du_dx) + fabs(f->du_dy));
    double rv = 0.5 * (fabs(f->dv_dx) + fabs(f->dv_dy));
    int nx = f->nx, ny = f->ny;
    if (u + ru <= 0 || u - ru >= 1 || v + rv <= 0 || v - rv >= 1) return 0;
    if (((f->du_dx == 0 && f->dv_dy == 0) ||
         (f->du_dy == 0 && f->dv_dx == 0)) &&
        (!f->entry->mask || (f->entry->mask_width == f->width &&
                             f->entry->mask_height == f->height)))
        return box_filter(f, u, v, ru, rv, rgb);
    /* Subdivide boundary pixels as well, including centres outside the
     * parallelogram. Keep interior magnification to one bilinear sample. */
    if (u < ru || u > 1 - ru || v < rv || v > 1 - rv) {
        if (nx < 4) nx = 4;
        if (ny < 4) ny = 4;
    }
    for (int j = 0; j < ny; ++j) {
        double dy = (j + 0.5) / ny - 0.5;
        for (int i = 0; i < nx; ++i) {
            double dx = (i + 0.5) / nx - 0.5;
            double s = u + dx * f->du_dx + dy * f->du_dy;
            double t = v + dx * f->dv_dx + dy * f->dv_dy;
            if (!(s >= 0 && s < 1 && t >= 0 && t < 1)) continue;
            double x = fmin(f->width - 1, fmax(0, s * f->width - 0.5));
            double y = fmin(f->height - 1, fmax(0, t * f->height - 0.5));
            size_t x0 = (size_t)x, y0 = (size_t)y;
            size_t x1 = x0 + (x0 + 1 < f->width);
            size_t y1 = y0 + (y0 + 1 < f->height);
            double a = x - x0, b = y - y0;
            double w = 1.0;
            if (f->entry->mask && (f->entry->mask_width != f->width ||
                                   f->entry->mask_height != f->height))
                w = mask_alpha(f->entry, s, t);
            add_sample(f, x0, y0, w * (1-a) * (1-b), sum);
            add_sample(f, x1, y0, w * a * (1-b), sum);
            add_sample(f, x0, y1, w * (1-a) * b, sum);
            add_sample(f, x1, y1, w * a * b, sum);
        }
    }
    if (sum[3] > 0)
        for (int c = 0; c < 3; ++c) rgb[c] = sum[c] / sum[3];
    return sum[3] / (nx * ny);
}
