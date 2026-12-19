/* Area coverage for flattened paths, including glyphs and clip masks. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_raster_private.h"

typedef struct Edge {
    double x0, y0, x1, y1, slope;
    int direction;
} Edge;

typedef struct Crossing {
    double top, bottom;
    int direction;
    size_t edge; /* index into the band's edge array, kept across splits */
} Crossing;

static int edge_order(const void *a, const void *b) {
    double y = ((const Edge *)a)->y0, other = ((const Edge *)b)->y0;
    return (y > other) - (y < other);
}

static int crossing_order(const void *a, const void *b) {
    const Crossing *p = (const Crossing *)a, *q = (const Crossing *)b;
    if (p->top == q->top)
        return (p->bottom > q->bottom) - (p->bottom < q->bottom);
    return (p->top > q->top) - (p->top < q->top);
}

/* Sort `cross` by its current x order. Between two consecutive bands only a
 * few edge crossings swap neighbours, so later passes run insertion sort over
 * the previous order instead of paying for a full comparison sort. */
static void sort_crossings(Crossing *cross, size_t n, int fresh) {
    size_t i;
    if (n > 160u && fresh) {
        qsort(cross, n, sizeof(*cross), crossing_order);
        return;
    }
    for (i = 1u; i < n; ++i) {
        Crossing c = cross[i];
        size_t j = i;
        while (j > 0u && crossing_order(&cross[j - 1u], &c) > 0) {
            cross[j] = cross[j - 1u];
            --j;
        }
        cross[j] = c;
    }
}

/* Add the area to the right of a linear edge as first differences. Only
 * columns touched by the slope need work, even for page-wide spans. */
static void add_edge(double *delta, int width, double a, double b, double h) {
    double lo = fmin(a, b), hi = fmax(a, b);
    double prev = 0.0;
    int x;
    if (lo >= width) return;
    if (hi <= 0.0) {
        delta[0] += h;
        return;
    }
    x = (int)fmax(0.0, lo);
    if (lo >= x && hi <= x + 1.0) {
        double area = h * (x + 1.0 - (lo + hi) * 0.5);
        delta[x] += area;
        delta[x + 1] += h - area;
        return;
    }
    for (; x < width && x < hi; ++x) {
        double l = fmax(lo, x), r = fmin(hi, x + 1.0);
        double area = h * (fmax(0.0, x - lo) +
                      (r - l) * (x + 1.0 - (l + r) * 0.5)) / (hi - lo);
        delta[x] += area - prev;
        prev = area;
    }
    delta[x] += h - prev;
}

static double edge_x(const Edge *e, double y) {
    if (y == e->y0) return e->x0;
    if (y == e->y1) return e->x1;
    return e->x0 + (y - e->y0) * e->slope;
}

/* Between vertices the sides of each span are linear. Split again at
 * crossings so that winding and parity are constant within the band. */
static void paint_band(const Edge *edges, size_t n, Crossing *cross,
                       double y, double end, int rule, double *delta,
                       int left, int width) {
    int fresh = 1;
    double ratio = 0.0;
    while (y < end) {
        double fraction = 1.0;
        int winding = 0;
        size_t i;
        if (fresh) {
            for (i = 0; i < n; ++i) {
                const Edge *e = &edges[i];
                cross[i] = (Crossing){edge_x(e, y) - left,
                                      edge_x(e, end) - left, e->direction, i};
            }
        } else {
            /* Keep the previous x order: between two consecutive splits only
             * the edges meeting at the detected crossing change places. */
            for (i = 0; i < n; ++i) {
                const Edge *e = &edges[cross[i].edge];
                cross[i].top += ratio * (cross[i].bottom - cross[i].top);
                cross[i].bottom = edge_x(e, end) - left;
            }
        }
        sort_crossings(cross, n, fresh);
        fresh = 0;
        for (i = 1; i < n; ++i) {
            double gap = cross[i].top - cross[i - 1].top;
            double overlap = cross[i - 1].bottom - cross[i].bottom;
            if (overlap > 0.0)
                fraction = fmin(fraction, gap / (gap + overlap));
        }
        /* Step past coincident intersections despite floating point noise. */
        double next = fraction == 1.0 ? end :
                      fmin(end, y + fmax(1e-6, fraction * (end - y)));
        if (next <= y) next = nextafter(y, end);
        for (i = 0; i < n; ++i) {
            const Crossing *c = &cross[i];
            int was_inside = winding != 0;
            if (rule == QW_PDF_FILL_RULE_EVEN_ODD) winding ^= 1;
            else winding += c->direction;
            if (was_inside != (winding != 0)) {
                add_edge(delta, width, c->top,
                         c->top + fraction * (c->bottom - c->top),
                         was_inside ? y - next : next - y);
            }
        }
        ratio = (next - y) / (end - y);
        y = next;
    }
}

QW_PDF_RASTER_LOCAL int qw_raster_mask_path(
    RasterCtx *ctx, uint8_t *mask, int rule,
    const QwPdfRenderMatrix *m, RasterBounds *bounds) {
    size_t count = 0, first = 0, active = 0, end = 0, i;
    double left = ctx->width, right = 0.0, top = ctx->height, bottom = 0.0;
    Edge *edges;
    Crossing *cross = NULL;
    double *delta = NULL;
    int width, y, ok = 0;
    memset(bounds, 0, sizeof(*bounds));
    if (ctx->path_count < 2u) return 1;
    if (ctx->path_count > SIZE_MAX / sizeof(*edges)) return 0;
    edges = (Edge *)malloc(ctx->path_count * sizeof(*edges));
    if (!edges) return 0;
    for (i = 0; i < ctx->path_count; ++i) {
        size_t next = i + 1u;
        double ax, ay, bx, by;
        if (ctx->path[i].move) first = i;
        if (next == ctx->path_count || ctx->path[next].move) next = first;
        qw_raster_point(ctx, m, ctx->path[i].x, ctx->path[i].y, &ax, &ay);
        qw_raster_point(ctx, m, ctx->path[next].x, ctx->path[next].y, &bx, &by);
        if (ay == by || !isfinite(ax) || !isfinite(ay) ||
            !isfinite(bx) || !isfinite(by) || !isfinite(bx - ax) ||
            !isfinite(by - ay)) continue;
        double slope = (bx - ax) / (by - ay);
        if (!isfinite(slope)) continue;
        edges[count] = ay < by ? (Edge){ax, ay, bx, by, slope, 1}
                               : (Edge){bx, by, ax, ay, slope, -1};
        left = fmin(left, fmin(ax, bx));
        right = fmax(right, fmax(ax, bx));
        top = fmin(top, edges[count].y0);
        bottom = fmax(bottom, edges[count].y1);
        ++count;
    }
    left = fmax(0.0, left);
    right = fmin(ctx->width, right);
    top = fmax(0.0, top);
    bottom = fmin(ctx->height, bottom);
    if (left >= right || top >= bottom) {
        free(edges);
        return 1;
    }
    bounds->left = (int)floor(left);
    bounds->right = (int)ceil(right);
    bounds->top = (int)floor(top);
    bounds->bottom = (int)ceil(bottom);
    width = bounds->right - bounds->left;
    cross = (Crossing *)malloc(count * sizeof(*cross));
    delta = (double *)calloc((size_t)width + 1u, sizeof(*delta));
    if (!cross || !delta) goto done;
    qsort(edges, count, sizeof(*edges), edge_order);
    for (y = bounds->top; y < bounds->bottom; ++y) {
        uint8_t *row = mask + (size_t)y * ctx->width + bounds->left;
        double scan = y, area = 0.0;
        int x;
        if (qw_raster_cancelled(ctx)) break;
        memset(delta, 0, ((size_t)width + 1u) * sizeof(*delta));
        while (scan < y + 1.0) {
            double next = y + 1.0;
            while (end < count && edges[end].y0 <= scan) ++end;
            if (end < count) next = fmin(next, edges[end].y0);
            for (i = active; i < end; ++i) {
                if (edges[i].y1 <= scan) edges[i] = edges[active++];
                else next = fmin(next, edges[i].y1);
            }
            if (active < end)
                paint_band(edges + active, end - active, cross, scan, next,
                           rule, delta, bounds->left, width);
            scan = next;
        }
        for (x = 0; x < width; ++x) {
            area += delta[x];
            row[x] = (uint8_t)(fmin(1.0, fmax(0.0, area)) * 255.0 + 0.5);
        }
    }
    ok = 1;
done:
    free(delta);
    free(cross);
    free(edges);
    return ok;
}
