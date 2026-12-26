/*
 * Optional production consumer of Quirewise::Graphics display lists.
 *
 * When Graphics is enabled, a supported PDF display list is translated into
 * the independent QgrDisplayList by the internal single-source Render adapter
 * (pdf_render_graphics_adapter.c, exposed through the public Render API) and
 * rasterized by replaying its resolved
 * commands into the existing RasterCtx primitives. Translation happens
 * before any pixel mutation; unsupported pages return ERR_UNSUPPORTED and the
 * caller falls back to the legacy PDF op executor with the context untouched.
 *
 * Supported subset: save/restore, transform state, solid fill/stroke colours,
 * line width, fill/stroke alpha, the 16 blend modes, path primitives, solid
 * fill/stroke, clip/end-path, images, axial/radial gradient resources,
 * Gouraud mesh resources, soft-mask scopes nested up to 16 levels and
 * isolated/knockout transparency-group scopes nested up to 8 levels. Text,
 * patterns, unknown blend modes, unbalanced state and deeper scopes fall back.
 */
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "pdf_raster_private.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

#if defined(_MSC_VER)
#define QW_RASTER_GRAPHICS_TLS __declspec(thread)
#else
#define QW_RASTER_GRAPHICS_TLS _Thread_local
#endif

typedef struct QwRasterGraphicsCounters {
    uint64_t attempts;
    uint64_t accepted;
    uint64_t fallbacks;
    size_t commands;
    size_t images;
    size_t borrowed_images;
    int disabled;
} QwRasterGraphicsCounters;

static QW_RASTER_GRAPHICS_TLS QwRasterGraphicsCounters
    qw_graphics_counters;

static QwPdfRenderMatrix graphics_matrix(const QgrMatrix *matrix) {
    QwPdfRenderMatrix result;
    result.a = matrix->a;
    result.b = matrix->b;
    result.c = matrix->c;
    result.d = matrix->d;
    result.e = matrix->e;
    result.f = matrix->f;
    return result;
}

static int graphics_command_supported(uint32_t kind) {
    return (kind >= QGR_COMMAND_MOVE_TO &&
            kind <= QGR_COMMAND_STROKE_PATTERN) ||
           kind == QGR_COMMAND_GROUP_BEGIN || kind == QGR_COMMAND_GROUP_END ||
           kind == QGR_COMMAND_DRAW_GLYPHS;
}

#define QW_RASTER_GRAPHICS_MAX_GROUP_DEPTH 8u
/* Generic text replay is the product default. Tests may still disable it
 * through the private switch to observe the whole-page fallback path. */
static QW_RASTER_GRAPHICS_TLS int qw_graphics_text_enabled = 1;

static QwStatus replay_graphics_range(RasterCtx *ctx,
                                      const QgrDisplayList *graphics,
                                      QwPdfRenderImageEntry *views,
                                      size_t begin, size_t end) {
    QwPdfDisplayList image_list;
    QwPdfRenderOp pending_clip;
    int has_pending_clip = 0;
    size_t i;
    QwStatus result = QW_STATUS_OK;

    memset(&image_list, 0, sizeof(image_list));
    image_list.images = views;
    image_list.image_count = qgr_display_list_image_count(graphics);
    memset(&pending_clip, 0, sizeof(pending_clip));

    for (i = begin; i < end; ++i) {
        const QgrDisplayCommand *command =
            qgr_display_list_command_at(graphics, i);
        QwPdfRenderOp op;
        memset(&op, 0, sizeof(op));
        op.size = (uint32_t)sizeof(op);
        op.ctm = graphics_matrix(&command->matrix);
        if (qw_raster_cancelled(ctx)) {
            result = QW_STATUS_ERR_CANCELLED;
            break;
        }
        switch (command->kind) {
        case QGR_COMMAND_SOFT_MASK_BEGIN: {
            size_t mask_end = i + 1u;
            size_t mask_depth = 1u;
            RasterCtx mask_ctx;
            uint8_t *mask_bytes;
            QwStatus mask_status;
            int luminosity = command->data.soft_mask.luminosity ? 1 : 0;
            size_t p, m;

            if (has_pending_clip) {
                qw_raster_clip(ctx, &pending_clip,
                               pending_clip.data.paint.rule);
                has_pending_clip = 0;
                qw_raster_reset_path(ctx);
                if (ctx->oom) {
                    result = QW_STATUS_ERR_OUT_OF_MEMORY;
                    break;
                }
            }
            while (mask_end < end && mask_depth > 0u) {
                uint32_t kind =
                    qgr_display_list_command_at(graphics, mask_end)->kind;
                if (kind == QGR_COMMAND_SOFT_MASK_BEGIN) {
                    ++mask_depth;
                } else if (kind == QGR_COMMAND_SOFT_MASK_END) {
                    --mask_depth;
                }
                if (mask_depth == 0u) break;
                ++mask_end;
            }
            if (mask_end >= end) {
                result = QW_STATUS_ERR_UNSUPPORTED;
                break;
            }
            mask_ctx = *ctx;
            mask_ctx.pixels = (uint8_t *)calloc(
                (size_t)ctx->width * (size_t)ctx->height * 4u, 1u);
            /* Match the legacy executor: the outer clip is applied when the
             * resulting mask is consumed; parent-owned storage is not freed
             * by releasing mask_ctx. */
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
                for (p = 0u;
                     p < (size_t)ctx->width * (size_t)ctx->height; ++p) {
                    if ((p & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) {
                        break;
                    }
                    mask_ctx.pixels[p * 4u] = 255u;
                    mask_ctx.pixels[p * 4u + 1u] = 255u;
                    mask_ctx.pixels[p * 4u + 2u] = 255u;
                }
                mask_status = replay_graphics_range(
                    &mask_ctx, graphics, views, i + 1u, mask_end);
                ctx->skipped += mask_ctx.skipped;
                if (mask_ctx.cancelled) ctx->cancelled = 1;
                if (mask_status != QW_STATUS_OK) {
                    qw_raster_ctx_release(&mask_ctx);
                    free(mask_ctx.pixels);
                    return mask_status;
                }
                if (qw_raster_cancelled(ctx) || mask_ctx.cancelled) {
                    ctx->cancelled = 1;
                    qw_raster_ctx_release(&mask_ctx);
                    free(mask_ctx.pixels);
                    return QW_STATUS_ERR_CANCELLED;
                }
                mask_bytes = (uint8_t *)malloc(
                    (size_t)ctx->width * (size_t)ctx->height);
                if (mask_bytes != NULL) {
                    for (m = 0u;
                         m < (size_t)ctx->width * (size_t)ctx->height; ++m) {
                        if ((m & 0xFFFFu) == 0u &&
                            qw_raster_cancelled(ctx)) {
                            break;
                        }
                        {
                            const uint8_t *px = mask_ctx.pixels + m * 4u;
                            if (luminosity) {
                                mask_bytes[m] = (uint8_t)(
                                    ((uint32_t)px[0] * 30u +
                                     (uint32_t)px[1] * 59u +
                                     (uint32_t)px[2] * 11u) / 100u);
                            } else {
                                mask_bytes[m] = px[3];
                            }
                        }
                    }
                    {
                        RasterMask *mask =
                            (RasterMask *)calloc(1u, sizeof(RasterMask));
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
        case QGR_COMMAND_SOFT_MASK_END:
            break;
        case QGR_COMMAND_GROUP_BEGIN:
            /* The legacy transaction composites the finished group with the
             * alpha/blend in effect when the group began; restore that
             * snapshot into the context before beginning the transaction. */
            ctx->fill_alpha = command->data.group.fill_alpha;
            ctx->stroke_alpha = command->data.group.stroke_alpha;
            ctx->blend_mode = command->data.group.blend_mode;
            qw_raster_group_begin(ctx, command->data.group.isolated,
                                  command->data.group.knockout);
            break;
        case QGR_COMMAND_GROUP_END:
            qw_raster_group_end(ctx);
            break;
        case QGR_COMMAND_SAVE:
            qw_raster_save_state(ctx);
            break;
        case QGR_COMMAND_RESTORE:
            qw_raster_restore_state(ctx);
            break;
        case QGR_COMMAND_MOVE_TO:
            op.kind = QW_PDF_RENDER_OP_MOVE_TO;
            ctx->has_subpath = 1;
            ctx->subpath_start = ctx->path_count;
            if (!qw_raster_push(ctx, command->data.point.x,
                                command->data.point.y)) {
                result = QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            break;
        case QGR_COMMAND_LINE_TO:
            op.kind = QW_PDF_RENDER_OP_LINE_TO;
            if (!qw_raster_push(ctx, command->data.point.x,
                                command->data.point.y)) {
                result = QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            break;
        case QGR_COMMAND_CURVE_TO: {
            RasterPoint last;
            op.kind = QW_PDF_RENDER_OP_CURVE_TO;
            if (ctx->path_count == 0u) break;
            last = ctx->path[ctx->path_count - 1u];
            qw_raster_flatten_curve(ctx, &op.ctm, last.x, last.y,
                                    command->data.curve.x1,
                                    command->data.curve.y1,
                                    command->data.curve.x2,
                                    command->data.curve.y2,
                                    command->data.curve.x3,
                                    command->data.curve.y3, 0);
            break;
        }
        case QGR_COMMAND_CLOSE_PATH:
            op.kind = QW_PDF_RENDER_OP_CLOSE_PATH;
            if (ctx->has_subpath) {
                (void)qw_raster_push(ctx,
                                     ctx->path[ctx->subpath_start].x,
                                     ctx->path[ctx->subpath_start].y);
            }
            break;
        case QGR_COMMAND_RECT:
            op.kind = QW_PDF_RENDER_OP_RECT;
            ctx->has_subpath = 1;
            ctx->subpath_start = ctx->path_count;
            (void)qw_raster_push(ctx, command->data.rect.x,
                                 command->data.rect.y);
            (void)qw_raster_push(ctx,
                                 command->data.rect.x + command->data.rect.width,
                                 command->data.rect.y);
            (void)qw_raster_push(ctx,
                                 command->data.rect.x + command->data.rect.width,
                                 command->data.rect.y +
                                     command->data.rect.height);
            (void)qw_raster_push(
                ctx, command->data.rect.x,
                command->data.rect.y + command->data.rect.height);
            (void)qw_raster_push(ctx, command->data.rect.x,
                                 command->data.rect.y);
            break;
        case QGR_COMMAND_FILL: {
            const double rgb[3] = {command->data.fill.r,
                                   command->data.fill.g,
                                   command->data.fill.b};
            uint8_t *ko = qw_raster_knockout_active(ctx)
                              ? qw_raster_knockout_begin(ctx)
                              : NULL;
            op.kind = QW_PDF_RENDER_OP_FILL;
            op.data.paint.rule = command->data.fill.rule;
            ctx->fill[0] = rgb[0];
            ctx->fill[1] = rgb[1];
            ctx->fill[2] = rgb[2];
            ctx->fill_alpha = command->data.fill.alpha;
            ctx->blend_mode = command->data.fill.blend_mode;
            qw_raster_paint(ctx, &op, command->data.fill.rule, ctx->fill,
                            ctx->fill_alpha, 0);
            if (ko != NULL) qw_raster_knockout_end(ctx, ko);
            break;
        }
        case QGR_COMMAND_STROKE: {
            uint8_t *ko = qw_raster_knockout_active(ctx)
                              ? qw_raster_knockout_begin(ctx)
                              : NULL;
            op.kind = QW_PDF_RENDER_OP_STROKE;
            ctx->stroke[0] = command->data.stroke.r;
            ctx->stroke[1] = command->data.stroke.g;
            ctx->stroke[2] = command->data.stroke.b;
            ctx->line_width = command->data.stroke.width;
            ctx->stroke_alpha = command->data.stroke.alpha;
            ctx->blend_mode = command->data.stroke.blend_mode;
            qw_raster_stroke(ctx, &op);
            if (ko != NULL) qw_raster_knockout_end(ctx, ko);
            break;
        }
        case QGR_COMMAND_CLIP:
            op.kind = QW_PDF_RENDER_OP_CLIP;
            op.data.paint.rule = command->data.clip.rule;
            pending_clip = op;
            has_pending_clip = 1;
            break;
        case QGR_COMMAND_END_PATH:
            qw_raster_reset_path(ctx);
            break;
        case QGR_COMMAND_DRAW_IMAGE: {
            uint8_t *ko = qw_raster_knockout_active(ctx)
                              ? qw_raster_knockout_begin(ctx)
                              : NULL;
            op.kind = QW_PDF_RENDER_OP_IMAGE;
            op.data.image.image_index = command->data.image.image_index;
            op.data.image.x = command->data.image.x;
            op.data.image.y = command->data.image.y;
            op.data.image.width = command->data.image.width;
            op.data.image.height = command->data.image.height;
            ctx->fill_alpha = command->data.image.alpha;
            ctx->blend_mode = command->data.image.blend_mode;
            qw_raster_image(ctx, &op, &image_list);
            if (ko != NULL) qw_raster_knockout_end(ctx, ko);
            break;
        }
        case QGR_COMMAND_DRAW_GRADIENT: {
            const QgrGradientResource *gradient =
                qgr_display_list_gradient_at(
                    graphics, command->data.gradient.gradient_index);
            QwPdfDisplayList gradient_list;
            QwPdfRenderRamp ramp;
            memset(&gradient_list, 0, sizeof(gradient_list));
            memset(&ramp, 0, sizeof(ramp));
            if (gradient->stop_count > 0u) {
                gradient_list.stops = (QwPdfRenderStop *)(void *)
                    gradient->stops;
                gradient_list.stop_count = gradient->stop_count;
                ramp.stop_count = (uint32_t)gradient->stop_count;
                gradient_list.ramps = &ramp;
                gradient_list.ramp_count = 1u;
            }
            ctx->fill_alpha = command->data.gradient.alpha;
            ctx->blend_mode = command->data.gradient.blend_mode;
            if (gradient->kind == QGR_GRADIENT_AXIAL) {
                op.kind = QW_PDF_RENDER_OP_SHADING_AXIAL;
                op.data.shading.x0 = gradient->x0;
                op.data.shading.y0 = gradient->y0;
                op.data.shading.x1 = gradient->x1;
                op.data.shading.y1 = gradient->y1;
                op.data.shading.r0 = gradient->c0[0];
                op.data.shading.g0 = gradient->c0[1];
                op.data.shading.b0 = gradient->c0[2];
                op.data.shading.r1 = gradient->c1[0];
                op.data.shading.g1 = gradient->c1[1];
                op.data.shading.b1 = gradient->c1[2];
                op.data.shading.exponent = gradient->exponent;
                op.data.shading.extend0 = gradient->extend0;
                op.data.shading.extend1 = gradient->extend1;
                op.data.shading.ramp_index =
                    gradient->stop_count > 0u ? 0u : UINT32_MAX;
                qw_raster_axial(ctx, &op, &gradient_list);
            } else {
                op.kind = QW_PDF_RENDER_OP_SHADING_RADIAL;
                op.data.shading_radial.x0 = gradient->x0;
                op.data.shading_radial.y0 = gradient->y0;
                op.data.shading_radial.radius0 = gradient->r0;
                op.data.shading_radial.x1 = gradient->x1;
                op.data.shading_radial.y1 = gradient->y1;
                op.data.shading_radial.radius1 = gradient->r1;
                op.data.shading_radial.r0 = gradient->c0[0];
                op.data.shading_radial.g0 = gradient->c0[1];
                op.data.shading_radial.b0 = gradient->c0[2];
                op.data.shading_radial.r1 = gradient->c1[0];
                op.data.shading_radial.g1 = gradient->c1[1];
                op.data.shading_radial.b1 = gradient->c1[2];
                op.data.shading_radial.exponent = gradient->exponent;
                op.data.shading_radial.extend0 = gradient->extend0;
                op.data.shading_radial.extend1 = gradient->extend1;
                op.data.shading_radial.ramp_index =
                    gradient->stop_count > 0u ? 0u : UINT32_MAX;
                qw_raster_radial(ctx, &op, &gradient_list);
            }
            break;
        }
        case QGR_COMMAND_DRAW_MESH: {
            const QgrMeshResource *mesh = qgr_display_list_mesh_at(
                graphics, command->data.mesh.mesh_index);
            QwPdfDisplayList mesh_list;
            memset(&mesh_list, 0, sizeof(mesh_list));
            mesh_list.mesh_vertices = (QwPdfRenderMeshVertex *)(void *)
                mesh->vertices;
            mesh_list.mesh_vertex_count = mesh->vertex_count;
            mesh_list.mesh_triangles = (QwPdfRenderMeshTriangle *)(void *)
                mesh->triangles;
            mesh_list.mesh_triangle_count = mesh->triangle_count;
            op.kind = QW_PDF_RENDER_OP_MESH_GOURAUD;
            op.data.mesh.first_vertex = 0u;
            op.data.mesh.vertex_count = (uint32_t)mesh->vertex_count;
            op.data.mesh.first_triangle = 0u;
            op.data.mesh.triangle_count = (uint32_t)mesh->triangle_count;
            ctx->fill_alpha = command->data.mesh.alpha;
            ctx->blend_mode = command->data.mesh.blend_mode;
            qw_raster_mesh(ctx, &op, &mesh_list);
            break;
        }
        default:
            result = QW_STATUS_ERR_UNSUPPORTED;
            break;
        }
        if (ctx->oom) {
            result = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        if (result != QW_STATUS_OK) break;
        if (op.kind == QW_PDF_RENDER_OP_CLIP ||
            op.kind == QW_PDF_RENDER_OP_FILL ||
            op.kind == QW_PDF_RENDER_OP_STROKE) {
            const QgrDisplayCommand *next =
                i + 1u < end
                    ? qgr_display_list_command_at(graphics, i + 1u)
                    : NULL;
            if (next != NULL &&
                ((op.kind == QW_PDF_RENDER_OP_CLIP &&
                  next->kind == QGR_COMMAND_FILL) ||
                 (op.kind != QW_PDF_RENDER_OP_STROKE &&
                  next->kind == QGR_COMMAND_STROKE))) {
                continue;
            }
            if (has_pending_clip) {
                qw_raster_clip(ctx, &pending_clip, pending_clip.data.paint.rule);
                has_pending_clip = 0;
                if (ctx->oom) {
                    result = QW_STATUS_ERR_OUT_OF_MEMORY;
                    break;
                }
            }
            qw_raster_reset_path(ctx);
        }
    }
    if (result == QW_STATUS_OK && qw_raster_cancelled(ctx)) {
        result = QW_STATUS_ERR_CANCELLED;
    }
    return result;
}

/*
 * Validates the finished Graphics list before the route commits to it:
 * every command kind must be replayable, gradient/mesh indices resolvable and
 * soft-mask/group scopes balanced within the Raster consumer's limits
 * (16 soft-mask levels, QW_RASTER_GRAPHICS_MAX_GROUP_DEPTH group levels).
 * A list failing this check is rejected before any pixel is touched so the
 * attempt counts as a transactional fallback.
 */
static QwStatus graphics_preflight(const QgrDisplayList *graphics,
                                   int allow_glyphs) {
    size_t command_count = qgr_display_list_command_count(graphics);
    size_t i;
    int mask_depth = 0;
    int group_depth = 0;

    for (i = 0u; i < command_count; ++i) {
        const QgrDisplayCommand *command =
            qgr_display_list_command_at(graphics, i);
        if (command == NULL || !graphics_command_supported(command->kind) ||
            (!allow_glyphs && command->kind == QGR_COMMAND_DRAW_GLYPHS)) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (command->kind == QGR_COMMAND_DRAW_GRADIENT &&
            qgr_display_list_gradient_at(
                graphics, command->data.gradient.gradient_index) == NULL) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (command->kind == QGR_COMMAND_DRAW_MESH &&
            qgr_display_list_mesh_at(
                graphics, command->data.mesh.mesh_index) == NULL) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (command->kind == QGR_COMMAND_FILL_PATTERN ||
            command->kind == QGR_COMMAND_STROKE_PATTERN) {
            const QgrPatternResource *pattern =
                qgr_display_list_pattern_at(
                    graphics, command->data.pattern.pattern_index);
            if (pattern == NULL || pattern->content == NULL ||
                !qgr_display_list_is_finished(pattern->content))
                return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (command->kind == QGR_COMMAND_SOFT_MASK_BEGIN) {
            if (mask_depth >= (int)QGR_DISPLAY_LIST_MAX_SOFT_MASK_DEPTH)
                return QW_STATUS_ERR_UNSUPPORTED;
            ++mask_depth;
        } else if (command->kind == QGR_COMMAND_SOFT_MASK_END) {
            if (mask_depth == 0) return QW_STATUS_ERR_UNSUPPORTED;
            --mask_depth;
        } else if (command->kind == QGR_COMMAND_GROUP_BEGIN) {
            if (group_depth >= (int)QW_RASTER_GRAPHICS_MAX_GROUP_DEPTH)
                return QW_STATUS_ERR_UNSUPPORTED;
            ++group_depth;
        } else if (command->kind == QGR_COMMAND_GROUP_END) {
            if (group_depth == 0) return QW_STATUS_ERR_UNSUPPORTED;
            --group_depth;
        }
    }
    if (mask_depth != 0 || group_depth != 0) return QW_STATUS_ERR_UNSUPPORTED;
    return QW_STATUS_OK;
}

static QwStatus replay_graphics(RasterCtx *ctx, const QgrDisplayList *graphics) {
    size_t command_count = qgr_display_list_command_count(graphics);
    size_t image_count = qgr_display_list_image_count(graphics);
    QwPdfRenderImageEntry *views = NULL;
    size_t i;
    QwStatus result;

    if (graphics_preflight(graphics, 0) != QW_STATUS_OK) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (image_count > 0u) {
        views = (QwPdfRenderImageEntry *)calloc(image_count, sizeof(*views));
        if (views == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
        for (i = 0u; i < image_count; ++i) {
            const QgrImageResource *resource =
                qgr_display_list_image_at(graphics, (uint32_t)i);
            views[i].data = resource->data;
            views[i].size = resource->size;
            views[i].media_type = resource->media_type;
            views[i].width = resource->width;
            views[i].height = resource->height;
            views[i].bits_per_component = resource->bits_per_component;
            views[i].color_components = resource->color_components;
            views[i].mask = resource->mask;
            views[i].mask_size = resource->mask_size;
            views[i].mask_width = resource->mask_width;
            views[i].mask_height = resource->mask_height;
            views[i].has_decode = resource->has_decode;
            memcpy(views[i].decode, resource->decode, sizeof(views[i].decode));
        }
    }
    result = replay_graphics_range(ctx, graphics, views, 0u, command_count);
    free(views);
    return result;
}

/*
 * Legacy accounting counts outer ops but neither the ops inside a soft
 * mask scope nor its END marker; the mask is evaluated in a child context.
 * Accepted Graphics pages have no other skipped ops, so mirror that
 * accounting here to keep ops_applied/ops_skipped comparable for the
 * PDF route. A standalone Graphics caller gets one applied op per command
 * from qw_pdf_raster_graphics_display() instead.
 */
static void account_pdf_ops(RasterCtx *ctx, const QwPdfDisplayList *pdf) {
    size_t applied = 0u;
    size_t oi = 0u;
    size_t next_pattern = 0u;
    while (oi < pdf->op_count) {
        while (next_pattern < pdf->pattern_count &&
               pdf->patterns[next_pattern].first_op <= oi) {
            const QwPdfRenderPattern *cell = &pdf->patterns[next_pattern++];
            if (cell->first_op > pdf->op_count ||
                cell->op_count > pdf->op_count - cell->first_op) {
                ctx->applied += applied;
                return;
            }
            if (oi >= cell->first_op &&
                oi < cell->first_op + cell->op_count) {
                oi = (size_t)cell->first_op + (size_t)cell->op_count;
            }
        }
        if (oi >= pdf->op_count) break;
        if (pdf->ops[oi].kind == QW_PDF_RENDER_OP_SOFT_MASK_BEGIN) {
            size_t close = oi + 1u;
            size_t depth = 1u;
            while (close < pdf->op_count && depth > 0u) {
                if (pdf->ops[close].kind ==
                    QW_PDF_RENDER_OP_SOFT_MASK_BEGIN) {
                    ++depth;
                } else if (pdf->ops[close].kind ==
                           QW_PDF_RENDER_OP_SOFT_MASK_END) {
                    --depth;
                }
                if (depth == 0u) break;
                ++close;
            }
            ++applied;
            if (close >= pdf->op_count) {
                applied += pdf->op_count - oi - 1u;
                break;
            }
            oi = close + 1u;
        } else {
            ++applied;
            ++oi;
        }
    }
    ctx->applied += applied;
}

QW_PDF_RASTER_LOCAL QwStatus qw_raster_graphics_attempt(
    RasterCtx *ctx, const QwPdfDisplayList *pdf) {
    QgrDisplayList *graphics = NULL;
    QwStatus status;
    void *render_ctx = NULL;
    QwRenderStatus render_status;
    QwPdfGraphicsOutlineCache cache;
    QwPdfGraphicsUnresolved unresolved;
    QwPdfRasterDiagnostics staged = {0};
    QwPdfRasterDiagnostics *diag;
    if (qw_graphics_counters.disabled || ctx == NULL || pdf == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    ++qw_graphics_counters.attempts;
    if (!qw_graphics_text_enabled) {
        size_t oi;
        for (oi = 0u; oi < pdf->op_count; ++oi) {
            if (pdf->ops[oi].kind == QW_PDF_RENDER_OP_TEXT) {
                ++qw_graphics_counters.fallbacks;
                return QW_STATUS_ERR_UNSUPPORTED;
            }
        }
    }
    qw_glyph_outline_cache_init(ctx, &cache);
    status = qw_pdf_display_list_to_graphics_ex(pdf, 1, &cache, &unresolved,
                                                &graphics);
    if (status != QW_STATUS_OK) {
        if (status == QW_STATUS_ERR_UNSUPPORTED)
            ++qw_graphics_counters.fallbacks;
        return status;
    }
    status = graphics_preflight(graphics, 1);
    if (status != QW_STATUS_OK) {
        qgr_display_list_destroy(graphics);
        if (status == QW_STATUS_ERR_UNSUPPORTED)
            ++qw_graphics_counters.fallbacks;
        return status;
    }
    /* Do not publish partial glyph counts when replay fails or falls back. */
    diag = ctx->diag;
    if (diag) ctx->diag = &staged;
    status = qw_raster_render_backend_attach(ctx, graphics, &render_ctx);
    if (status == QW_STATUS_ERR_UNSUPPORTED)
        ++qw_graphics_counters.fallbacks;
    if (status == QW_STATUS_OK && render_ctx != NULL) {
        render_status = qwrender_graphics_existing(
            qw_pdf_raster_graphics_backend(), render_ctx, graphics, NULL);
        switch (render_status) {
        case QW_RENDER_STATUS_OK:
            status = QW_STATUS_OK;
            break;
        case QW_RENDER_STATUS_ERR_OUT_OF_MEMORY:
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        case QW_RENDER_STATUS_ERR_RESOURCE_LIMIT:
            status = QW_STATUS_ERR_RESOURCE_LIMIT;
            break;
        case QW_RENDER_STATUS_ERR_CANCELLED:
            status = QW_STATUS_ERR_CANCELLED;
            break;
        case QW_RENDER_STATUS_ERR_UNSUPPORTED:
            status = QW_STATUS_ERR_UNSUPPORTED;
            break;
        default:
            status = QW_STATUS_ERR_INVALID_ARGUMENT;
            break;
        }
        qw_raster_render_backend_detach(render_ctx);
        if (status == QW_STATUS_OK) {
            ++qw_graphics_counters.accepted;
            qw_graphics_counters.commands +=
                qgr_display_list_command_count(graphics);
            qw_graphics_counters.images +=
                qgr_display_list_image_count(graphics);
            qw_graphics_counters.borrowed_images +=
                qgr_display_list_image_count(graphics);
            if (diag) {
                diag->text_glyphs_drawn += staged.text_glyphs_drawn;
                diag->text_glyphs_substituted += staged.text_glyphs_substituted;
                diag->text_ops_with_substitution += staged.text_ops_with_substitution;
                diag->text_glyphs_unknown += unresolved.unknown;
                diag->text_missing_unmapped += unresolved.unmapped;
                diag->text_missing_no_glyph += unresolved.no_glyph;
                diag->text_glyphs_missing += unresolved.unmapped + unresolved.no_glyph;
                diag->text_ops_with_missing += unresolved.ops_with_missing;
            }
            account_pdf_ops(ctx, pdf);
        } else if (status == QW_STATUS_ERR_UNSUPPORTED) {
            ++qw_graphics_counters.fallbacks;
        }
    }
    ctx->diag = diag;
    qgr_display_list_destroy(graphics);
    return status;
}

QW_API void qw_pdf_raster_graphics_target_init(
    QwPdfRasterGraphicsTarget *target) {
    if (target == NULL) return;
    memset(target, 0, sizeof(*target));
    target->struct_size = sizeof(*target);
    target->scale = 1.0;
    target->background = 0xFFFFFFFFu;
}

QW_API QwStatus qw_pdf_raster_graphics_display(
    const QgrDisplayList *graphics, const QwPdfRasterGraphicsTarget *target,
    QwPdfRasterImage *out_image) {
    QwPdfRasterGraphicsTarget defaults;
    RasterCtx ctx;
    size_t pixels, i, command_count;
    QwStatus status;
    if (out_image == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_image, 0, sizeof(*out_image));
    if (graphics == NULL ||
        !qgr_display_list_is_finished(graphics))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (target == NULL) {
        qw_pdf_raster_graphics_target_init(&defaults);
        target = &defaults;
    } else if (target->struct_size != sizeof(*target)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (target->width <= 0 || target->height <= 0 ||
        !isfinite(target->scale) || target->scale <= 0.0 ||
        !isfinite(target->origin_x) || !isfinite(target->origin_y))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    pixels = (size_t)target->width * (size_t)target->height;
    if (pixels > SIZE_MAX / 4u) return QW_STATUS_ERR_RESOURCE_LIMIT;
    if (pixels > (target->max_pixels != 0u ? target->max_pixels
                                           : QW_RASTER_DEFAULT_PIXELS))
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    if (graphics_preflight(graphics, 0) != QW_STATUS_OK)
        return QW_STATUS_ERR_UNSUPPORTED;
    memset(&ctx, 0, sizeof(ctx));
    ctx.width = target->width;
    ctx.height = target->height;
    ctx.scale = target->scale;
    ctx.x0 = target->origin_x;
    ctx.y1 = target->origin_y;
    ctx.pixels = (uint8_t *)malloc(pixels * 4u);
    if (ctx.pixels == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    for (i = 0u; i < pixels; ++i) {
        uint8_t *pixel = ctx.pixels + i * 4u;
        if ((i & 0xFFFFu) == 0u && qw_pdf_view_cancel_poll()) {
            free(ctx.pixels);
            return QW_STATUS_ERR_CANCELLED;
        }
        pixel[0] = (uint8_t)(target->background & 0xffu);
        pixel[1] = (uint8_t)((target->background >> 8) & 0xffu);
        pixel[2] = (uint8_t)((target->background >> 16) & 0xffu);
        pixel[3] = (uint8_t)((target->background >> 24) & 0xffu);
    }
    ctx.line_width = 1.0;
    ctx.fill_alpha = 1.0;
    ctx.stroke_alpha = 1.0;
    status = replay_graphics(&ctx, graphics);
    command_count = qgr_display_list_command_count(graphics);
    if (status == QW_STATUS_OK && !qw_raster_cancelled(&ctx)) {
        while (ctx.group_depth != 0u) qw_raster_group_end(&ctx);
        ctx.applied = command_count;
        out_image->struct_size = sizeof(*out_image);
        out_image->pixels = ctx.pixels;
        out_image->width = target->width;
        out_image->height = target->height;
        out_image->bytes = pixels * 4u;
        out_image->ops_applied = ctx.applied;
        out_image->ops_skipped = ctx.skipped;
        qw_raster_ctx_release(&ctx);
        return QW_STATUS_OK;
    }
    if (status == QW_STATUS_OK) status = QW_STATUS_ERR_CANCELLED;
    qw_raster_ctx_release(&ctx);
    free(ctx.pixels);
    return status;
}

QW_PDF_RASTER_LOCAL void qw_raster_graphics_set_enabled(int enabled) {
    qw_graphics_counters.disabled = enabled ? 0 : 1;
}

QW_PDF_RASTER_LOCAL void qw_raster_graphics_set_text_enabled(int enabled) {
    qw_graphics_text_enabled = enabled ? 1 : 0;
}

QW_PDF_RASTER_LOCAL void qw_raster_graphics_reset_stats(void) {
    int disabled = qw_graphics_counters.disabled;
    memset(&qw_graphics_counters, 0, sizeof(qw_graphics_counters));
    qw_graphics_counters.disabled = disabled;
}

QW_PDF_RASTER_LOCAL void qw_raster_graphics_stats(
    QwRasterGraphicsStats *out) {
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->attempts = qw_graphics_counters.attempts;
    out->accepted = qw_graphics_counters.accepted;
    out->fallbacks = qw_graphics_counters.fallbacks;
    out->commands = qw_graphics_counters.commands;
    out->images = qw_graphics_counters.images;
    out->borrowed_images = qw_graphics_counters.borrowed_images;
    out->enabled = qw_graphics_counters.disabled ? 0 : 1;
}

QW_API QwStatus qw_pdf_raster_graphics_stats_get(
    QwPdfRasterGraphicsStats *out) {
    if (out == NULL || out->struct_size != sizeof(*out))
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    out->attempts = qw_graphics_counters.attempts;
    out->accepted = qw_graphics_counters.accepted;
    out->fallbacks = qw_graphics_counters.fallbacks;
    out->commands = qw_graphics_counters.commands;
    out->images = qw_graphics_counters.images;
    out->borrowed_images = qw_graphics_counters.borrowed_images;
    out->enabled = qw_graphics_counters.disabled ? 0 : 1;
    return QW_STATUS_OK;
}

QW_API void qw_pdf_raster_graphics_reset_stats(void) {
    qw_raster_graphics_reset_stats();
}
