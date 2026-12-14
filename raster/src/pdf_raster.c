#include "quirewise/pdf_raster/pdf_raster.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/jbig2/jbig2.h"
#include "quirewise/jp2/jp2.h"
#include "quirewise/pdf/internal/pdf_internal.h"
#include "quirewise/jpeg/jpeg.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

#define QW_RASTER_MAX_SAVE 16
#define QW_RASTER_DEFAULT_PIXELS ((size_t)4096u * 4096u)

typedef struct RasterPoint {
    double x;
    double y;
    int move;
} RasterPoint;

typedef struct RasterMask {
    uint8_t *bytes;
    int references;
} RasterMask;

typedef struct RasterState {
    double fill[3];
    double stroke[3];
    double line_width;
    uint8_t *clip;
    int has_clip;
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    RasterMask *mask;
} RasterState;

typedef struct RasterCtx {
    int width;
    int height;
    uint8_t *pixels;
    double scale;
    double x0; /* crop box left */
    double y1; /* crop box top */
    double fill[3];
    double stroke[3];
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    double line_width;
    uint8_t *clip;
    RasterPoint *path;
    size_t path_count;
    size_t path_capacity;
    size_t subpath_start;
    int has_subpath;
    RasterState saves[QW_RASTER_MAX_SAVE];
    size_t save_depth;
    size_t applied;
    size_t skipped;
    const QwPdfViewDoc *doc;
    size_t page_index;
    RasterMask *mask;
    uint8_t *glyph_mask;
    uint8_t *text_clip;
    uint8_t *group_parent[8];
    uint8_t *group_buffers[8];
    uint8_t *group_backdrops[8];
    int group_knockout[8];
    double group_alpha[8];
    int group_blend[8];
    int group_isolated[8];
    size_t group_depth;
} RasterCtx;


static void qw_raster_mask_release(RasterCtx *ctx) {
    if (ctx->mask == NULL) return;
    if (--ctx->mask->references <= 0) {
        free(ctx->mask->bytes);
        free(ctx->mask);
    }
    ctx->mask = NULL;
}

/*
 * Releases every scratch buffer a render allocated. The pixel buffer is not
 * touched: the caller owns it on success and frees it on failure.
 *
 * This used to be open-coded at each exit, and the successful exit forgot
 * glyph_mask and text_clip, so every text page leaked one byte per output
 * pixel per render (both are width*height byte masks).
 */
static void qw_raster_ctx_release(RasterCtx *ctx) {
    size_t i;

    free(ctx->path);
    ctx->path = NULL;
    ctx->path_count = 0u;
    ctx->path_capacity = 0u;
    free(ctx->clip);
    ctx->clip = NULL;
    free(ctx->glyph_mask);
    ctx->glyph_mask = NULL;
    free(ctx->text_clip);
    ctx->text_clip = NULL;
    qw_raster_mask_release(ctx);
    /* Buffers of groups still open when the render ended early. */
    for (i = 0u; i < 8u; ++i) {
        free(ctx->group_buffers[i]);
        ctx->group_buffers[i] = NULL;
        free(ctx->group_backdrops[i]);
        ctx->group_backdrops[i] = NULL;
        ctx->group_parent[i] = NULL;
        ctx->group_knockout[i] = 0;
    }
    ctx->group_depth = 0u;
}

static uint8_t qw_raster_channel(double value) {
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
    double max = c[0] > c[1] ? c[0] : c[1];
    double min = c[0] < c[1] ? c[0] : c[1];
    double mid;
    int max_i = 0;
    int min_i = 0;
    int mid_i = 1;
    int i;
    if (c[2] > max) {
        max = c[2];
        max_i = 2;
    }
    if (c[2] < min) {
        min = c[2];
        min_i = 2;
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

static void qw_raster_blend_mode(int mode, const double backdrop[3],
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
            if (source[i] >= 1.0) {
                out[i] = 1.0;
            } else {
                double v = backdrop[i] / (1.0 - source[i]);
                out[i] = v > 1.0 ? 1.0 : v;
            }
        }
        return;
    case QW_PDF_BLEND_COLOR_BURN:
        for (i = 0; i < 3; ++i) {
            if (source[i] <= 0.0) {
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

static void qw_raster_blend(RasterCtx *ctx, int x, int y, const double rgb[3],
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
        coverage = coverage * (int)ctx->mask->bytes[offset] / 255;
        if (coverage <= 0) {
            return;
        }
    }
    if (ctx->clip != NULL) {
        int clip = ctx->clip[offset];
        if (clip == 0) {
            return;
        }
        if (coverage > clip) {
            coverage = clip;
        }
    }
    alpha = coverage;
    pixel = ctx->pixels + offset * 4u;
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

static int qw_raster_push(RasterCtx *ctx, double x, double y) {
    if (ctx->path_count == ctx->path_capacity) {
        size_t next = ctx->path_capacity == 0u ? 32u : ctx->path_capacity * 2u;
        RasterPoint *grown = (RasterPoint *)realloc(
            ctx->path, next * sizeof(RasterPoint));
        if (grown == NULL) {
            return 0;
        }
        ctx->path = grown;
        ctx->path_capacity = next;
    }
    ctx->path[ctx->path_count].x = x;
    ctx->path[ctx->path_count].y = y;
    ctx->path[ctx->path_count].move = ctx->path_count == ctx->subpath_start;
    ++ctx->path_count;
    return 1;
}

static void qw_raster_reset_path(RasterCtx *ctx) {
    ctx->path_count = 0u;
    ctx->has_subpath = 0;
    ctx->subpath_start = 0u;
}

static void qw_raster_point(const RasterCtx *ctx,
                            const QwPdfRenderMatrix *m, double x, double y,
                            double *out_x, double *out_y) {
    double ux = m->a * x + m->c * y + m->e;
    double uy = m->b * x + m->d * y + m->f;
    *out_x = (ux - ctx->x0) * ctx->scale;
    *out_y = (ctx->y1 - uy) * ctx->scale;
}

static void qw_raster_flatten_curve(RasterCtx *ctx, const QwPdfRenderMatrix *m,
                                    double x0, double y0, double x1, double y1,
                                    double x2, double y2, double x3, double y3,
                                    int depth) {
    double dx = x3 - x0;
    double dy = y3 - y0;
    double d1 = fabs((x1 - x3) * dy - (y1 - y3) * dx);
    double d2 = fabs((x2 - x3) * dy - (y2 - y3) * dx);
    double length = sqrt(dx * dx + dy * dy);
    if (depth >= 8 || (d1 + d2) <= 0.25 * (length + 1.0)) {
        (void)qw_raster_push(ctx, x3, y3);
        return;
    }
    {
        double x01 = (x0 + x1) / 2.0, y01 = (y0 + y1) / 2.0;
        double x12 = (x1 + x2) / 2.0, y12 = (y1 + y2) / 2.0;
        double x23 = (x2 + x3) / 2.0, y23 = (y2 + y3) / 2.0;
        double x012 = (x01 + x12) / 2.0, y012 = (y01 + y12) / 2.0;
        double x123 = (x12 + x23) / 2.0, y123 = (y12 + y23) / 2.0;
        double xm = (x012 + x123) / 2.0, ym = (y012 + y123) / 2.0;
        qw_raster_flatten_curve(ctx, m, x0, y0, x01, y01, x012, y012, xm, ym,
                                depth + 1);
        qw_raster_flatten_curve(ctx, m, xm, ym, x123, y123, x23, y23, x3, y3,
                                depth + 1);
    }
}

typedef struct RasterEdge {
    double x0, y0, x1, y1;
    int direction;
} RasterEdge;

typedef struct RasterCrossing {
    double x;
    int direction;
} RasterCrossing;

typedef struct RasterBounds {
    int left, top, right, bottom;
} RasterBounds;

static int qw_raster_edge_order(const void *a, const void *b) {
    double y = ((const RasterEdge *)a)->y0;
    double other = ((const RasterEdge *)b)->y0;
    return (y > other) - (y < other);
}

/* Glyphs integrate horizontal coverage at subpixel heights. Round only once
 * per pixel so adjacent filled intervals cannot introduce seams. */
#define QW_GLYPH_SAMPLES 16

static int qw_raster_mask_path(const RasterCtx *ctx, uint8_t *mask,
                               int rule, const QwPdfRenderMatrix *m,
                               RasterBounds *glyph) {
    int samples = glyph != NULL ? QW_GLYPH_SAMPLES : 1;
    size_t count = 0u, first = 0u, active = 0u, end = 0u, i;
    double left = ctx->width, right = 0.0, top = ctx->height, bottom = 0.0;
    double *coverage = NULL;
    RasterEdge *edges;
    RasterCrossing *crossings;
    RasterBounds bounds;
    int y;
    if (glyph != NULL) memset(glyph, 0, sizeof(*glyph));
    if (ctx->path_count < 2u) return 1;
    if (ctx->path_count > SIZE_MAX / sizeof(*edges)) return 0;
    edges = (RasterEdge *)malloc(ctx->path_count * sizeof(*edges));
    crossings = (RasterCrossing *)malloc(ctx->path_count * sizeof(*crossings));
    if (edges == NULL || crossings == NULL) goto fail;
    for (i = 0u; i < ctx->path_count; ++i) {
        size_t next = i + 1u;
        double ax, ay, bx, by;
        if (ctx->path[i].move) first = i;
        /* Each contour closes on itself, never on the next move-to. */
        if (next == ctx->path_count || ctx->path[next].move) next = first;
        qw_raster_point(ctx, m, ctx->path[i].x, ctx->path[i].y, &ax, &ay);
        qw_raster_point(ctx, m, ctx->path[next].x, ctx->path[next].y, &bx, &by);
        if (ay == by || !isfinite(ax) || !isfinite(ay) ||
            !isfinite(bx) || !isfinite(by)) continue;
        if (ay < by) {
            edges[count] = (RasterEdge){ax, ay, bx, by, 1};
        } else {
            edges[count] = (RasterEdge){bx, by, ax, ay, -1};
        }
        left = fmin(left, fmin(ax, bx));
        right = fmax(right, fmax(ax, bx));
        top = fmin(top, edges[count].y0);
        bottom = fmax(bottom, edges[count].y1);
        ++count;
    }
    bounds.left = (int)floor(fmax(0.0, left));
    bounds.right = (int)ceil(fmin(ctx->width, right));
    bounds.top = (int)floor(fmax(0.0, top));
    bounds.bottom = (int)ceil(fmin(ctx->height, bottom));
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom) goto done;
    if (glyph != NULL) {
        *glyph = bounds;
        coverage = (double *)malloc((size_t)(bounds.right - bounds.left) *
                                    sizeof(*coverage));
        if (coverage == NULL) goto fail;
    }
    /* Only revisit edges intersecting this scanline. In particular, curves
     * flattened into many short segments stay cheap at high sample counts. */
    qsort(edges, count, sizeof(*edges), qw_raster_edge_order);
    for (y = bounds.top; y < bounds.bottom; ++y) {
        uint8_t *row = mask + (size_t)y * ctx->width;
        int sub, x;
        if (coverage != NULL) {
            memset(coverage, 0, (size_t)(bounds.right - bounds.left) * sizeof(*coverage));
        }
        for (sub = 0; sub < samples; ++sub) {
            double scan = y + (sub + 0.5) / samples;
            size_t n = 0u;
            int winding = 0;
            while (end < count && edges[end].y0 <= scan) ++end;
            for (i = active; i < end; ++i) {
                const RasterEdge *edge = &edges[i];
                size_t j;
                double at;
                if (edge->y1 <= scan) {
                    /* The displaced edge has already contributed this line. */
                    edges[i] = edges[active++];
                    continue;
                }
                at = edge->x0 + (scan - edge->y0) * (edge->x1 - edge->x0) /
                                     (edge->y1 - edge->y0);
                j = n++;
                while (j > 0u && crossings[j - 1u].x > at) {
                    crossings[j] = crossings[j - 1u];
                    --j;
                }
                crossings[j] = (RasterCrossing){at, edge->direction};
            }
            for (i = 0u; i + 1u < n; ++i) {
                double lo, hi;
                winding += crossings[i].direction;
                if (rule == QW_PDF_FILL_RULE_EVEN_ODD ? winding % 2 == 0
                                                     : winding == 0) continue;
                lo = fmax(bounds.left, crossings[i].x);
                hi = fmin(bounds.right, crossings[i + 1u].x);
                if (!(lo < hi)) continue;
                if (coverage == NULL) {
                    int last = (int)floor(hi - 0.5);
                    for (x = (int)ceil(lo - 0.5); x <= last; ++x) row[x] = 255u;
                } else {
                    for (x = (int)lo; x < hi; ++x) {
                        coverage[x - bounds.left] += fmin(hi, x + 1.0) - fmax(lo, x);
                    }
                }
            }
        }
        if (coverage != NULL) {
            for (x = bounds.left; x < bounds.right; ++x) {
                row[x] = qw_raster_channel(coverage[x - bounds.left] / samples);
            }
        }
    }
done:
    free(coverage);
    free(edges);
    free(crossings);
    return 1;
fail:
    free(edges);
    free(crossings);
    return 0;
}

static void qw_raster_text_point(RasterCtx *ctx, const QwPdfRenderMatrix *tm,
                                 double scale, double origin_x, double fx,
                                 double fy) {
    double gx = fx * scale + origin_x;
    double gy = fy * scale;
    qw_raster_push(ctx, tm->a * gx + tm->c * gy + tm->e,
                   tm->b * gx + tm->d * gy + tm->f);
}

static void qw_raster_text_quad(RasterCtx *ctx, const QwPdfRenderMatrix *tm,
                                double scale, double origin_x, double cx,
                                double cy, double ex, double ey,
                                double *last_x, double *last_y) {
    double sx = *last_x;
    double sy = *last_y;
    int step;
    for (step = 1; step <= 8; ++step) {
        double u = (double)step / 8.0;
        double v = 1.0 - u;
        double x = v * v * sx + 2.0 * v * u * cx + u * u * ex;
        double y = v * v * sy + 2.0 * v * u * cy + u * u * ey;
        qw_raster_text_point(ctx, tm, scale, origin_x, x, y);
    }
    *last_x = ex;
    *last_y = ey;
}

static void qw_raster_text_contour(RasterCtx *ctx,
                                   const QwPdfGlyphOutline *outline,
                                   const QwPdfRenderMatrix *tm, double scale,
                                   double origin_x, size_t first, size_t last) {
    size_t start = first, end = last + 1u, i;
    int pending = 0;
    double px = 0.0, py = 0.0;
    double sx, sy, lx, ly;

    /* The point between consecutive off-curve controls is implicit, including
     * the last/first pair. An all-off-curve contour must visit every control. */
    if (outline->on_curve[first]) {
        sx = outline->x[first];
        sy = outline->y[first];
        ++start;
    } else if (outline->on_curve[last]) {
        sx = outline->x[last];
        sy = outline->y[last];
        --end;
    } else {
        sx = 0.5 * (outline->x[last] + outline->x[first]);
        sy = 0.5 * (outline->y[last] + outline->y[first]);
    }
    lx = sx;
    ly = sy;
    ctx->has_subpath = 1;
    ctx->subpath_start = ctx->path_count;
    qw_raster_text_point(ctx, tm, scale, origin_x, sx, sy);
    for (i = start; i < end; ++i) {
        double x = outline->x[i];
        double y = outline->y[i];
        if (outline->on_curve[i]) {
            if (pending) {
                qw_raster_text_quad(ctx, tm, scale, origin_x, px, py, x, y,
                                    &lx, &ly);
                pending = 0;
            } else {
                qw_raster_text_point(ctx, tm, scale, origin_x, x, y);
                lx = x;
                ly = y;
            }
        } else {
            if (pending) {
                double mx = 0.5 * (px + x);
                double my = 0.5 * (py + y);
                qw_raster_text_quad(ctx, tm, scale, origin_x, px, py, mx, my,
                                    &lx, &ly);
            }
            pending = 1;
            px = x;
            py = y;
        }
    }
    if (pending) {
        qw_raster_text_quad(ctx, tm, scale, origin_x, px, py, sx, sy, &lx,
                            &ly);
    }
}


static void qw_raster_text_clip_begin(RasterCtx *ctx) {
    if (ctx->text_clip != NULL) return;
    ctx->text_clip = (uint8_t *)calloc((size_t)ctx->width * ctx->height, 1u);
}

static void qw_raster_close_glyph_contour(RasterCtx *ctx) {
    if (ctx->path_count > ctx->subpath_start + 1u) {
        RasterPoint first = ctx->path[ctx->subpath_start];
        RasterPoint last = ctx->path[ctx->path_count - 1u];
        if (last.x != first.x || last.y != first.y) {
            (void)qw_raster_push(ctx, first.x, first.y);
        }
    }
}

/* Use one non-zero mask for painting and clipping. Overlapping strokes add
 * winding while an oppositely wound counter remains open. */
static void qw_raster_text_mask(RasterCtx *ctx, const QwPdfRenderOp *op,
                                const double *rgb, int clip) {
    RasterBounds bounds;
    int x, y;
    if (ctx->path_count < 2u) return;
    if (ctx->glyph_mask == NULL) {
        ctx->glyph_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (ctx->glyph_mask == NULL) return;
    }
    if (!qw_raster_mask_path(ctx, ctx->glyph_mask, QW_PDF_FILL_RULE_NONZERO,
                             &op->ctm, &bounds)) return;
    for (y = bounds.top; y < bounds.bottom; ++y) {
        for (x = bounds.left; x < bounds.right; ++x) {
            size_t at = (size_t)y * ctx->width + x;
            uint8_t coverage = ctx->glyph_mask[at];
            if (clip && ctx->text_clip != NULL && coverage > ctx->text_clip[at]) {
                ctx->text_clip[at] = coverage;
            }
            if (rgb != NULL && coverage != 0u) {
                qw_raster_blend(ctx, x, y, rgb, (int)(coverage * ctx->fill_alpha));
            }
        }
    }
}

static void qw_raster_text_clip_finish(RasterCtx *ctx) {
    size_t i;
    if (ctx->text_clip == NULL) {
        return;
    }
    if (ctx->clip == NULL) {
        ctx->clip = ctx->text_clip;
        ctx->text_clip = NULL;
        return;
    }
    for (i = 0u; i < (size_t)ctx->width * (size_t)ctx->height; ++i) {
        if (ctx->text_clip[i] < ctx->clip[i]) {
            ctx->clip[i] = ctx->text_clip[i];
        }
    }
    free(ctx->text_clip);
    ctx->text_clip = NULL;
}

static void qw_raster_stroke(RasterCtx *ctx, const QwPdfRenderOp *op);

static void qw_raster_text(RasterCtx *ctx, const QwPdfRenderOp *op,
                           const QwPdfDisplayList *list) {
    const QwPdfRenderTextEntry *entry;
    const QwPdfRenderFontEntry *font;
    double size = op->data.text.size;
    double origin_x = 0.0;
    double rgb[3];
    double stroke_rgb[3];
    int mode;
    int paint_fill;
    int paint_stroke;
    int want_clip;
    double saved_width;
    double saved_stroke[3];
    double font_matrix[6];
    uint32_t color;
    size_t g;

    if (op->data.text.text_index >= list->text_count) {
        return;
    }
    entry = &list->texts[op->data.text.text_index];
    if (entry->font_index >= list->font_count || entry->glyph_count == 0u ||
        (size_t)entry->glyph_offset + entry->glyph_count > list->glyph_count) {
        return;
    }
    font = &list->fonts[entry->font_index];
    if (font->is_cff) {
        size_t i;
        qw_pdf_cff_font_transform(font->data, font->size, font_matrix);
        for (i = 0; i < 6u; ++i) font_matrix[i] *= size;
    }
    mode = (int)entry->mode;
    paint_fill = mode == 0 || mode == 2 || mode == 4 || mode == 6;
    paint_stroke = mode == 1 || mode == 2 || mode == 5 || mode == 6;
    want_clip = mode >= 4;
    color = op->data.text.color;
    if (color == 0u) {
        rgb[0] = ctx->fill[0];
        rgb[1] = ctx->fill[1];
        rgb[2] = ctx->fill[2];
    } else {
        rgb[0] = (double)((color >> 16) & 0xFFu) / 255.0;
        rgb[1] = (double)((color >> 8) & 0xFFu) / 255.0;
        rgb[2] = (double)(color & 0xFFu) / 255.0;
    }
    stroke_rgb[0] = (double)((entry->stroke_color >> 16) & 0xFFu) / 255.0;
    stroke_rgb[1] = (double)((entry->stroke_color >> 8) & 0xFFu) / 255.0;
    stroke_rgb[2] = (double)(entry->stroke_color & 0xFFu) / 255.0;
    saved_width = ctx->line_width;
    memcpy(saved_stroke, ctx->stroke, sizeof(saved_stroke));
    if (want_clip) {
        qw_raster_text_clip_begin(ctx);
    }
    for (g = 0u; g < entry->glyph_count; ++g) {
        const QwPdfRenderGlyph *glyph =
            &list->glyphs[entry->glyph_offset + g];
        if (glyph->gid != 0u) {
            if (font->is_cff) {
                QwPdfCffGlyph outline;
                memset(&outline, 0, sizeof(outline));
                if (qw_pdf_cff_glyph_outline(font->data, font->size,
                                             glyph->gid, &outline)) {
                    size_t contour;
                    size_t first = 0u;
                    for (contour = 0u; contour < outline.contour_count;
                         ++contour) {
                        size_t last = outline.contour_end[contour];
                        size_t i;
                        if (last >= outline.count) break;
                        ctx->has_subpath = 1;
                        ctx->subpath_start = ctx->path_count;
                        for (i = first; i <= last; ++i) {
                            double x = outline.x[i], y = outline.y[i];
                            qw_raster_text_point(
                                ctx, &op->data.text.matrix, 1.0, origin_x,
                                x * font_matrix[0] + y * font_matrix[2] + font_matrix[4],
                                x * font_matrix[1] + y * font_matrix[3] + font_matrix[5]);
                        }
                        if (paint_stroke) qw_raster_close_glyph_contour(ctx);
                        first = last + 1u;
                    }
                }
                qw_pdf_cff_glyph_free(&outline);
            } else if (qw_pdf_type1_probe(font->data, font->size)) {
                /* Type 1 charstrings are already flattened to polylines in
                 * 1/1000 em units, so only the text scale applies. */
                QwPdfType1Glyph outline;
                memset(&outline, 0, sizeof(outline));
                if (qw_pdf_type1_glyph_outline(font->data, font->size,
                                               glyph->gid, &outline)) {
                    size_t contour;
                    size_t first = 0u;
                    double scale = size / 1000.0;
                    for (contour = 0u; contour < outline.contour_count;
                         ++contour) {
                        size_t last = outline.contour_end[contour];
                        size_t i;
                        if (last >= outline.count) break;
                        ctx->has_subpath = 1;
                        ctx->subpath_start = ctx->path_count;
                        for (i = first; i <= last; ++i) {
                            qw_raster_text_point(
                                ctx, &op->data.text.matrix, 1.0, origin_x,
                                (double)outline.x[i] * scale,
                                (double)outline.y[i] * scale);
                        }
                        if (paint_stroke) qw_raster_close_glyph_contour(ctx);
                        first = last + 1u;
                    }
                }
                qw_pdf_type1_glyph_free(&outline);
            } else {
                QwPdfGlyphOutline outline;
                double scale = font->units_per_em != 0u
                                   ? size / (double)font->units_per_em
                                   : 1.0;
                memset(&outline, 0, sizeof(outline));
                if (qw_pdf_glyph_outline(font->data, font->size, glyph->gid,
                                         &outline)) {
                    size_t contour;
                    size_t first = 0u;
                    for (contour = 0u; contour < outline.contour_count;
                         ++contour) {
                        size_t last = outline.contour_end[contour];
                        if (last >= outline.count) break;
                        qw_raster_text_contour(ctx, &outline,
                                               &op->data.text.matrix, scale,
                                               origin_x, first, last);
                        if (paint_stroke) qw_raster_close_glyph_contour(ctx);
                        first = last + 1u;
                    }
                }
                qw_pdf_glyph_outline_free(&outline);
            }
            if (want_clip || paint_fill) {
                qw_raster_text_mask(ctx, op, paint_fill ? rgb : NULL, want_clip);
            }
            if (paint_stroke) {
                ctx->line_width = entry->stroke_width;
                memcpy(ctx->stroke, stroke_rgb, sizeof(stroke_rgb));
                qw_raster_stroke(ctx, op);
                ctx->line_width = saved_width;
            }
            qw_raster_reset_path(ctx);
        }
        origin_x += (double)glyph->advance / 1000.0 * size;
        origin_x += op->data.text.char_spacing;
        if (op->data.text.word_spacing != 0.0 &&
            entry->raw_length == entry->glyph_count &&
            entry->raw_offset <= list->strings_size &&
            entry->raw_length <= list->strings_size - entry->raw_offset &&
            list->strings[entry->raw_offset + g] == ' ') {
            origin_x += op->data.text.word_spacing;
        }
    }
    memcpy(ctx->stroke, saved_stroke, sizeof(saved_stroke));
    if (want_clip && !op->data.text.defer_clip) {
        qw_raster_text_clip_finish(ctx);
    }
}

static void qw_raster_fill(RasterCtx *ctx, const QwPdfRenderOp *op,
                           int rule) {
    uint8_t *mask = (uint8_t *)calloc((size_t)ctx->width * (size_t)ctx->height,
                                      1u);
    int x;
    int y;
    if (mask == NULL) {
        return;
    }
    if (!qw_raster_mask_path(ctx, mask, rule, &op->ctm, NULL)) {
        free(mask);
        return;
    }
    for (y = 0; y < ctx->height; ++y) {
        for (x = 0; x < ctx->width; ++x) {
            if (mask[(size_t)y * (size_t)ctx->width + (size_t)x] != 0u) {
                qw_raster_blend(ctx, x, y, ctx->fill,
                                (int)(255.0 * ctx->fill_alpha));
            }
        }
    }
    free(mask);
}

static void qw_raster_clip(RasterCtx *ctx, const QwPdfRenderOp *op, int rule) {
    uint8_t *mask = (uint8_t *)calloc((size_t)ctx->width * (size_t)ctx->height,
                                      1u);
    size_t i;
    if (mask == NULL) {
        return;
    }
    if (!qw_raster_mask_path(ctx, mask, rule, &op->ctm, NULL)) {
        free(mask);
        return;
    }
    if (ctx->clip == NULL) {
        ctx->clip = (uint8_t *)malloc((size_t)ctx->width * (size_t)ctx->height);
        if (ctx->clip == NULL) {
            free(mask);
            return;
        }
        memset(ctx->clip, 255, (size_t)ctx->width * (size_t)ctx->height);
    }
    for (i = 0u; i < (size_t)ctx->width * (size_t)ctx->height; ++i) {
        if (mask[i] == 0u && ctx->clip[i] != 0u) {
            ctx->clip[i] = 0u;
        }
    }
    free(mask);
}


/* Integrate ink over a reduced scan pixel. JBIG2 stores 1 for ink, whereas
 * the subsequent PDF DeviceGray Decode mapping expects 0 for black. */
static double qw_raster_bilevel_gray(const uint8_t *bits, size_t stride,
                                     size_t width, size_t height,
                                     double x, double y, double dx, double dy) {
    double x0 = fmax(0.0, x - dx * 0.5);
    double y0 = fmax(0.0, y - dy * 0.5);
    double x1 = fmin((double)width, x + dx * 0.5);
    double y1 = fmin((double)height, y + dy * 0.5);
    double ink = 0.0;
    size_t row;
    for (row = (size_t)y0; row < y1; ++row) {
        const uint8_t *line = bits + row * stride;
        double weight = fmin(y1, row + 1.0) - fmax(y0, (double)row);
        size_t col;
        for (col = (size_t)x0; col < x1; ++col) {
            if (line[col >> 3] & (0x80u >> (col & 7u))) {
                ink += weight * (fmin(x1, col + 1.0) - fmax(x0, (double)col));
            }
        }
    }
    return 1.0 - ink / ((x1 - x0) * (y1 - y0));
}

static void qw_raster_image(RasterCtx *ctx, const QwPdfRenderOp *op,
                            const QwPdfDisplayList *list) {
    const QwPdfRenderImageEntry *entry;
    const uint8_t *samples;
    size_t sample_width;
    size_t sample_height;
    size_t components;
    uint8_t *decoded_pixels = NULL;
    uint8_t *bilevel = NULL;
    size_t stride = 0u;
    double box_width = 0.0, box_height = 0.0;
    QwPageImage jp2_image;
    int has_jp2 = 0;
    int rgba_samples = 0;
    int decoded = 0;
    uint32_t index = op->data.image.image_index;
    double width;
    double height;
    double ax;
    double ay;
    double bx;
    double by;
    double det;
    double min_x;
    double max_x;
    double min_y;
    double max_y;
    int left;
    int right;
    int top;
    int bottom;
    int x;
    int y;

    if (index >= list->image_count) {
        return;
    }
    entry = &list->images[index];
    if (entry->data == NULL || entry->media_type == NULL ||
        entry->width == 0u || entry->height == 0u) {
        return;
    }
    samples = entry->data;
    sample_width = entry->width;
    sample_height = entry->height;
    components = (size_t)entry->color_components;
    if (strcmp(entry->media_type, "image/jpeg") == 0) {
        uint32_t jpeg_width = 0u;
        uint32_t jpeg_height = 0u;
        if (qwjpeg_decode_rgb8(entry->data, entry->size, &decoded_pixels,
                               &jpeg_width, &jpeg_height) != QW_STATUS_OK) {
            ++ctx->skipped;
            return;
        }
        samples = decoded_pixels;
        sample_width = jpeg_width;
        sample_height = jpeg_height;
        components = 3u;
        decoded = 1;
    } else if (strcmp(entry->media_type, "image/jp2") == 0) {
        memset(&jp2_image, 0, sizeof(jp2_image));
        if (qwjp2_decode(entry->data, entry->size, &jp2_image) !=
            QW_STATUS_OK) {
            ++ctx->skipped;
            return;
        }
        if (jp2_image.kind == QW_PAGE_IMAGE_RGBA32) {
            components = 4u;
            rgba_samples = 1;
        } else if (jp2_image.kind == QW_PAGE_IMAGE_RGB24) {
            components = 3u;
        } else if (jp2_image.kind == QW_PAGE_IMAGE_GRAY8) {
            components = 1u;
        } else {
            qwjp2_free(&jp2_image);
            return;
        }
        samples = jp2_image.data;
        sample_width = jp2_image.width;
        sample_height = jp2_image.height;
        has_jp2 = 1;
    } else if (strcmp(entry->media_type, "image/jbig2") == 0) {
        if (sample_width > 262144u || sample_height > 262144u ||
            sample_width > (size_t)268435456u / sample_height) {
            ++ctx->skipped;
            return;
        }
        stride = qwjbig2_row_bytes(entry->width);
        components = 1u;
    } else if (strcmp(entry->media_type, "application/octet-stream") == 0) {
        if (entry->bits_per_component != 8 ||
            (components != 1u && components != 3u && components != 4u) ||
            entry->size < sample_width * sample_height * components) {
            return;
        }
    } else {
        return;
    }
    width = op->data.image.width;
    height = op->data.image.height;
    if (width == 0.0 || height == 0.0) {
        if (decoded == 1) qwjpeg_free(decoded_pixels);
        if (has_jp2) qwjp2_free(&jp2_image);
        return;
    }
    ax = ctx->scale * op->ctm.a * width;
    ay = -ctx->scale * op->ctm.b * width;
    bx = ctx->scale * op->ctm.c * height;
    by = -ctx->scale * op->ctm.d * height;
    det = ax * by - ay * bx;
    if (fabs(det) < 1e-9) {
        if (decoded == 1) qwjpeg_free(decoded_pixels);
        if (has_jp2) qwjp2_free(&jp2_image);
        return;
    }
    if (stride != 0u) {
        size_t capacity = stride * sample_height;
        bilevel = (uint8_t *)malloc(capacity);
        if (bilevel == NULL ||
            qwjbig2_decode(entry->data, entry->size, entry->width, entry->height,
                           bilevel, capacity, NULL, NULL) != QW_STATUS_OK) {
            free(bilevel);
            ++ctx->skipped;
            return;
        }
    }
    {
        double ex = ctx->scale * (op->ctm.a * op->data.image.x +
                                  op->ctm.c * op->data.image.y + op->ctm.e -
                                  ctx->x0);
        double ey = -ctx->scale * (op->ctm.b * op->data.image.x +
                                   op->ctm.d * op->data.image.y + op->ctm.f -
                                   ctx->y1);
        if (bilevel != NULL && ((ay == 0.0 && bx == 0.0) ||
                                (ax == 0.0 && by == 0.0))) {
            /* Fit reduced scans to their device-pixel bounds before filtering.
             * Otherwise a fractional final row or column can lose its ink.
             * Snap the full placement, independent of the viewport clip. */
            if (fabs(ax) >= 1.0 && fabs(by) >= 1.0 &&
                fabs(ax) < sample_width && fabs(by) < sample_height) {
                double x1 = ex + ax, y1 = ey + by;
                ex = ax > 0.0 ? floor(ex + 0.001) : ceil(ex - 0.001);
                ey = by > 0.0 ? floor(ey + 0.001) : ceil(ey - 0.001);
                ax = (ax > 0.0 ? ceil(x1 - 0.001) : floor(x1 + 0.001)) - ex;
                by = (by > 0.0 ? ceil(y1 - 0.001) : floor(y1 + 0.001)) - ey;
                det = ax * by;
            }
            box_width = sample_width / fabs(ax + ay);
            box_height = sample_height / fabs(bx + by);
        }
        min_x = ex;
        max_x = ex;
        min_y = ey;
        max_y = ey;
        {
            double corners[4][2] = {
                {ex + ax, ey + ay},
                {ex + bx, ey + by},
                {ex + ax + bx, ey + ay + by},
            };
            size_t c;
            for (c = 0u; c < 3u; ++c) {
                if (corners[c][0] < min_x) min_x = corners[c][0];
                if (corners[c][0] > max_x) max_x = corners[c][0];
                if (corners[c][1] < min_y) min_y = corners[c][1];
                if (corners[c][1] > max_y) max_y = corners[c][1];
            }
        }
        left = (int)floor(min_x);
        right = (int)ceil(max_x);
        top = (int)floor(min_y);
        bottom = (int)ceil(max_y);
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right > ctx->width) right = ctx->width;
        if (bottom > ctx->height) bottom = ctx->height;
        /* Common scan: axis-aligned opaque JPEG with no compositing.
         * Use the same inverse transform and pixel centers as the general
         * path, but compute horizontal sample offsets only once. */
        if (decoded == 1 && ax > 0.0 && by < 0.0 && bx == 0.0 && ay == 0.0 &&
            ctx->fill_alpha == 1.0 && !ctx->clip && !ctx->mask &&
            !entry->mask && !entry->has_decode &&
            ctx->blend_mode == QW_PDF_BLEND_NORMAL &&
            right > left && bottom > top) {
            size_t *columns = malloc((size_t)(right - left) * sizeof(*columns));
            if (columns != NULL) {
                for (x = left; x < right; ++x) {
                    double s = by * ((double)x + 0.5 - ex) / det;
                    columns[x - left] = s < 0.0 || s >= 1.0
                        ? (size_t)-1 : (size_t)(s * (double)sample_width) * 3u;
                }
                for (y = top; y < bottom; ++y) {
                    double t = ax * ((double)y + 0.5 - ey) / det;
                    const uint8_t *src;
                    uint8_t *dst;
                    if (t < 0.0 || t >= 1.0) continue;
                    src = samples + (sample_height - 1u - (size_t)(t * (double)sample_height))
                                      * sample_width * 3u;
                    dst = ctx->pixels + ((size_t)y * (size_t)ctx->width + (size_t)left) * 4u;
                    for (x = left; x < right; ++x, dst += 4) {
                        size_t col = columns[x - left];
                        if (col == (size_t)-1) continue;
                        memcpy(dst, src + col, 3u);
                        dst[3] = 255u;
                    }
                }
                free(columns);
                qwjpeg_free(decoded_pixels);
                return;
            }
        }
        for (y = top; y < bottom; ++y) {
            for (x = left; x < right; ++x) {
                double dx = (double)x + 0.5 - ex;
                double dy = (double)y + 0.5 - ey;
                double s = (by * dx - bx * dy) / det;
                double t = (-ay * dx + ax * dy) / det;
                size_t column;
                size_t row;
                size_t offset;
                const uint8_t *sample;
                double rgb[3];
                if (s < 0.0 || s >= 1.0 || t < 0.0 || t >= 1.0) {
                    continue;
                }
                column = (size_t)(s * (double)sample_width);
                row = (size_t)(t * (double)sample_height);
                if (column >= sample_width) column = sample_width - 1u;
                if (row >= sample_height) row = sample_height - 1u;
                /* All PDF images store the top scanline first. The inverse
                 * CTM already accounts for reflection on either axis. */
                row = sample_height - 1u - row;
                offset = (row * sample_width + column) * components;
                sample = bilevel != NULL ? NULL : samples + offset;
                if (bilevel != NULL) {
                    if (box_width > 1.0 || box_height > 1.0) {
                        rgb[0] = qw_raster_bilevel_gray(
                            bilevel, stride, sample_width, sample_height,
                            s * sample_width, (1.0 - t) * sample_height,
                            box_width, box_height);
                    } else {
                        rgb[0] = (bilevel[row * stride + (column >> 3)] &
                                  (0x80u >> (column & 7u))) ? 0.0 : 1.0;
                    }
                    rgb[1] = rgb[2] = rgb[0];
                } else if (components == 1u) {
                    rgb[0] = (double)sample[0] / 255.0;
                    rgb[1] = rgb[0];
                    rgb[2] = rgb[0];
                } else if (components == 3u || rgba_samples) {
                    rgb[0] = (double)sample[0] / 255.0;
                    rgb[1] = (double)sample[1] / 255.0;
                    rgb[2] = (double)sample[2] / 255.0;
                } else {
                    double c = (double)sample[0] / 255.0;
                    double m = (double)sample[1] / 255.0;
                    double yy = (double)sample[2] / 255.0;
                    double k = (double)sample[3] / 255.0;
                    rgb[0] = (1.0 - c) * (1.0 - k);
                    rgb[1] = (1.0 - m) * (1.0 - k);
                    rgb[2] = (1.0 - yy) * (1.0 - k);
                }
                if (entry->has_decode) {
                    size_t channel;
                    for (channel = 0u; channel < 3u; ++channel) {
                        size_t pair = components == 1u ? 0u : channel * 2u;
                        double low = entry->decode[pair];
                        double high = entry->decode[pair + 1u];
                        double value = low + (high - low) * rgb[channel];
                        if (value < 0.0) value = 0.0;
                        if (value > 1.0) value = 1.0;
                        rgb[channel] = value;
                    }
                }
                {
                    int coverage = (int)(255.0 * ctx->fill_alpha);
                    if (rgba_samples) {
                        coverage = coverage * (int)sample[3] / 255;
                    }
                    if (entry->mask != NULL && entry->mask_width > 0u &&
                        entry->mask_height > 0u) {
                        size_t mask_column = (size_t)(
                            s * (double)entry->mask_width);
                        size_t mask_row = (size_t)(
                            t * (double)entry->mask_height);
                        if (mask_column >= entry->mask_width) {
                            mask_column = entry->mask_width - 1u;
                        }
                        if (mask_row >= entry->mask_height) {
                            mask_row = entry->mask_height - 1u;
                        }
                        mask_row = entry->mask_height - 1u - mask_row;
                        coverage = coverage *
                                   (int)entry->mask[mask_row *
                                                        entry->mask_width +
                                                    mask_column] /
                                   255;
                    }
                    qw_raster_blend(ctx, x, y, rgb, coverage);
                }
            }
        }
    }
    free(bilevel);
    if (decoded == 1) {
        qwjpeg_free(decoded_pixels);
    }
    if (has_jp2) {
        qwjp2_free(&jp2_image);
    }
}


static void qw_raster_ramp_color(const QwPdfDisplayList *list,
                                 uint32_t ramp_index, double t,
                                 double rgb[3]) {
    if (ramp_index < list->ramp_count) {
        const QwPdfRenderRamp *ramp = &list->ramps[ramp_index];
        size_t stop = 0u;
        while (stop + 1u < ramp->stop_count) {
            const QwPdfRenderStop *a = &list->stops[ramp->first_stop + stop];
            const QwPdfRenderStop *b =
                &list->stops[ramp->first_stop + stop + 1u];
            if (t <= b->t) {
                double span = b->t - a->t;
                double k = span > 0.0 ? (t - a->t) / span : 0.0;
                rgb[0] = a->r + (b->r - a->r) * k;
                rgb[1] = a->g + (b->g - a->g) * k;
                rgb[2] = a->b + (b->b - a->b) * k;
                return;
            }
            ++stop;
        }
        {
            const QwPdfRenderStop *last =
                &list->stops[ramp->first_stop + ramp->stop_count - 1u];
            rgb[0] = last->r;
            rgb[1] = last->g;
            rgb[2] = last->b;
        }
    }
}

static void qw_raster_axial(RasterCtx *ctx, const QwPdfRenderOp *op,
                            const QwPdfDisplayList *list) {
    const QwPdfRenderOp *s = op;
    double x0, y0, x1, y1;
    double dx, dy, len2;
    int x;
    int y;
    size_t i;

    qw_raster_point(ctx, &op->ctm, s->data.shading.x0, s->data.shading.y0,
                    &x0, &y0);
    qw_raster_point(ctx, &op->ctm, s->data.shading.x1, s->data.shading.y1,
                    &x1, &y1);
    dx = x1 - x0;
    dy = y1 - y0;
    len2 = dx * dx + dy * dy;
    if (len2 <= 0.0) {
        return;
    }
    for (y = 0; y < ctx->height; ++y) {
        for (x = 0; x < ctx->width; ++x) {
            double t = ((x + 0.5 - x0) * dx + (y + 0.5 - y0) * dy) / len2;
            double rgb[3];
            if (ctx->clip != NULL &&
                ctx->clip[(size_t)y * (size_t)ctx->width + (size_t)x] == 0u) {
                continue;
            }
            if (t < 0.0) {
                if (!s->data.shading.extend0) continue;
                t = 0.0;
            }
            if (t > 1.0) {
                if (!s->data.shading.extend1) continue;
                t = 1.0;
            }
            if (s->data.shading.ramp_index < list->ramp_count) {
                qw_raster_ramp_color(list, s->data.shading.ramp_index, t, rgb);
            } else {
                rgb[0] = s->data.shading.r0 + (s->data.shading.r1 - s->data.shading.r0) * t;
                rgb[1] = s->data.shading.g0 + (s->data.shading.g1 - s->data.shading.g0) * t;
                rgb[2] = s->data.shading.b0 + (s->data.shading.b1 - s->data.shading.b0) * t;
            }
            qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
        }
    }
    (void)i;
}



static void qw_raster_stroke(RasterCtx *ctx, const QwPdfRenderOp *op) {
    double scale_x;
    double half_width;
    double min_x, max_x, min_y, max_y;
    size_t i;

    if (ctx->path_count < 2u) {
        return;
    }
    scale_x = sqrt(fabs(op->ctm.a * op->ctm.d - op->ctm.b * op->ctm.c));
    half_width = 0.5 * ctx->line_width * ctx->scale * scale_x;
    if (half_width < 0.5) {
        half_width = 0.5;
    }
    for (i = 0u; i + 1u < ctx->path_count; ++i) {
        double ax, ay, bx, by;
        double dx, dy;
        double length2;
        int left, right, top, bottom;
        int x, y;

        if (ctx->path[i + 1u].move) continue;
        qw_raster_point(ctx, &op->ctm, ctx->path[i].x, ctx->path[i].y, &ax,
                        &ay);
        qw_raster_point(ctx, &op->ctm, ctx->path[i + 1u].x,
                        ctx->path[i + 1u].y, &bx, &by);
        dx = bx - ax;
        dy = by - ay;
        length2 = dx * dx + dy * dy;
        min_x = fmin(ax, bx) - half_width - 1.0;
        max_x = fmax(ax, bx) + half_width + 1.0;
        min_y = fmin(ay, by) - half_width - 1.0;
        max_y = fmax(ay, by) + half_width + 1.0;
        left = (int)floor(min_x);
        right = (int)ceil(max_x);
        top = (int)floor(min_y);
        bottom = (int)ceil(max_y);
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right > ctx->width) right = ctx->width;
        if (bottom > ctx->height) bottom = ctx->height;
        for (y = top; y < bottom; ++y) {
            for (x = left; x < right; ++x) {
                double px = x + 0.5;
                double py = y + 0.5;
                double t = 0.0;
                double cx;
                double cy;
                double distance;
                if (length2 > 0.0) {
                    t = ((px - ax) * dx + (py - ay) * dy) / length2;
                    if (t < 0.0) t = 0.0;
                    if (t > 1.0) t = 1.0;
                }
                cx = ax + t * dx;
                cy = ay + t * dy;
                distance = sqrt((px - cx) * (px - cx) +
                                (py - cy) * (py - cy));
                if (distance <= half_width) {
                    qw_raster_blend(ctx, x, y, ctx->stroke,
                                    (int)(255.0 * ctx->stroke_alpha));
                }
            }
        }
    }
}

static void qw_raster_radial(RasterCtx *ctx, const QwPdfRenderOp *op,
                             const QwPdfDisplayList *list) {
    double cx0, cy0, cx1, cy1;
    double radius_scale;
    double r0, r1;
    double dx, dy;
    double quadratic_a, quadratic_b, quadratic_c;
    int left, right, top, bottom;
    int x, y;
    int has_ramp = op->data.shading_radial.ramp_index < list->ramp_count;

    qw_raster_point(ctx, &op->ctm, op->data.shading_radial.x0,
                    op->data.shading_radial.y0, &cx0, &cy0);
    qw_raster_point(ctx, &op->ctm, op->data.shading_radial.x1,
                    op->data.shading_radial.y1, &cx1, &cy1);
    radius_scale = ctx->scale * sqrt(fabs(op->ctm.a * op->ctm.d -
                                          op->ctm.b * op->ctm.c));
    r0 = op->data.shading_radial.radius0 * radius_scale;
    r1 = op->data.shading_radial.radius1 * radius_scale;
    dx = cx1 - cx0;
    dy = cy1 - cy0;
    quadratic_a = dx * dx + dy * dy - (r1 - r0) * (r1 - r0);
    left = (int)floor(fmin(cx0 - r0, cx1 - r1));
    right = (int)ceil(fmax(cx0 + r0, cx1 + r1));
    top = (int)floor(fmin(cy0 - r0, cy1 - r1));
    bottom = (int)ceil(fmax(cy0 + r0, cy1 + r1));
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > ctx->width) right = ctx->width;
    if (bottom > ctx->height) bottom = ctx->height;
    for (y = top; y < bottom; ++y) {
        for (x = left; x < right; ++x) {
            double px = x + 0.5 - cx0;
            double py = y + 0.5 - cy0;
            double t;
            double rgb[3];
            quadratic_b = -2.0 * (px * dx + py * dy + r0 * (r1 - r0));
            quadratic_c = px * px + py * py - r0 * r0;
            if (fabs(quadratic_a) < 1e-9) {
                t = fabs(quadratic_b) > 1e-9 ? -quadratic_c / quadratic_b
                                             : -1.0;
            } else {
                double disc = quadratic_b * quadratic_b -
                              4.0 * quadratic_a * quadratic_c;
                double sqrt_disc;
                if (disc < 0.0) {
                    continue;
                }
                sqrt_disc = sqrt(disc);
                t = (-quadratic_b - sqrt_disc) / (2.0 * quadratic_a);
                if (t < 0.0 || t > 1.0) {
                    double t2 = (-quadratic_b + sqrt_disc) /
                                (2.0 * quadratic_a);
                    if (t2 >= 0.0 && t2 <= 1.0) {
                        t = t2;
                    }
                }
            }
            if (t < 0.0) {
                if (!op->data.shading_radial.extend0) continue;
                t = 0.0;
            }
            if (t > 1.0) {
                if (!op->data.shading_radial.extend1) continue;
                t = 1.0;
            }
            if (ctx->clip != NULL &&
                ctx->clip[(size_t)y * (size_t)ctx->width + (size_t)x] == 0u) {
                continue;
            }
            if (has_ramp) {
                qw_raster_ramp_color(list, op->data.shading_radial.ramp_index,
                                     t, rgb);
            } else {
                rgb[0] = op->data.shading_radial.r0 +
                         (op->data.shading_radial.r1 -
                          op->data.shading_radial.r0) * t;
                rgb[1] = op->data.shading_radial.g0 +
                         (op->data.shading_radial.g1 -
                          op->data.shading_radial.g0) * t;
                rgb[2] = op->data.shading_radial.b0 +
                         (op->data.shading_radial.b1 -
                          op->data.shading_radial.b0) * t;
            }
            qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
        }
    }
}

typedef struct RasterMeshPoint {
    double x;
    double y;
    double r;
    double g;
    double b;
} RasterMeshPoint;

static void qw_raster_mesh(RasterCtx *ctx, const QwPdfRenderOp *op,
                           const QwPdfDisplayList *list) {
    uint32_t first = op->data.mesh.first_triangle;
    uint32_t count = op->data.mesh.triangle_count;
    uint32_t first_vertex = op->data.mesh.first_vertex;
    uint32_t i;

    for (i = 0u; i < count; ++i) {
        const QwPdfRenderMeshTriangle *triangle =
            &list->mesh_triangles[first + i];
        RasterMeshPoint p[3];
        uint32_t k;
        double min_x, max_x, min_y, max_y;
        double area;
        int left, right, top, bottom;
        int x, y;

        if (triangle->v0 >= list->mesh_vertex_count ||
            triangle->v1 >= list->mesh_vertex_count ||
            triangle->v2 >= list->mesh_vertex_count) {
            continue;
        }
        for (k = 0u; k < 3u; ++k) {
            const QwPdfRenderMeshVertex *v =
                &list->mesh_vertices[first_vertex +
                                     (k == 0u ? triangle->v0
                                              : (k == 1u ? triangle->v1
                                                         : triangle->v2))];
            qw_raster_point(ctx, &op->ctm, v->x, v->y, &p[k].x, &p[k].y);
            p[k].r = v->r;
            p[k].g = v->g;
            p[k].b = v->b;
        }
        area = (p[1].x - p[0].x) * (p[2].y - p[0].y) -
               (p[2].x - p[0].x) * (p[1].y - p[0].y);
        if (fabs(area) < 1e-9) {
            continue;
        }
        min_x = fmin(p[0].x, fmin(p[1].x, p[2].x));
        max_x = fmax(p[0].x, fmax(p[1].x, p[2].x));
        min_y = fmin(p[0].y, fmin(p[1].y, p[2].y));
        max_y = fmax(p[0].y, fmax(p[1].y, p[2].y));
        left = (int)floor(min_x);
        right = (int)ceil(max_x);
        top = (int)floor(min_y);
        bottom = (int)ceil(max_y);
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right > ctx->width) right = ctx->width;
        if (bottom > ctx->height) bottom = ctx->height;
        for (y = top; y < bottom; ++y) {
            for (x = left; x < right; ++x) {
                double px = x + 0.5;
                double py = y + 0.5;
                double w0 = (p[1].x - px) * (p[2].y - py) -
                            (p[2].x - px) * (p[1].y - py);
                double w1 = (p[2].x - px) * (p[0].y - py) -
                            (p[0].x - px) * (p[2].y - py);
                double w2 = (p[0].x - px) * (p[1].y - py) -
                            (p[1].x - px) * (p[0].y - py);
                double rgb[3];
                if (area > 0.0) {
                    if (w0 < 0.0 || w1 < 0.0 || w2 < 0.0) continue;
                } else {
                    if (w0 > 0.0 || w1 > 0.0 || w2 > 0.0) continue;
                }
                w0 /= area;
                w1 /= area;
                w2 /= area;
                rgb[0] = w0 * p[0].r + w1 * p[1].r + w2 * p[2].r;
                rgb[1] = w0 * p[0].g + w1 * p[1].g + w2 * p[2].g;
                rgb[2] = w0 * p[0].b + w1 * p[1].b + w2 * p[2].b;
                qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
            }
        }
    }
}

static void qw_raster_save(RasterCtx *ctx) {
    RasterState *state;
    if (ctx->save_depth >= QW_RASTER_MAX_SAVE) {
        return;
    }
    state = &ctx->saves[ctx->save_depth++];
    memcpy(state->fill, ctx->fill, sizeof(state->fill));
    memcpy(state->stroke, ctx->stroke, sizeof(state->stroke));
    state->line_width = ctx->line_width;
    state->fill_alpha = ctx->fill_alpha;
    state->stroke_alpha = ctx->stroke_alpha;
    state->blend_mode = ctx->blend_mode;
    state->mask = ctx->mask;
    if (state->mask != NULL) {
        ++state->mask->references;
    }
    state->clip = NULL;
    state->has_clip = ctx->clip != NULL;
    if (ctx->clip != NULL) {
        state->clip = (uint8_t *)malloc((size_t)ctx->width *
                                        (size_t)ctx->height);
        if (state->clip != NULL) {
            memcpy(state->clip, ctx->clip,
                   (size_t)ctx->width * (size_t)ctx->height);
        }
    }
}

static void qw_raster_restore(RasterCtx *ctx) {
    RasterState *state;
    if (ctx->save_depth == 0u) {
        return;
    }
    state = &ctx->saves[--ctx->save_depth];
    memcpy(ctx->fill, state->fill, sizeof(ctx->fill));
    memcpy(ctx->stroke, state->stroke, sizeof(ctx->stroke));
    ctx->line_width = state->line_width;
    ctx->fill_alpha = state->fill_alpha;
    ctx->stroke_alpha = state->stroke_alpha;
    ctx->blend_mode = state->blend_mode;
    qw_raster_mask_release(ctx);
    ctx->mask = state->mask;
    free(ctx->clip);
    ctx->clip = state->clip;
    if (!state->has_clip) {
        free(ctx->clip);
        ctx->clip = NULL;
    }
}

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

static void qw_raster_group_begin(RasterCtx *ctx, const QwPdfRenderOp *op) {
    size_t bytes = (size_t)ctx->width * (size_t)ctx->height * 4u;
    size_t i;
    uint8_t *buffer;
    if (ctx->group_depth >= 8u || bytes == 0u) {
        return;
    }
    if (op->data.group.isolated) {
        buffer = (uint8_t *)calloc(bytes, 1u);
    } else {
        buffer = (uint8_t *)malloc(bytes);
        if (buffer != NULL) {
            memcpy(buffer, ctx->pixels, bytes);
            /* Retain the backdrop colour, but accumulate only the group's
             * own coverage. Untouched pixels must not blend with themselves. */
            for (i = 3u; i < bytes; i += 4u) buffer[i] = 0u;
        }
    }
    if (buffer == NULL) {
        return;
    }
    ctx->group_parent[ctx->group_depth] = ctx->pixels;
    ctx->group_alpha[ctx->group_depth] = ctx->fill_alpha;
    ctx->group_blend[ctx->group_depth] = ctx->blend_mode;
    ctx->group_isolated[ctx->group_depth] = op->data.group.isolated;
    ctx->fill_alpha = ctx->stroke_alpha = 1.0;
    ctx->blend_mode = QW_PDF_BLEND_NORMAL;
    ctx->group_buffers[ctx->group_depth] = buffer;
    ctx->group_backdrops[ctx->group_depth] = NULL;
    ctx->group_knockout[ctx->group_depth] = 0;
    if (op->data.group.knockout) {
        uint8_t *backdrop = (uint8_t *)malloc(bytes);
        if (backdrop != NULL) {
            if (op->data.group.isolated) {
                memset(backdrop, 0, bytes);
            } else {
                memcpy(backdrop, buffer, bytes);
            }
            ctx->group_backdrops[ctx->group_depth] = backdrop;
            ctx->group_knockout[ctx->group_depth] = 1;
        }
    }
    ++ctx->group_depth;
    ctx->pixels = buffer;
}

static void qw_raster_group_end(RasterCtx *ctx) {
    uint8_t *buffer;
    uint8_t *parent;
    size_t i;
    size_t count;
    if (ctx->group_depth == 0u) {
        return;
    }
    --ctx->group_depth;
    buffer = ctx->group_buffers[ctx->group_depth];
    parent = ctx->group_parent[ctx->group_depth];
    ctx->fill_alpha = ctx->group_alpha[ctx->group_depth];
    ctx->blend_mode = ctx->group_blend[ctx->group_depth];
    count = (size_t)ctx->width * (size_t)ctx->height;
    for (i = 0u; i < count; ++i) {
        uint8_t *src = buffer + i * 4u;
        uint8_t *dst = parent + i * 4u;
        int a = src[3];
        int c;
        double color[3], backdrop[3], blended[3];
        double opacity;
        if (a == 0) {
            continue;
        }
        /* Remove the backdrop contribution before applying the invoking
         * graphics state's blend mode and opacity once to the whole form. */
        for (c = 0; c < 3; ++c) {
            backdrop[c] = dst[c] / 255.0;
            color[c] = (src[c] - (ctx->group_isolated[ctx->group_depth]
                                      ? 0.0 : backdrop[c] * (255 - a))) / a;
            if (color[c] < 0.0) color[c] = 0.0;
            if (color[c] > 1.0) color[c] = 1.0;
        }
        qw_raster_blend_mode(ctx->blend_mode, backdrop, color, blended);
        opacity = ctx->fill_alpha * a / 255.0;
        for (c = 0; c < 3; ++c) {
            dst[c] = qw_raster_channel(blended[c] * opacity +
                                       backdrop[c] * (1.0 - opacity));
        }
        dst[3] = qw_raster_channel(opacity + dst[3] / 255.0 * (1.0 - opacity));
    }
    free(buffer);
    ctx->group_buffers[ctx->group_depth] = NULL;
    ctx->group_parent[ctx->group_depth] = NULL;
    free(ctx->group_backdrops[ctx->group_depth]);
    ctx->group_backdrops[ctx->group_depth] = NULL;
    ctx->group_knockout[ctx->group_depth] = 0;
    ctx->pixels = parent;
}


static int qw_raster_knockout_active(const RasterCtx *ctx) {
    return ctx->group_depth > 0u &&
           ctx->group_knockout[ctx->group_depth - 1u] &&
           ctx->group_backdrops[ctx->group_depth - 1u] != NULL;
}

static uint8_t *qw_raster_knockout_begin(RasterCtx *ctx) {
    size_t bytes = (size_t)ctx->width * (size_t)ctx->height * 4u;
    uint8_t *layer = (uint8_t *)calloc(bytes, 1u);
    if (layer == NULL) {
        return NULL;
    }
    ctx->pixels = layer;
    return layer;
}

static void qw_raster_knockout_end(RasterCtx *ctx, uint8_t *layer) {
    size_t i;
    size_t count = (size_t)ctx->width * (size_t)ctx->height;
    const uint8_t *backdrop = ctx->group_backdrops[ctx->group_depth - 1u];
    uint8_t *target = ctx->group_buffers[ctx->group_depth - 1u];
    for (i = 0u; i < count; ++i) {
        const uint8_t *src = layer + i * 4u;
        const uint8_t *base = backdrop + i * 4u;
        uint8_t *dst = target + i * 4u;
        int a = src[3];
        if (a == 0) {
            continue;
        }
        {
            int inv = 255 - a;
            /* The transparent layer already contains premultiplied RGB. */
            dst[0] = (uint8_t)(src[0] + base[0] * inv / 255);
            dst[1] = (uint8_t)(src[1] + base[1] * inv / 255);
            dst[2] = (uint8_t)(src[2] + base[2] * inv / 255);
            dst[3] = (uint8_t)(a + base[3] * inv / 255);
        }
    }
    ctx->pixels = target;
    free(layer);
}

static QwStatus qw_raster_exec(RasterCtx *ctx, const QwPdfDisplayList *list,
                               size_t begin, size_t end) {
    QwStatus status = QW_STATUS_OK;
    size_t i;
for (i = begin; i < end; ++i) {
            const QwPdfRenderOp *op = &list->ops[i];
            ++ctx->applied;
            switch (op->kind) {
            case QW_PDF_RENDER_OP_MOVE_TO:
                ctx->has_subpath = 1;
                ctx->subpath_start = ctx->path_count;
                if (!qw_raster_push(ctx, op->data.point.x,
                                    op->data.point.y)) {
                    status = QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                break;
            case QW_PDF_RENDER_OP_LINE_TO:
                if (!qw_raster_push(ctx, op->data.point.x,
                                    op->data.point.y)) {
                    status = QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                break;
            case QW_PDF_RENDER_OP_CURVE_TO: {
                RasterPoint last;
                if (ctx->path_count == 0u) {
                    break;
                }
                last = ctx->path[ctx->path_count - 1u];
                qw_raster_flatten_curve(ctx, &op->ctm, last.x, last.y,
                                        op->data.curve.x1, op->data.curve.y1,
                                        op->data.curve.x2, op->data.curve.y2,
                                        op->data.curve.x3, op->data.curve.y3,
                                        0);
                break;
            }
            case QW_PDF_RENDER_OP_CLOSE_PATH:
                if (ctx->has_subpath) {
                    (void)qw_raster_push(
                        ctx, ctx->path[ctx->subpath_start].x,
                        ctx->path[ctx->subpath_start].y);
                }
                break;
            case QW_PDF_RENDER_OP_RECT:
                ctx->has_subpath = 1;
                ctx->subpath_start = ctx->path_count;
                (void)qw_raster_push(ctx, op->data.rect.x, op->data.rect.y);
                (void)qw_raster_push(ctx, op->data.rect.x + op->data.rect.width,
                                     op->data.rect.y);
                (void)qw_raster_push(
                    ctx, op->data.rect.x + op->data.rect.width,
                    op->data.rect.y + op->data.rect.height);
                (void)qw_raster_push(ctx, op->data.rect.x,
                                     op->data.rect.y + op->data.rect.height);
                (void)qw_raster_push(ctx, op->data.rect.x,
                                     op->data.rect.y);
                break;
            case QW_PDF_RENDER_OP_FILL: {
                uint8_t *ko = qw_raster_knockout_active(ctx)
                                  ? qw_raster_knockout_begin(ctx)
                                  : NULL;
                qw_raster_fill(ctx, op, op->data.paint.rule);
                if (ko != NULL) qw_raster_knockout_end(ctx, ko);
                qw_raster_reset_path(ctx);
                break;
            }
            case QW_PDF_RENDER_OP_CLIP:
                qw_raster_clip(ctx, op, op->data.paint.rule);
                qw_raster_reset_path(ctx);
                break;
            case QW_PDF_RENDER_OP_END_PATH:
                qw_raster_reset_path(ctx);
                break;
            case QW_PDF_RENDER_OP_SAVE:
                qw_raster_save(ctx);
                break;
            case QW_PDF_RENDER_OP_RESTORE:
                qw_raster_restore(ctx);
                break;
            case QW_PDF_RENDER_OP_SET_FILL_COLOR:
                ctx->fill[0] = op->data.color.r;
                ctx->fill[1] = op->data.color.g;
                ctx->fill[2] = op->data.color.b;
                break;
            case QW_PDF_RENDER_OP_SET_STROKE_COLOR:
                ctx->stroke[0] = op->data.color.r;
                ctx->stroke[1] = op->data.color.g;
                ctx->stroke[2] = op->data.color.b;
                break;
            case QW_PDF_RENDER_OP_SET_LINE_WIDTH:
                ctx->line_width = op->data.line.width;
                break;
            case QW_PDF_RENDER_OP_SET_FILL_ALPHA:
                ctx->fill_alpha = op->data.alpha.alpha;
                break;
            case QW_PDF_RENDER_OP_SET_STROKE_ALPHA:
                ctx->stroke_alpha = op->data.alpha.alpha;
                break;
            case QW_PDF_RENDER_OP_SET_BLEND_MODE:
                ctx->blend_mode = op->data.blend.mode;
                break;
            case QW_PDF_RENDER_OP_GROUP_BEGIN:
                qw_raster_group_begin(ctx, op);
                break;
            case QW_PDF_RENDER_OP_GROUP_END:
                qw_raster_group_end(ctx);
                break;
            case QW_PDF_RENDER_OP_SOFT_MASK_BEGIN: {
                size_t mask_end = i + 1u;
                RasterCtx mask_ctx;
                uint8_t *mask_bytes;
                int luminosity = op->data.soft_mask.luminosity;
                while (mask_end < end &&
                       list->ops[mask_end].kind !=
                           QW_PDF_RENDER_OP_SOFT_MASK_END) {
                    ++mask_end;
                }
                mask_ctx = *ctx;
                mask_ctx.pixels = (uint8_t *)calloc(
                    (size_t)ctx->width * (size_t)ctx->height * 4u, 1u);
                mask_ctx.path = NULL;
                mask_ctx.path_count = 0u;
                mask_ctx.path_capacity = 0u;
                mask_ctx.glyph_mask = NULL;
                mask_ctx.text_clip = NULL;
                mask_ctx.mask = NULL;
                mask_ctx.subpath_start = 0u;
                mask_ctx.has_subpath = 0;
                mask_ctx.save_depth = 0u;
                mask_ctx.applied = 0u;
                mask_ctx.skipped = 0u;
                if (mask_ctx.pixels != NULL) {
                    size_t p;
                    for (p = 0u; p < (size_t)ctx->width * (size_t)ctx->height;
                         ++p) {
                        mask_ctx.pixels[p * 4u] = 255u;
                        mask_ctx.pixels[p * 4u + 1u] = 255u;
                        mask_ctx.pixels[p * 4u + 2u] = 255u;
                    }
                    qw_raster_exec(&mask_ctx, list, i + 1u, mask_end);
                    mask_bytes = (uint8_t *)malloc(
                        (size_t)ctx->width * (size_t)ctx->height);
                    if (mask_bytes != NULL) {
                        size_t m;
                        for (m = 0u;
                             m < (size_t)ctx->width * (size_t)ctx->height;
                             ++m) {
                            const uint8_t *px = mask_ctx.pixels + m * 4u;
                            if (luminosity) {
                                mask_bytes[m] =
                                    (uint8_t)(((uint32_t)px[0] * 30u +
                                               (uint32_t)px[1] * 59u +
                                               (uint32_t)px[2] * 11u) /
                                              100u);
                            } else {
                                mask_bytes[m] = px[3];
                            }
                        }
                        {
                            RasterMask *mask = (RasterMask *)calloc(
                                1u, sizeof(RasterMask));
                            if (mask != NULL) {
                                mask->bytes = mask_bytes;
                                mask->references = 1;
                                qw_raster_mask_release(ctx);
                                ctx->mask = mask;
                            } else {
                                free(mask_bytes);
                            }
                        }
                    }
                }
                free(mask_ctx.pixels);
                free(mask_ctx.path);
                free(mask_ctx.glyph_mask);
                free(mask_ctx.text_clip);
                i = mask_end;
                break;
            }
            case QW_PDF_RENDER_OP_SOFT_MASK_END:
                break;
            case QW_PDF_RENDER_OP_SET_TRANSFORM:
                /* Geometry already carries the CTM. */
                break;
            case QW_PDF_RENDER_OP_SHADING_AXIAL:
                qw_raster_axial(ctx, op, list);
                break;
            case QW_PDF_RENDER_OP_SHADING_RADIAL:
                qw_raster_radial(ctx, op, list);
                break;
            case QW_PDF_RENDER_OP_MESH_GOURAUD:
                qw_raster_mesh(ctx, op, list);
                break;
            case QW_PDF_RENDER_OP_IMAGE: {
                uint8_t *ko = qw_raster_knockout_active(ctx)
                                  ? qw_raster_knockout_begin(ctx)
                                  : NULL;
                qw_raster_image(ctx, op, list);
                if (ko != NULL) qw_raster_knockout_end(ctx, ko);
                break;
            }
            case QW_PDF_RENDER_OP_TEXT: {
                uint8_t *ko = qw_raster_knockout_active(ctx)
                                  ? qw_raster_knockout_begin(ctx)
                                  : NULL;
                qw_raster_text(ctx, op, list);
                if (ko != NULL) qw_raster_knockout_end(ctx, ko);
                qw_raster_reset_path(ctx);
                break;
            }
            case QW_PDF_RENDER_OP_STROKE: {
                uint8_t *ko = qw_raster_knockout_active(ctx)
                                  ? qw_raster_knockout_begin(ctx)
                                  : NULL;
                qw_raster_stroke(ctx, op);
                if (ko != NULL) qw_raster_knockout_end(ctx, ko);
                qw_raster_reset_path(ctx);
                break;
            }
            default:
                ++ctx->skipped;
                break;
            }
            if (status != QW_STATUS_OK) {
                break;
            }
        }
    return status;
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
    QwPdfViewPageInfo info;
    QwPdfRasterOptions defaults;
    QwPdfDisplayList list;
    RasterCtx ctx;
    double scale;
    size_t max_pixels;
    size_t pixels;
    uint32_t background;
    size_t i;
    QwStatus status;

    if (doc == NULL || out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    if (options == NULL) {
        qw_pdf_raster_options_init(&defaults);
        options = &defaults;
    }
    scale = options->scale > 0.0 ? options->scale : 1.0;
    max_pixels = options->max_pixels > 0u ? options->max_pixels
                                          : QW_RASTER_DEFAULT_PIXELS;
    background = options->background;
    memset(&info, 0, sizeof(info));
    status = qw_pdf_view_page_info(doc, index, &info);
    if (status != QW_STATUS_OK) {
        return status;
    }
    {
        double rect_x0 = info.crop_box.x0;
        double rect_y0 = info.crop_box.y0;
        double rect_x1 = info.crop_box.x1;
        double rect_y1 = info.crop_box.y1;
        double page_x0;
        double page_y1;
        double width;
        double height;
        int device_width;
        int device_height;
        int truncated = 0;
        int rotation = info.rotation;

        if (options->has_viewport) {
            rect_x0 = options->viewport_x0;
            rect_y0 = options->viewport_y0;
            rect_x1 = options->viewport_x1;
            rect_y1 = options->viewport_y1;
        }
        {
            double cx[4];
            double cy[4];
            double rx0 = 0.0, rx1 = 0.0, ry0 = 0.0, ry1 = 0.0;
            int k;
            cx[0] = rect_x0; cy[0] = rect_y0;
            cx[1] = rect_x1; cy[1] = rect_y0;
            cx[2] = rect_x0; cy[2] = rect_y1;
            cx[3] = rect_x1; cy[3] = rect_y1;
            for (k = 0; k < 4; ++k) {
                double rx = cx[k];
                double ry = cy[k];
                if (rotation == 90) {
                    rx = cy[k] - info.crop_box.y0;
                    ry = info.crop_box.x1 - cx[k];
                } else if (rotation == 180) {
                    rx = info.crop_box.x1 - cx[k];
                    ry = info.crop_box.y1 - cy[k];
                } else if (rotation == 270) {
                    rx = info.crop_box.y1 - cy[k];
                    ry = cx[k] - info.crop_box.x0;
                }
                if (k == 0 || rx < rx0) rx0 = rx;
                if (k == 0 || rx > rx1) rx1 = rx;
                if (k == 0 || ry < ry0) ry0 = ry;
                if (k == 0 || ry > ry1) ry1 = ry;
            }
            page_x0 = rx0;
            page_y1 = ry1;
            width = rx1 - rx0;
            height = ry1 - ry0;
        }
        if (width <= 0.0 || height <= 0.0) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        device_width = (int)ceil(width * scale);
        device_height = (int)ceil(height * scale);
        if (device_width <= 0 || device_height <= 0) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        pixels = (size_t)device_width * (size_t)device_height;
        if (pixels > max_pixels) {
            if (!options->allow_truncated) {
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            }
            device_height = (int)(max_pixels / (size_t)device_width);
            if (device_height < 1) {
                device_height = 1;
            }
            pixels = (size_t)device_width * (size_t)device_height;
            truncated = 1;
        }
        memset(&ctx, 0, sizeof(ctx));
        ctx.width = device_width;
        ctx.height = device_height;
        ctx.scale = scale;
        ctx.x0 = page_x0;
        ctx.y1 = page_y1;
        ctx.pixels = (uint8_t *)malloc(pixels * 4u);
        if (ctx.pixels == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < pixels; ++i) {
            uint8_t *pixel = ctx.pixels + i * 4u;
            pixel[0] = (uint8_t)(background & 0xffu);
            pixel[1] = (uint8_t)((background >> 8) & 0xffu);
            pixel[2] = (uint8_t)((background >> 16) & 0xffu);
            pixel[3] = (uint8_t)((background >> 24) & 0xffu);
        }
        ctx.line_width = 1.0;
        ctx.fill_alpha = 1.0;
        ctx.stroke_alpha = 1.0;
        ctx.doc = doc;
        ctx.page_index = index;
        memset(&list, 0, sizeof(list));
        status = qw_pdf_render_page((QwPdfViewDoc *)doc, index, &list);
        if (status != QW_STATUS_OK) {
            qw_pdf_display_list_free(&list);
            free(ctx.pixels);
            qw_raster_ctx_release(&ctx);
            return status;
        }
        status = qw_raster_exec(&ctx, &list, 0u, list.op_count);
        qw_pdf_display_list_free(&list);
        if (status != QW_STATUS_OK) {
            free(ctx.pixels);
            qw_raster_ctx_release(&ctx);
            return status;
        }
        out_image->struct_size = sizeof(*out_image);
        out_image->pixels = ctx.pixels;
        out_image->width = device_width;
        out_image->height = device_height;
        out_image->bytes = pixels * 4u;
        out_image->ops_applied = ctx.applied;
        out_image->ops_skipped = ctx.skipped;
        out_image->truncated = truncated;
        qw_raster_ctx_release(&ctx);
        return QW_STATUS_OK;
    }
}

void qw_pdf_raster_image_free(QwPdfRasterImage *image) {
    if (image == NULL) {
        return;
    }
    free(image->pixels);
    memset(image, 0, sizeof(*image));
}

uint32_t qw_pdf_raster_abi_version(void) {
    return QUIREWISE_PDF_RASTER_ABI_VERSION;
}
