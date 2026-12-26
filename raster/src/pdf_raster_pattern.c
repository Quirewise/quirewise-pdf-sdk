/* Colored, non-overlapping tiling cells composed of opaque rectangles.
 * Sample the periodic cell at device pixel centers. This keeps adjacent
 * opaque tiles seamless at fractional zoom, without expanding a lattice into
 * a potentially unbounded list of draw calls. */
#include "pdf_raster_private.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define QW_PATTERN_MAX_OPS 1024u
#define QW_PATTERN_MAX_RECTS 256u
#define QW_PATTERN_MAX_WORK ((size_t)268435456u)

typedef struct PatternRect {
    QwPdfRenderMatrix inverse;
    double left, bottom, right, top;
    double rgb[3];
} PatternRect;

static int pattern_inverse(const QwPdfRenderMatrix *m, QwPdfRenderMatrix *inv) {
    double det = m->a * m->d - m->b * m->c;
    if (!isfinite(det) || det == 0.0) return 0;
    inv->a = m->d / det;
    inv->b = -m->b / det;
    inv->c = -m->c / det;
    inv->d = m->a / det;
    inv->e = -(inv->a * m->e + inv->c * m->f);
    inv->f = -(inv->b * m->e + inv->d * m->f);
    return isfinite(inv->a) && isfinite(inv->b) && isfinite(inv->c) &&
           isfinite(inv->d) && isfinite(inv->e) && isfinite(inv->f);
}

static int pattern_map(const QwPdfRenderMatrix *m, double x, double y,
                       double *u, double *v) {
    *u = m->a * x + m->c * y + m->e;
    *v = m->b * x + m->d * y + m->f;
    return isfinite(*u) && isfinite(*v);
}

/* Compile one cell without touching the caller's drawing state. Later
 * rectangles cover earlier ones. Unsupported operators reject the whole
 * render rather than leaking cell instructions onto the page. */
static QwStatus pattern_rects(RasterCtx *ctx, const QwPdfDisplayList *list,
                              const QwPdfRenderPattern *cell,
                              PatternRect *rects, size_t *count) {
    double rgb[3] = {0, 0, 0}, saved[QW_RASTER_MAX_SAVE][3];
    size_t depth = 0, i;
    const QwPdfRenderOp *path = NULL;
    *count = 0;
    for (i = 0; i < cell->op_count; ++i) {
        const QwPdfRenderOp *op = &list->ops[cell->first_op + i];
        if (qw_raster_cancelled(ctx)) return QW_STATUS_ERR_CANCELLED;
        switch (op->kind) {
        case QW_PDF_RENDER_OP_SAVE:
            if (depth == QW_RASTER_MAX_SAVE) return QW_STATUS_ERR_RESOURCE_LIMIT;
            memcpy(saved[depth++], rgb, sizeof(rgb));
            break;
        case QW_PDF_RENDER_OP_RESTORE:
            if (!depth) return QW_STATUS_ERR_UNSUPPORTED;
            memcpy(rgb, saved[--depth], sizeof(rgb));
            break;
        case QW_PDF_RENDER_OP_SET_FILL_COLOR:
            if (!isfinite(op->data.color.r) || !isfinite(op->data.color.g) ||
                !isfinite(op->data.color.b))
                return QW_STATUS_ERR_UNSUPPORTED;
            rgb[0] = op->data.color.r;
            rgb[1] = op->data.color.g;
            rgb[2] = op->data.color.b;
            break;
        case QW_PDF_RENDER_OP_SET_TRANSFORM:
        case QW_PDF_RENDER_OP_SET_STROKE_COLOR:
        case QW_PDF_RENDER_OP_SET_LINE_WIDTH:
            break;
        case QW_PDF_RENDER_OP_RECT:
            if (path) return QW_STATUS_ERR_UNSUPPORTED;
            path = op;
            break;
        case QW_PDF_RENDER_OP_END_PATH:
            path = NULL;
            break;
        case QW_PDF_RENDER_OP_FILL: {
            PatternRect *r;
            double x, y, x1, y1;
            if (op->data.paint.pattern_index >= 0)
                return QW_STATUS_ERR_UNSUPPORTED;
            if (!path) break;
            if (*count >= QW_PATTERN_MAX_RECTS)
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            r = &rects[(*count)++];
            x = path->data.rect.x;
            y = path->data.rect.y;
            x1 = x + path->data.rect.width;
            y1 = y + path->data.rect.height;
            if (!isfinite(x) || !isfinite(y) || !isfinite(x1) || !isfinite(y1) ||
                !pattern_inverse(&path->ctm, &r->inverse))
                return QW_STATUS_ERR_UNSUPPORTED;
            r->left = fmin(x, x1);
            r->right = fmax(x, x1);
            r->bottom = fmin(y, y1);
            r->top = fmax(y, y1);
            memcpy(r->rgb, rgb, sizeof(rgb));
            path = NULL;
            break;
        }
        default:
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    return depth ? QW_STATUS_ERR_UNSUPPORTED : QW_STATUS_OK;
}

/* A negative step describes the same two-sided set of non-overlapping cells.
 * Fold relative to the bbox origin to preserve the pattern's phase. */
static double pattern_fold(double value, double origin, double step) {
    double offset = fmod(value - origin, step);
    if (offset < 0.0) offset += step;
    /* Rounding a small negative remainder up to step still means the seam. */
    return offset >= step ? origin : origin + offset;
}

static QwStatus pattern_paint(
    RasterCtx *ctx, const QwPdfDisplayList *list, const QwPdfRenderOp *op,
    size_t *work, PatternRect *rects) {
    const QwPdfRenderPattern *cell;
    QwPdfRenderMatrix page, local = {1, 0, 0, 1, 0, 0};
    RasterBounds bounds;
    double sx, sy, width, height;
    size_t count, area;
    int x, y;
    QwStatus status;
    cell = &list->patterns[op->data.paint.pattern_index];
    sx = fabs(cell->xstep);
    sy = fabs(cell->ystep);
    width = cell->bbox[2] - cell->bbox[0];
    height = cell->bbox[3] - cell->bbox[1];
    if (cell->paint_type != 1 || !isfinite(sx) || !isfinite(sy) ||
        !(width > 0.0 && width <= sx && height > 0.0 && height <= sy) ||
        !pattern_inverse(&op->ctm, &page) ||
        (cell->has_matrix && !pattern_inverse(&cell->matrix, &local)) ||
        cell->first_op > list->op_count ||
        cell->op_count > list->op_count - cell->first_op)
        return QW_STATUS_ERR_UNSUPPORTED;
    status = pattern_rects(ctx, list, cell, rects, &count);
    if (status != QW_STATUS_OK || !count || ctx->path_count < 2u) return status;
    if (!ctx->paint_mask) {
        ctx->paint_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (!ctx->paint_mask) return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (!qw_raster_mask_path(ctx, ctx->paint_mask, op->data.paint.rule,
                             &op->ctm, &bounds))
        return ctx->cancelled ? QW_STATUS_ERR_CANCELLED : QW_STATUS_ERR_OUT_OF_MEMORY;
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom)
        return QW_STATUS_OK;
    area = (size_t)(bounds.right - bounds.left) * (bounds.bottom - bounds.top);
    if (area > (QW_PATTERN_MAX_WORK - *work) / count)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    *work += area * count;
    for (y = bounds.top; y < bounds.bottom; ++y) {
        double py = ctx->y1 - (y + 0.5 + ctx->device_offset_y) / ctx->scale;
        if (qw_raster_cancelled(ctx)) return QW_STATUS_ERR_CANCELLED;
        for (x = bounds.left; x < bounds.right; ++x) {
            size_t at = (size_t)y * ctx->width + x, i;
            double px, u, v, a, b;
            int coverage = ctx->paint_mask[at];
            if ((x & 255) == 0 && qw_raster_cancelled(ctx))
                return QW_STATUS_ERR_CANCELLED;
            if (!coverage || (ctx->clip && !ctx->clip[at])) continue;
            px = ctx->x0 + (x + 0.5 + ctx->device_offset_x) / ctx->scale;
            if (!pattern_map(&page, px, py, &a, &b) ||
                !pattern_map(&local, a, b, &u, &v))
                return QW_STATUS_ERR_RESOURCE_LIMIT;
            u = pattern_fold(u, cell->bbox[0], sx);
            v = pattern_fold(v, cell->bbox[1], sy);
            if (!isfinite(u) || !isfinite(v)) return QW_STATUS_ERR_RESOURCE_LIMIT;
            if (u >= cell->bbox[2] || v >= cell->bbox[3]) continue;
            for (i = count; i > 0; --i) {
                const PatternRect *r = &rects[i - 1];
                if (!pattern_map(&r->inverse, u, v, &a, &b))
                    return QW_STATUS_ERR_RESOURCE_LIMIT;
                if (a >= r->left && a < r->right && b >= r->bottom && b < r->top) {
                    qw_raster_blend(ctx, x, y, r->rgb,
                                    (int)(coverage * ctx->fill_alpha + 0.5));
                    break;
                }
            }
        }
    }
    return QW_STATUS_OK;
}

QW_PDF_RASTER_LOCAL QwStatus qw_raster_pattern_fill(
    RasterCtx *ctx, const QwPdfDisplayList *list, const QwPdfRenderOp *op,
    size_t *work) {
    PatternRect small[8], *rects = small;
    size_t ops, capacity;
    QwStatus status;
    if ((size_t)op->data.paint.pattern_index >= list->pattern_count)
        return QW_STATUS_ERR_UNSUPPORTED;
    ops = list->patterns[op->data.paint.pattern_index].op_count;
    if (ops > QW_PATTERN_MAX_OPS || ops > QW_PATTERN_MAX_WORK - *work)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    *work += ops;
    /* Each compiled rectangle requires at least RECT and FILL. Keep common
     * cells on a small stack even in a nested soft mask context. */
    capacity = ops / 2u;
    if (capacity > QW_PATTERN_MAX_RECTS) capacity = QW_PATTERN_MAX_RECTS;
    if (capacity > sizeof(small) / sizeof(small[0])) {
        rects = (PatternRect *)malloc(capacity * sizeof(*rects));
        if (!rects) return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    status = pattern_paint(ctx, list, op, work, rects);
    if (rects != small) free(rects);
    return status;
}
