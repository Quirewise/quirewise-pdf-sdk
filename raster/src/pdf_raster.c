#include "quirewise/pdf_raster/pdf_raster.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_raster_internal.h"
#include "pdf_raster_private.h"

#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_raster_plan.h"

QW_PDF_RASTER_LOCAL void qw_raster_mask_release(RasterCtx *ctx) {
    if (ctx->mask == NULL) return;
    if (--ctx->mask->references <= 0) {
        free(ctx->mask->bytes);
        free(ctx->mask);
    }
    ctx->mask = NULL;
}

/*
 * Releases every scratch buffer a render allocated. The pixel buffer is not
 * touched: the caller owns it on success and frees it on failure. When
 * execution stopped inside a still-open transparency group, ctx->pixels is
 * restored to the caller-owned base buffer before the group buffers go away.
 */
QW_PDF_RASTER_LOCAL void qw_raster_ctx_release(RasterCtx *ctx) {
    size_t i;

    while (ctx->save_depth > 0u) {
        RasterState *state = &ctx->saves[--ctx->save_depth];
        free(state->clip);
        state->clip = NULL;
        qw_raster_mask_release(ctx);
        ctx->mask = state->mask;
        state->mask = NULL;
    }
    free(ctx->path);
    ctx->path = NULL;
    ctx->path_count = 0u;
    ctx->path_capacity = 0u;
    free(ctx->clip);
    ctx->clip = NULL;
    free(ctx->paint_mask);
    ctx->paint_mask = NULL;
    free(ctx->text_clip);
    ctx->text_clip = NULL;
    qw_raster_mask_release(ctx);
    /* Recover the caller-owned buffer when execution stopped inside a group. */
    if (ctx->group_depth != 0u) ctx->pixels = ctx->group_parent[0];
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

/* Cooperative cancellation: polls the token bound to the active operation and
 * latches the result on the raster context so inner loops unwind quickly. */
QW_PDF_RASTER_LOCAL int qw_raster_cancelled(RasterCtx *ctx) {
    if (ctx->cancelled) {
        return 1;
    }
    if (qw_pdf_view_cancel_poll()) {
        ctx->cancelled = 1;
    }
    return ctx->cancelled;
}

QW_PDF_RASTER_LOCAL void qw_raster_save_state(RasterCtx *ctx) {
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
        } else {
            ctx->oom = 1;
        }
    }
}

QW_PDF_RASTER_LOCAL void qw_raster_restore_state(RasterCtx *ctx) {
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
    state->mask = NULL;
    free(ctx->clip);
    ctx->clip = state->clip;
    state->clip = NULL;
    if (!state->has_clip) {
        free(ctx->clip);
        ctx->clip = NULL;
    }
}

QW_PDF_RASTER_LOCAL void qw_raster_group_begin(RasterCtx *ctx, int isolated,
                                               int knockout) {
    size_t bytes = (size_t)ctx->width * (size_t)ctx->height * 4u;
    size_t i;
    uint8_t *buffer;
    if (ctx->group_depth >= 8u || bytes == 0u) {
        return;
    }
    if (isolated) {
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
    ctx->group_stroke_alpha[ctx->group_depth] = ctx->stroke_alpha;
    ctx->group_blend[ctx->group_depth] = ctx->blend_mode;
    ctx->group_isolated[ctx->group_depth] = isolated;
    ctx->fill_alpha = ctx->stroke_alpha = 1.0;
    ctx->blend_mode = QW_PDF_BLEND_NORMAL;
    ctx->group_buffers[ctx->group_depth] = buffer;
    ctx->group_backdrops[ctx->group_depth] = NULL;
    ctx->group_knockout[ctx->group_depth] = 0;
    if (knockout) {
        uint8_t *backdrop = (uint8_t *)malloc(bytes);
        if (backdrop != NULL) {
            if (isolated) {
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

QW_PDF_RASTER_LOCAL void qw_raster_group_end(RasterCtx *ctx) {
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
    ctx->stroke_alpha = ctx->group_stroke_alpha[ctx->group_depth];
    ctx->blend_mode = ctx->group_blend[ctx->group_depth];
    count = (size_t)ctx->width * (size_t)ctx->height;
    for (i = 0u; i < count; ++i) {
        if ((i & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) break;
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

QW_PDF_RASTER_LOCAL int qw_raster_knockout_active(const RasterCtx *ctx) {
    return ctx->group_depth > 0u &&
           ctx->group_knockout[ctx->group_depth - 1u] &&
           ctx->group_backdrops[ctx->group_depth - 1u] != NULL;
}

QW_PDF_RASTER_LOCAL uint8_t *qw_raster_knockout_begin(RasterCtx *ctx) {
    size_t bytes = (size_t)ctx->width * (size_t)ctx->height * 4u;
    uint8_t *layer = (uint8_t *)calloc(bytes, 1u);
    if (layer == NULL) {
        ctx->oom = 1;
        return NULL;
    }
    ctx->pixels = layer;
    return layer;
}

QW_PDF_RASTER_LOCAL void qw_raster_knockout_end(RasterCtx *ctx,
                                                uint8_t *layer) {
    size_t i;
    size_t count = (size_t)ctx->width * (size_t)ctx->height;
    const uint8_t *backdrop = ctx->group_backdrops[ctx->group_depth - 1u];
    uint8_t *target = ctx->group_buffers[ctx->group_depth - 1u];
    for (i = 0u; i < count; ++i) {
        if ((i & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) break;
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
                               size_t begin, size_t end, size_t *pattern_work) {
    QwStatus status = QW_STATUS_OK;
    const QwPdfRenderOp *pending_clip = NULL;
    size_t i, next_pattern = 0;
    for (i = begin; i < end; ++i) {
        const QwPdfRenderOp *op;
        /* Cell definitions share the op array but never paint at the
         * definition site. The producer emits non-overlapping ranges in
         * stream order, including definitions in mask substreams. */
        while (next_pattern < list->pattern_count &&
               list->patterns[next_pattern].first_op <= i) {
            const QwPdfRenderPattern *cell = &list->patterns[next_pattern++];
            if ((next_pattern & 255u) == 0u && qw_raster_cancelled(ctx))
                return QW_STATUS_ERR_CANCELLED;
            if (cell->first_op > list->op_count ||
                cell->op_count > list->op_count - cell->first_op)
                return QW_STATUS_ERR_UNSUPPORTED;
            if (i == cell->first_op && cell->op_count) {
                if (cell->op_count > end - i) return QW_STATUS_ERR_UNSUPPORTED;
                i += cell->op_count;
            }
        }
        if (i >= end) break;
        op = &list->ops[i];
        if (qw_raster_cancelled(ctx)) {
            status = QW_STATUS_ERR_CANCELLED;
            break;
        }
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
            if (list->pattern_count && op->data.paint.pattern_index >= 0)
                status = qw_raster_pattern_fill(ctx, list, op, pattern_work);
            else
                qw_raster_paint(ctx, op, op->data.paint.rule, ctx->fill,
                                ctx->fill_alpha, 0);
            if (ko != NULL) qw_raster_knockout_end(ctx, ko);
            break;
        }
        case QW_PDF_RENDER_OP_CLIP:
            pending_clip = op;
            break;
        case QW_PDF_RENDER_OP_END_PATH:
            qw_raster_reset_path(ctx);
            break;
        case QW_PDF_RENDER_OP_SAVE:
            qw_raster_save_state(ctx);
            break;
        case QW_PDF_RENDER_OP_RESTORE:
            qw_raster_restore_state(ctx);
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
            qw_raster_group_begin(ctx, op->data.group.isolated,
                                  op->data.group.knockout);
            break;
        case QW_PDF_RENDER_OP_GROUP_END:
            qw_raster_group_end(ctx);
            break;
        case QW_PDF_RENDER_OP_SOFT_MASK_BEGIN: {
            size_t mask_end = i + 1u;
            size_t mask_depth = 1u;
            RasterCtx mask_ctx;
            uint8_t *mask_bytes;
            int luminosity = op->data.soft_mask.luminosity;
            while (mask_end < end && mask_depth > 0u) {
                uint32_t kind = list->ops[mask_end].kind;
                if (kind == QW_PDF_RENDER_OP_SOFT_MASK_BEGIN) {
                    ++mask_depth;
                } else if (kind == QW_PDF_RENDER_OP_SOFT_MASK_END) {
                    --mask_depth;
                }
                if (mask_depth == 0u) break;
                ++mask_end;
            }
            mask_ctx = *ctx;
            mask_ctx.pixels = (uint8_t *)calloc(
                (size_t)ctx->width * (size_t)ctx->height * 4u, 1u);
            /* The outer clip is applied when painting with this mask.
             * Its storage and the outer groups belong to the parent. */
            mask_ctx.clip = NULL;
            mask_ctx.group_depth = 0u;
            memset(mask_ctx.group_buffers, 0, sizeof(mask_ctx.group_buffers));
            memset(mask_ctx.group_backdrops, 0,
                   sizeof(mask_ctx.group_backdrops));
            mask_ctx.path = NULL;
            mask_ctx.path_count = 0u;
            mask_ctx.path_capacity = 0u;
            mask_ctx.paint_mask = NULL;
            mask_ctx.glyph = NULL;
            mask_ctx.text_clip = NULL;
            mask_ctx.mask = NULL;
            mask_ctx.subpath_start = 0u;
            mask_ctx.has_subpath = 0;
            mask_ctx.save_depth = 0u;
            mask_ctx.applied = 0u;
            mask_ctx.skipped = 0u;
            mask_ctx.oom = 0;
            mask_ctx.cancelled = ctx->cancelled;
            if (mask_ctx.pixels != NULL) {
                size_t p;
                for (p = 0u; p < (size_t)ctx->width * (size_t)ctx->height;
                     ++p) {
                    if ((p & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) break;
                    mask_ctx.pixels[p * 4u] = 255u;
                    mask_ctx.pixels[p * 4u + 1u] = 255u;
                    mask_ctx.pixels[p * 4u + 2u] = 255u;
                }
                status = qw_raster_exec(&mask_ctx, list, i + 1u, mask_end,
                                        pattern_work);
                ctx->skipped += mask_ctx.skipped;
                if (mask_ctx.cancelled) ctx->cancelled = 1;
                if (status != QW_STATUS_OK) {
                    qw_raster_ctx_release(&mask_ctx);
                    free(mask_ctx.pixels);
                    return status;
                }
                while (mask_ctx.group_depth != 0u)
                    qw_raster_group_end(&mask_ctx);
                if (qw_raster_cancelled(ctx) || mask_ctx.cancelled) {
                    ctx->cancelled = 1;
                    qw_raster_ctx_release(&mask_ctx);
                    free(mask_ctx.pixels);
                    return QW_STATUS_ERR_CANCELLED;
                }
                mask_bytes = (uint8_t *)malloc(
                    (size_t)ctx->width * (size_t)ctx->height);
                if (mask_bytes != NULL) {
                    size_t m;
                    for (m = 0u;
                         m < (size_t)ctx->width * (size_t)ctx->height;
                         ++m) {
                        if ((m & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) break;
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
                } else {
                    ctx->oom = 1;
                }
            } else {
                ctx->oom = 1;
            }
            qw_raster_ctx_release(&mask_ctx);
            free(mask_ctx.pixels);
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
            if (list->pattern_count && op->data.paint.pattern_index >= 0)
                status = QW_STATUS_ERR_UNSUPPORTED;
            else
                qw_raster_stroke(ctx, op);
            if (ko != NULL) qw_raster_knockout_end(ctx, ko);
            break;
        }
        default:
            ++ctx->skipped;
            break;
        }
        if (ctx->oom) return QW_STATUS_ERR_OUT_OF_MEMORY;
        if (status != QW_STATUS_OK) break;
        /* W/W* takes effect after the path is painted. B/b emits a consecutive
         * fill and stroke that share the original path. */
        if (op->kind == QW_PDF_RENDER_OP_CLIP ||
            op->kind == QW_PDF_RENDER_OP_FILL ||
            op->kind == QW_PDF_RENDER_OP_STROKE) {
            if (i + 1u < end &&
                ((op->kind == QW_PDF_RENDER_OP_CLIP &&
                  list->ops[i + 1u].kind == QW_PDF_RENDER_OP_FILL) ||
                 (op->kind != QW_PDF_RENDER_OP_STROKE &&
                  list->ops[i + 1u].kind == QW_PDF_RENDER_OP_STROKE)))
                continue;
            if (pending_clip) {
                qw_raster_clip(ctx, pending_clip,
                               pending_clip->data.paint.rule);
                pending_clip = NULL;
                if (ctx->oom) return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            qw_raster_reset_path(ctx);
        }
    }
    return ctx->cancelled ? QW_STATUS_ERR_CANCELLED : status;
}

/* Maps a user-space rectangle through the page rotation and returns the
 * rotated-space extent plus the origin used by the device mapping. */
static void qw_raster_rotated_rect(const QwPdfViewPageInfo *info, int rotation,
                                   double rect_x0, double rect_y0,
                                   double rect_x1, double rect_y1,
                                   double *out_width, double *out_height,
                                   double *out_x0, double *out_y1) {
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
            rx = cy[k] - info->crop_box.y0;
            ry = info->crop_box.x1 - cx[k];
        } else if (rotation == 180) {
            rx = info->crop_box.x1 - cx[k];
            ry = info->crop_box.y1 - cy[k];
        } else if (rotation == 270) {
            rx = info->crop_box.y1 - cy[k];
            ry = cx[k] - info->crop_box.x0;
        }
        if (k == 0 || rx < rx0) rx0 = rx;
        if (k == 0 || rx > rx1) rx1 = rx;
        if (k == 0 || ry < ry0) ry0 = ry;
        if (k == 0 || ry > ry1) ry1 = ry;
    }
    *out_width = rx1 - rx0;
    *out_height = ry1 - ry0;
    *out_x0 = rx0;
    *out_y1 = ry1;
}

static void qw_raster_fill_text_diagnostics(QwPdfRasterDiagnostics *diag,
                                            const QwPdfViewLayout *layout) {
    const QwPdfLayoutSnapshot *snapshot = qw_pdf_view_layout_snapshot(layout);
    QwPdfLayoutInfo info;
    uint32_t i;
    if (snapshot == NULL)
        return;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    if (qw_pdf_layout_snapshot_info(snapshot, &info) != QW_STATUS_OK)
        return;
    diag->flags |= QW_PDF_RASTER_DIAG_FLAG_TEXT_LAYOUT;
    diag->text_clusters_total = info.cluster_count;
    diag->text_glyphs_total = info.glyph_count;
    for (i = 0u; i < info.cluster_count; ++i) {
        const QwPdfLayoutCluster *cluster =
            qw_pdf_layout_cluster(snapshot, i);
        if (cluster == NULL)
            continue;
        switch (cluster->visibility) {
        case QW_PDF_LAYOUT_VISIBILITY_INVISIBLE:
            ++diag->text_clusters_invisible;
            break;
        case QW_PDF_LAYOUT_VISIBILITY_BLANK:
            ++diag->text_clusters_blank;
            break;
        case QW_PDF_LAYOUT_VISIBILITY_SEMANTIC_ONLY:
            ++diag->text_clusters_semantic_only;
            break;
        case QW_PDF_LAYOUT_VISIBILITY_UNKNOWN:
            ++diag->text_clusters_unknown_visibility;
            break;
        default:
            break;
        }
    }
    for (i = 0u; i < info.glyph_count; ++i) {
        const QwPdfLayoutGlyph *glyph = qw_pdf_layout_glyph(snapshot, i);
        if (glyph == NULL)
            continue;
        if (glyph->unicode_count == 0u ||
            glyph->mapping_source == QW_PDF_LAYOUT_MAP_NONE ||
            (glyph->flags & QW_PDF_LAYOUT_GLYPH_FLAG_UNMAPPED) != 0u)
            ++diag->text_glyphs_unmapped;
    }
}

QwStatus qw_pdf_raster_page_impl(const QwPdfViewDoc *doc, size_t index,
                                 int legacy_purpose, QwPdfPurpose purpose,
                                 const QwPdfRasterOptions *options,
                                 QwPdfRasterImage *out_image,
                                 QwPdfRasterDiagnostics *out_diag) {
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

    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(*out_diag));
        out_diag->struct_size = sizeof(*out_diag);
        out_diag->purpose = purpose;
    }
    if (doc == NULL || out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_image, 0, sizeof(*out_image));
    if (qw_pdf_view_cancel_poll()) {
        return QW_STATUS_ERR_CANCELLED;
    }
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
        double band_off_x = 0.0;
        double band_off_y = 0.0;
        int device_width;
        int device_height;
        int truncated = 0;
        int rotation = info.rotation;

        if (options->has_device_rect) {
            /* Device-aligned band: the extent comes from the integer device
             * rectangle and the page mapping keeps the full-page origin; the
             * band origin is subtracted in device space, so every coordinate
             * is the full-page coordinate minus an integer. A band is
             * therefore byte-identical to the corresponding full-page crop,
             * even at fractional scales and rotated /UserUnit pages. */
            double full_width = 0.0, full_height = 0.0;
            double uu = info.user_unit > 0.0 ? info.user_unit : 1.0;
            int full_w = 0, full_h = 0, dummy_truncated = 0;
            int band_x0, band_y0, band_x1, band_y1;

            qw_raster_rotated_rect(&info, rotation, info.crop_box.x0,
                                   info.crop_box.y0, info.crop_box.x1,
                                   info.crop_box.y1, &full_width, &full_height,
                                   &page_x0, &page_y1);
            status = qw_raster_plan_extent(full_width, full_height, scale, uu,
                                           SIZE_MAX, 0, &full_w, &full_h,
                                           &dummy_truncated);
            if (status != QW_STATUS_OK)
                return status;
            band_x0 = options->device_x0 < 0 ? 0 : options->device_x0;
            band_y0 = options->device_y0 < 0 ? 0 : options->device_y0;
            band_x1 = options->device_x1 > full_w ? full_w
                                                  : options->device_x1;
            band_y1 = options->device_y1 > full_h ? full_h
                                                  : options->device_y1;
            if (band_x1 <= band_x0 || band_y1 <= band_y0)
                return QW_STATUS_ERR_INVALID_ARGUMENT;
            status = qw_raster_plan_device_extent(
                band_x1 - band_x0, band_y1 - band_y0, max_pixels,
                options->allow_truncated, &device_width, &device_height,
                &truncated);
            if (status != QW_STATUS_OK)
                return status;
            band_off_x = (double)band_x0;
            band_off_y = (double)band_y0;
        } else {
        if (options->has_viewport) {
            rect_x0 = options->viewport_x0;
            rect_y0 = options->viewport_y0;
            rect_x1 = options->viewport_x1;
            rect_y1 = options->viewport_y1;
        }
        qw_raster_rotated_rect(&info, rotation, rect_x0, rect_y0, rect_x1,
                               rect_y1, &width, &height, &page_x0, &page_y1);
        status = qw_raster_plan_extent(width, height, scale, info.user_unit,
                                       max_pixels, options->allow_truncated,
                                       &device_width, &device_height,
                                       &truncated);
        if (status != QW_STATUS_OK) {
            return status;
        }
        }
        pixels = (size_t)device_width * (size_t)device_height;
        memset(&ctx, 0, sizeof(ctx));
        ctx.width = device_width;
        ctx.height = device_height;
        ctx.scale = scale * (info.user_unit > 0.0 ? info.user_unit : 1.0);
        ctx.x0 = page_x0;
        ctx.y1 = page_y1;
        ctx.device_offset_x = band_off_x;
        ctx.device_offset_y = band_off_y;
        if (qw_pdf_view_cancel_poll()) {
            return QW_STATUS_ERR_CANCELLED;
        }
        ctx.pixels = (uint8_t *)malloc(pixels * 4u);
        if (ctx.pixels == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < pixels; ++i) {
            uint8_t *pixel = ctx.pixels + i * 4u;
            if ((i & 0xFFFFu) == 0u && qw_pdf_view_cancel_poll()) {
                qw_raster_ctx_release(&ctx);
                free(ctx.pixels);
                return QW_STATUS_ERR_CANCELLED;
            }
            pixel[0] = (uint8_t)(background & 0xffu);
            pixel[1] = (uint8_t)((background >> 8) & 0xffu);
            pixel[2] = (uint8_t)((background >> 16) & 0xffu);
            pixel[3] = (uint8_t)((background >> 24) & 0xffu);
        }
        ctx.line_width = 1.0;
        ctx.fill_alpha = 1.0;
        ctx.stroke_alpha = 1.0;
        ctx.diag = out_diag;
        ctx.doc = doc;
        ctx.page_index = index;
        qw_glyph_cache_begin(doc);
        memset(&list, 0, sizeof(list));
        if (legacy_purpose) {
            status = qw_pdf_render_page((QwPdfViewDoc *)doc, index, &list);
        } else {
            QwPdfRenderDiagnostics render_diag;
            memset(&render_diag, 0, sizeof(render_diag));
            status = qw_pdf_render_page_for_purpose(
                (QwPdfViewDoc *)doc, index, purpose, &list, &render_diag);
            if (status == QW_STATUS_OK && out_diag != NULL) {
                out_diag->purpose = purpose;
                out_diag->flags |= QW_PDF_RASTER_DIAG_FLAG_PURPOSE_APPLIED;
                out_diag->annotations_missing_appearance =
                    render_diag.annotations_missing_appearance;
                out_diag->widgets_missing_appearance =
                    render_diag.widgets_missing_appearance;
                out_diag->needs_appearances =
                    render_diag.needs_appearances;
                if (render_diag.annotations_missing_appearance > 0u) {
                    out_diag->flags |=
                        QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE;
                }
                if (render_diag.needs_appearances) {
                    out_diag->flags |=
                        QW_PDF_RASTER_DIAG_FLAG_NEEDS_APPEARANCES;
                }
            }
        }
        if (status != QW_STATUS_OK) {
            qw_pdf_display_list_free(&list);
            qw_raster_ctx_release(&ctx);
            free(ctx.pixels);
            return status;
        }
        if (out_diag != NULL && list.layout != NULL)
            qw_raster_fill_text_diagnostics(out_diag, list.layout);
        {
            int graphics_handled = 0;
#ifdef QUIREWISE_PDF_USE_GRAPHICS
            if (status == QW_STATUS_OK) {
                QwStatus graphics_status =
                    qw_raster_graphics_attempt(&ctx, &list);
                if (graphics_status != QW_STATUS_ERR_UNSUPPORTED) {
                    status = graphics_status;
                    graphics_handled = 1;
                }
            }
#endif
            if (!graphics_handled && status == QW_STATUS_OK) {
                size_t pattern_work = 0u;
                status = qw_raster_exec(&ctx, &list, 0u, list.op_count,
                                        &pattern_work);
            }
        }
        qw_pdf_display_list_free(&list);
        if (status != QW_STATUS_OK) {
            qw_raster_ctx_release(&ctx);
            free(ctx.pixels);
            return status;
        }
        while (ctx.group_depth != 0u) {
            qw_raster_group_end(&ctx);
        }
        if (qw_raster_cancelled(&ctx)) {
            qw_raster_ctx_release(&ctx);
            free(ctx.pixels);
            return QW_STATUS_ERR_CANCELLED;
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
