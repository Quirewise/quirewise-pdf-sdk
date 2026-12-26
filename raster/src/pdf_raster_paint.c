/*
 * PDF raster paint: axial/radial shading, Gouraud meshes and stroked paths.
 */

#include "quirewise/pdf_raster/pdf_raster.h"
#include "pdf_raster_private.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#ifdef QUIREWISE_PDF_USE_GRAPHICS
#include "quirewise/graphics/graphics.h"
_Static_assert(sizeof(QwPdfRenderStop) == sizeof(QgrGradientStop),
               "gradient stop layout mismatch");
_Static_assert(sizeof(RasterPoint) == sizeof(QgrStrokePoint),
               "stroke point layout mismatch");
static int graphics_stroke_reserve(RasterCtx *ctx, size_t points) {
    size_t target, next;
    RasterPoint *grown;
    if (points > SIZE_MAX / sizeof(RasterPoint) - ctx->path_count) {
        ctx->oom = 1;
        return 0;
    }
    target = ctx->path_count + points;
    if (target <= ctx->path_capacity) return 1;
    next = ctx->path_capacity == 0u ? 32u : ctx->path_capacity;
    while (next < target) {
        if (next > SIZE_MAX / sizeof(RasterPoint) / 2u) {
            next = target;
            break;
        }
        next *= 2u;
    }
    grown = (RasterPoint *)realloc(ctx->path, next * sizeof(RasterPoint));
    if (grown == NULL) {
        ctx->oom = 1;
        return 0;
    }
    ctx->path = grown;
    ctx->path_capacity = next;
    return 1;
}
#endif

#ifndef QUIREWISE_PDF_USE_GRAPHICS
static void qw_raster_ramp_color(const QwPdfDisplayList *list,
                                 uint32_t ramp_index, double t,
                                 double rgb[3]) {
    if (ramp_index < list->ramp_count) {
        const QwPdfRenderRamp *ramp = &list->ramps[ramp_index];
#ifdef QUIREWISE_PDF_USE_GRAPHICS
        if (ramp->stop_count == 0u) return;
        (void)qgr_ramp_color(
            (const QgrGradientStop *)(const void *)&list->stops[ramp->first_stop],
            ramp->stop_count, t, rgb);
#else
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
#endif
    }
}
#endif

void qw_raster_axial(RasterCtx *ctx, const QwPdfRenderOp *op,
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
        if (qw_raster_cancelled(ctx)) break;
        for (x = 0; x < ctx->width; ++x) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            double t;
            double rgb[3];
            if (!qgr_axial_parameter_inline(x0, y0, x1, y1, (double)x + 0.5,
                                     (double)y + 0.5, s->data.shading.extend0,
                                     s->data.shading.extend1, &t))
                continue;
#else
            double t = ((x + 0.5 - x0) * dx + (y + 0.5 - y0) * dy) / len2;
            double rgb[3];
#endif
            if (ctx->clip != NULL &&
                ctx->clip[(size_t)y * (size_t)ctx->width + (size_t)x] == 0u) {
                continue;
            }
#ifndef QUIREWISE_PDF_USE_GRAPHICS
            if (t < 0.0) {
                if (!s->data.shading.extend0) continue;
                t = 0.0;
            }
            if (t > 1.0) {
                if (!s->data.shading.extend1) continue;
                t = 1.0;
            }
#endif
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            if (!qgr_shading_color_inline(
                    s->data.shading.ramp_index < list->ramp_count
                        ? (const QgrGradientStop *)(const void *)
                              &list->stops[list->ramps[s->data.shading.ramp_index].first_stop]
                        : NULL,
                    s->data.shading.ramp_index < list->ramp_count
                        ? list->ramps[s->data.shading.ramp_index].stop_count : 0u,
                    s->data.shading.ramp_index < list->ramp_count, t,
                    s->data.shading.r0, s->data.shading.g0, s->data.shading.b0,
                    s->data.shading.r1, s->data.shading.g1, s->data.shading.b1,
                    rgb))
                continue;
#else
            if (s->data.shading.ramp_index < list->ramp_count) {
                qw_raster_ramp_color(list, s->data.shading.ramp_index, t, rgb);
            } else {
                rgb[0] = s->data.shading.r0 + (s->data.shading.r1 - s->data.shading.r0) * t;
                rgb[1] = s->data.shading.g0 + (s->data.shading.g1 - s->data.shading.g0) * t;
                rgb[2] = s->data.shading.b0 + (s->data.shading.b1 - s->data.shading.b0) * t;
            }
#endif
            qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
        }
    }
    (void)i;
}

/* Trace the left side of a subpath, then the left side in reverse.
 * Only the outside of a turn needs a circular arc. */
static void qw_stroke_side(RasterCtx *ctx, const RasterPoint *p, size_t count,
                           int reverse, double radius, double steps_per_rad) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    {
        size_t available, needed;
        QgrStrokePoint *out;
        if (ctx->oom) return;
        available = ctx->path_capacity - ctx->path_count;
        out = ctx->path != NULL
                  ? (QgrStrokePoint *)(void *)(ctx->path + ctx->path_count)
                  : NULL;
        needed = qgr_stroke_side_write((const QgrStrokePoint *)(const void *)p,
                                       count, reverse, radius,
                                       steps_per_rad, out, available);
        if (needed > available) {
            if (!graphics_stroke_reserve(ctx, needed)) return;
            out = (QgrStrokePoint *)(void *)(ctx->path + ctx->path_count);
            (void)qgr_stroke_side_write(
                (const QgrStrokePoint *)(const void *)p, count, reverse,
                radius, steps_per_rad, out,
                ctx->path_capacity - ctx->path_count);
        }
        if (needed > 0u) {
            ctx->path[ctx->path_count].move =
                ctx->path_count == ctx->subpath_start;
            ctx->path_count += needed;
        }
    }
    return;
#else
    const double pi = 3.141592653589793;
    double nx = 0.0, ny = 0.0, prev_len = 0.0;
    int started = 0;
    size_t i;
    for (i = 1; i <= count; ++i) {
        RasterPoint a = p[reverse ? count - i : i - 1u];
        double next_x, next_y, len = 0.0;
        if (i == count) {
            if (!started) return;
            next_x = -nx;
            next_y = -ny;
        } else {
            RasterPoint b = p[reverse ? count - i - 1u : i];
            double dx = b.x - a.x, dy = b.y - a.y;
            len = hypot(dx, dy);
            if (!(len > 0.0)) continue;
            next_x = -dy / len;
            next_y = dx / len;
        }
        if (started) {
            double dot = nx * next_x + ny * next_y;
            double cross = nx * next_y - ny * next_x;
            /* Trim overlapping inside edges to their intersection when it
             * lies on both finite segments. This avoids tiny winding loops
             * (and extra scan events) at every vertex of a smooth curve. */
            if (dot > -0.99 && cross >= 0 &&
                radius * cross <= 0.5 * fmin(len, prev_len) * (1.0 + dot)) {
                double factor = radius / (1.0 + dot);
                qw_raster_push(ctx, a.x + (nx + next_x) * factor,
                               a.y + (ny + next_y) * factor);
                nx = next_x;
                ny = next_y;
                prev_len = len;
                continue;
            }
            qw_raster_push(ctx, a.x + radius * nx, a.y + radius * ny);
            if (cross > 0.0) {
                qw_raster_push(ctx, a.x, a.y);
            } else if (dot < 1.0) {
                double turn = dot <= -1.0 ? pi : acos(dot);
                int n = (int)ceil(turn * steps_per_rad);
                if (n > 1) {
                    double sn = sin(turn / n), cs = cos(turn / n);
                    double rx = nx, ry = ny;
                    for (int j = 1; j < n; ++j) {
                        double tmp = rx * cs + ry * sn;
                        ry = ry * cs - rx * sn;
                        rx = tmp;
                        qw_raster_push(ctx, a.x + radius * rx,
                                       a.y + radius * ry);
                    }
                }
            }
        }
        qw_raster_push(ctx, a.x + radius * next_x, a.y + radius * next_y);
        nx = next_x;
        ny = next_y;
        prev_len = len;
        started = 1;
    }
#endif
}

void qw_raster_stroke(RasterCtx *ctx, const QwPdfRenderOp *op) {
    RasterPoint *path = ctx->path;
    size_t count = ctx->path_count, capacity = ctx->path_capacity;
    size_t start = ctx->subpath_start, i, j;
    QwPdfRenderOp stroke = *op;
    double radius = 0.5 * fabs(ctx->line_width);
    double scale = ctx->scale * hypot(hypot(op->ctm.a, op->ctm.b),
                                      hypot(op->ctm.c, op->ctm.d));
    double steps;
    RasterPoint *device = NULL;
    if (count < 2u) return;
    if (radius == 0.0) {
        /* Zero width alone denotes a one-device-pixel hairline. */
        radius = 0.5;
        scale = 1.0;
        stroke.ctm = (QwPdfRenderMatrix){1.0 / ctx->scale, 0, 0,
                                        -1.0 / ctx->scale, ctx->x0, ctx->y1};
        device = (RasterPoint *)malloc(count * sizeof(*device));
        if (!device) { ctx->oom = 1; return; }
        for (i = 0; i < count; ++i) {
            qw_raster_point(ctx, &op->ctm, path[i].x, path[i].y,
                            &device[i].x, &device[i].y);
        }
    }
    steps = fmin(40.0, fmax(1.5, sqrt(radius * scale * 4.0)));
    ctx->path = NULL;
    ctx->path_count = ctx->path_capacity = 0;
    for (i = 0; i < count && !ctx->oom && !qw_raster_cancelled(ctx); i = j) {
        const RasterPoint *p = (device ? device : path) + i;
        j = i + 1u;
        while (j < count && !path[j].move) ++j;
        ctx->subpath_start = ctx->path_count;
        qw_stroke_side(ctx, p, j - i, 0, radius, steps);
        qw_stroke_side(ctx, p, j - i, 1, radius, steps);
    }
    if (!ctx->oom && !ctx->cancelled)
        qw_raster_paint(ctx, &stroke, QW_PDF_FILL_RULE_NONZERO, ctx->stroke,
                        ctx->stroke_alpha, 0);
    free(device);
    free(ctx->path);
    ctx->path = path;
    ctx->path_count = count;
    ctx->path_capacity = capacity;
    ctx->subpath_start = start;
}

QW_PDF_RASTER_LOCAL int qw_raster_stroke_mask(
    RasterCtx *ctx, const QwPdfRenderOp *op, int rule, uint8_t *mask,
    RasterBounds *bounds) {
    RasterPoint *path = ctx->path;
    size_t count = ctx->path_count, capacity = ctx->path_capacity;
    size_t start = ctx->subpath_start, i, j;
    QwPdfRenderOp stroke = *op;
    double radius = 0.5 * fabs(ctx->line_width);
    double scale = ctx->scale * hypot(hypot(op->ctm.a, op->ctm.b),
                                      hypot(op->ctm.c, op->ctm.d));
    double steps;
    RasterPoint *device = NULL;
    bounds->left = bounds->right = bounds->top = bounds->bottom = 0;
    if (ctx->oom || mask == NULL) return 0;
    if (count < 2u) return 1;
    if (radius == 0.0) {
        radius = 0.5;
        scale = 1.0;
        stroke.ctm = (QwPdfRenderMatrix){1.0 / ctx->scale, 0, 0,
                                        -1.0 / ctx->scale, ctx->x0, ctx->y1};
        device = (RasterPoint *)malloc(count * sizeof(*device));
        if (!device) {
            ctx->oom = 1;
            return 0;
        }
        for (i = 0; i < count; ++i) {
            qw_raster_point(ctx, &op->ctm, path[i].x, path[i].y,
                            &device[i].x, &device[i].y);
        }
    }
    steps = fmin(40.0, fmax(1.5, sqrt(radius * scale * 4.0)));
    ctx->path = NULL;
    ctx->path_count = ctx->path_capacity = 0;
    for (i = 0; i < count && !ctx->oom && !qw_raster_cancelled(ctx); i = j) {
        const RasterPoint *p = (device ? device : path) + i;
        j = i + 1u;
        while (j < count && !path[j].move) ++j;
        ctx->subpath_start = ctx->path_count;
        qw_stroke_side(ctx, p, j - i, 0, radius, steps);
        qw_stroke_side(ctx, p, j - i, 1, radius, steps);
    }
    if (!ctx->oom && !ctx->cancelled) {
        if (!qw_raster_mask_path(ctx, mask, rule, &stroke.ctm, bounds))
            ctx->oom = 1;
    }
    free(device);
    free(ctx->path);
    ctx->path = path;
    ctx->path_count = count;
    ctx->path_capacity = capacity;
    ctx->subpath_start = start;
    return ctx->oom ? 0 : 1;
}

void qw_raster_radial(RasterCtx *ctx, const QwPdfRenderOp *op,
                             const QwPdfDisplayList *list) {
    double cx0, cy0, cx1, cy1;
    double radius_scale;
    double r0, r1;
#ifndef QUIREWISE_PDF_USE_GRAPHICS
    double dx, dy;
    double quadratic_a, quadratic_b, quadratic_c;
#endif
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
#ifndef QUIREWISE_PDF_USE_GRAPHICS
    dx = cx1 - cx0;
    dy = cy1 - cy0;
    quadratic_a = dx * dx + dy * dy - (r1 - r0) * (r1 - r0);
#endif
    left = (int)floor(fmin(cx0 - r0, cx1 - r1));
    right = (int)ceil(fmax(cx0 + r0, cx1 + r1));
    top = (int)floor(fmin(cy0 - r0, cy1 - r1));
    bottom = (int)ceil(fmax(cy0 + r0, cy1 + r1));
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > ctx->width) right = ctx->width;
    if (bottom > ctx->height) bottom = ctx->height;
    for (y = top; y < bottom; ++y) {
        if (qw_raster_cancelled(ctx)) break;
        for (x = left; x < right; ++x) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            double t;
            double rgb[3];
            if (!qgr_radial_parameter_inline(cx0, cy0, cx1, cy1, r0, r1,
                                      (double)x + 0.5, (double)y + 0.5,
                                      op->data.shading_radial.extend0,
                                      op->data.shading_radial.extend1, &t))
                continue;
#else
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
#endif
            if (ctx->clip != NULL &&
                ctx->clip[(size_t)y * (size_t)ctx->width + (size_t)x] == 0u) {
                continue;
            }
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            if (!qgr_shading_color_inline(
                    has_ramp ? (const QgrGradientStop *)(const void *)
                                   &list->stops[list->ramps[op->data.shading_radial.ramp_index].first_stop]
                             : NULL,
                    has_ramp ? list->ramps[op->data.shading_radial.ramp_index].stop_count : 0u,
                    has_ramp, t,
                    op->data.shading_radial.r0, op->data.shading_radial.g0, op->data.shading_radial.b0,
                    op->data.shading_radial.r1, op->data.shading_radial.g1, op->data.shading_radial.b1,
                    rgb))
                continue;
#else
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
#endif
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

void qw_raster_mesh(RasterCtx *ctx, const QwPdfRenderOp *op,
                           const QwPdfDisplayList *list) {
    uint32_t first = op->data.mesh.first_triangle;
    uint32_t count = op->data.mesh.triangle_count;
    uint32_t first_vertex = op->data.mesh.first_vertex;
    uint32_t i;

    for (i = 0u; i < count; ++i) {
        if (qw_raster_cancelled(ctx)) break;
        const QwPdfRenderMeshTriangle *triangle =
            &list->mesh_triangles[first + i];
        RasterMeshPoint p[3];
#ifdef QUIREWISE_PDF_USE_GRAPHICS
        QgrGouraudVertex gouraud[3];
#endif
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
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            gouraud[k].x = p[k].x;
            gouraud[k].y = p[k].y;
            gouraud[k].r = p[k].r;
            gouraud[k].g = p[k].g;
            gouraud[k].b = p[k].b;
#endif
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
            if (qw_raster_cancelled(ctx)) break;
            for (x = left; x < right; ++x) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
                double rgb[3];
            if (!qgr_gouraud_triangle_inline(gouraud, (double)x + 0.5,
                                          (double)y + 0.5, rgb))
                    continue;
#else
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
#endif
                qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
            }
        }
    }
}
