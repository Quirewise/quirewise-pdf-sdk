/*
 * Raster backend for the format-independent Quirewise::Render scheduler.
 *
 * Render owns the Graphics command walk and scope ordering. This unit only
 * translates its primitive calls to the existing RasterCtx painters; no PDF
 * document, view, font or PDF display-list pointer crosses the Render API.
 */
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/graphics/display_list.h"
#include "quirewise/render/render.h"
#include "pdf_raster_private.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define QW_RASTER_RENDER_BACKEND_ID 1u
#define QW_RASTER_RENDER_MAX_GROUP_DEPTH 8u

typedef struct RasterRenderCtx {
    RasterCtx raster;
    const QgrDisplayList *graphics;
    QwPdfRenderImageEntry *views;
    size_t view_count;
    RasterCtx *borrowed_target;
    int borrowed_raster;
} RasterRenderCtx;

static QwPdfRenderMatrix render_matrix(const QgrMatrix *matrix) {
    QwPdfRenderMatrix result;
    result.a = matrix->a;
    result.b = matrix->b;
    result.c = matrix->c;
    result.d = matrix->d;
    result.e = matrix->e;
    result.f = matrix->f;
    return result;
}

static QwRenderStatus render_status(RasterRenderCtx *ctx) {
    if (ctx->raster.oom) return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    if (qw_raster_cancelled(&ctx->raster))
        return QW_RENDER_STATUS_ERR_CANCELLED;
    return QW_RENDER_STATUS_OK;
}

static void render_ctx_free(RasterRenderCtx *ctx) {
    if (ctx == NULL) return;
    if (ctx->borrowed_raster) {
        if (ctx->borrowed_target != NULL)
            *ctx->borrowed_target = ctx->raster;
    } else {
        qw_raster_ctx_release(&ctx->raster);
        free(ctx->raster.pixels);
    }
    free(ctx->views);
    free(ctx);
}

static QwRenderStatus render_bind_views(RasterRenderCtx *ctx,
                                        const QgrDisplayList *graphics) {
    size_t image_count = qgr_display_list_image_count(graphics);
    size_t i;
    ctx->graphics = graphics;
    ctx->view_count = image_count;
    if (image_count == 0u) return QW_RENDER_STATUS_OK;
    ctx->views =
        (QwPdfRenderImageEntry *)calloc(image_count, sizeof(*ctx->views));
    if (ctx->views == NULL) return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    for (i = 0u; i < image_count; ++i) {
        const QgrImageResource *resource =
            qgr_display_list_image_at(graphics, (uint32_t)i);
        if (resource == NULL) return QW_RENDER_STATUS_ERR_UNSUPPORTED;
        ctx->views[i].data = resource->data;
        ctx->views[i].size = resource->size;
        ctx->views[i].media_type = resource->media_type;
        ctx->views[i].width = resource->width;
        ctx->views[i].height = resource->height;
        ctx->views[i].bits_per_component = resource->bits_per_component;
        ctx->views[i].color_components = resource->color_components;
        ctx->views[i].mask = resource->mask;
        ctx->views[i].mask_size = resource->mask_size;
        ctx->views[i].mask_width = resource->mask_width;
        ctx->views[i].mask_height = resource->mask_height;
        ctx->views[i].has_decode = resource->has_decode;
        memcpy(ctx->views[i].decode, resource->decode,
               sizeof(ctx->views[i].decode));
    }
    return QW_RENDER_STATUS_OK;
}

static QwRenderStatus render_open(void *userdata,
                                  const QgrDisplayList *graphics,
                                  const QwRenderRequest *request,
                                  void **out_ctx) {
    RasterRenderCtx *ctx;
    size_t pixels;
    size_t i;
    QwRenderStatus view_status;
    (void)userdata;
    if (out_ctx == NULL) return QW_RENDER_STATUS_ERR_INVALID_ARGUMENT;
    *out_ctx = NULL;
    ctx = (RasterRenderCtx *)calloc(1u, sizeof(*ctx));
    if (ctx == NULL) return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    view_status = render_bind_views(ctx, graphics);
    if (view_status != QW_RENDER_STATUS_OK) {
        free(ctx->views);
        free(ctx);
        return view_status;
    }
    ctx->raster.width = request->width;
    ctx->raster.height = request->height;
    ctx->raster.scale = request->scale;
    ctx->raster.x0 = request->origin_x;
    ctx->raster.y1 = request->origin_y;
    ctx->raster.line_width = 1.0;
    ctx->raster.fill_alpha = 1.0;
    ctx->raster.stroke_alpha = 1.0;
    if ((size_t)request->width > SIZE_MAX / (size_t)request->height) {
        free(ctx->views);
        free(ctx);
        return QW_RENDER_STATUS_ERR_RESOURCE_LIMIT;
    }
    pixels = (size_t)request->width * (size_t)request->height;
    if (pixels > SIZE_MAX / 4u ||
        pixels > (request->max_pixels != 0u
                      ? request->max_pixels
                      : QW_RASTER_DEFAULT_PIXELS)) {
        free(ctx->views);
        free(ctx);
        return QW_RENDER_STATUS_ERR_RESOURCE_LIMIT;
    }
    ctx->raster.pixels = (uint8_t *)malloc(pixels * 4u);
    if (ctx->raster.pixels == NULL) {
        free(ctx->views);
        free(ctx);
        return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < pixels; ++i) {
        uint8_t *pixel = ctx->raster.pixels + i * 4u;
        if ((i & 0xFFFFu) == 0u && qw_pdf_view_cancel_poll()) {
            free(ctx->raster.pixels);
            free(ctx->views);
            free(ctx);
            return QW_RENDER_STATUS_ERR_CANCELLED;
        }
        pixel[0] = (uint8_t)(request->background & 0xffu);
        pixel[1] = (uint8_t)((request->background >> 8) & 0xffu);
        pixel[2] = (uint8_t)((request->background >> 16) & 0xffu);
        pixel[3] = (uint8_t)((request->background >> 24) & 0xffu);
    }
    *out_ctx = ctx;
    return QW_RENDER_STATUS_OK;
}

QW_PDF_RASTER_LOCAL QwStatus qw_raster_render_backend_attach(
    RasterCtx *raster, const struct QgrDisplayList *graphics,
    void **out_ctx) {
    RasterRenderCtx *ctx;
    QwRenderStatus status;
    if (out_ctx == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_ctx = NULL;
    if (raster == NULL || graphics == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    ctx = (RasterRenderCtx *)calloc(1u, sizeof(*ctx));
    if (ctx == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    ctx->raster = *raster;
    ctx->borrowed_target = raster;
    ctx->borrowed_raster = 1;
    status = render_bind_views(ctx, graphics);
    if (status != QW_RENDER_STATUS_OK) {
        free(ctx->views);
        free(ctx);
        return status == QW_RENDER_STATUS_ERR_OUT_OF_MEMORY
                   ? QW_STATUS_ERR_OUT_OF_MEMORY
                   : QW_STATUS_ERR_UNSUPPORTED;
    }
    *out_ctx = ctx;
    return QW_STATUS_OK;
}

QW_PDF_RASTER_LOCAL void qw_raster_render_backend_detach(void *opaque) {
    render_ctx_free((RasterRenderCtx *)opaque);
}

static QwRenderStatus render_finish(void *userdata, void *opaque,
                                    QwRenderFrame *out_frame) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    size_t pixels;
    (void)userdata;
    if (ctx == NULL) return QW_RENDER_STATUS_ERR_INVALID_ARGUMENT;
    while (ctx->raster.group_depth != 0u)
        qw_raster_group_end(&ctx->raster);
    if (render_status(ctx) != QW_RENDER_STATUS_OK) {
        QwRenderStatus status = render_status(ctx);
        render_ctx_free(ctx);
        return status;
    }
    pixels = (size_t)ctx->raster.width * (size_t)ctx->raster.height;
    out_frame->pixels = ctx->raster.pixels;
    out_frame->width = ctx->raster.width;
    out_frame->height = ctx->raster.height;
    out_frame->bytes = pixels * 4u;
    out_frame->ops_skipped = ctx->raster.skipped;
    ctx->raster.pixels = NULL;
    render_ctx_free(ctx);
    return QW_RENDER_STATUS_OK;
}

static void render_dispose(void *userdata, void *opaque) {
    (void)userdata;
    render_ctx_free((RasterRenderCtx *)opaque);
}

static int render_cancelled(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    if (ctx == NULL) return 1;
    return qw_raster_cancelled(&ctx->raster) ||
           ctx->raster.cancelled != 0;
}

static QwRenderStatus render_save(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    qw_raster_save_state(&ctx->raster);
    return render_status(ctx);
}

static QwRenderStatus render_restore(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    qw_raster_restore_state(&ctx->raster);
    return render_status(ctx);
}

static QwRenderStatus render_move_to(void *userdata, void *opaque,
                                     const QgrMatrix *matrix, double x,
                                     double y) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    (void)matrix;
    ctx->raster.has_subpath = 1;
    ctx->raster.subpath_start = ctx->raster.path_count;
    (void)qw_raster_push(&ctx->raster, x, y);
    return render_status(ctx);
}

static QwRenderStatus render_line_to(void *userdata, void *opaque,
                                     const QgrMatrix *matrix, double x,
                                     double y) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    (void)matrix;
    (void)qw_raster_push(&ctx->raster, x, y);
    return render_status(ctx);
}

static QwRenderStatus render_curve_to(void *userdata, void *opaque,
                                      const QgrMatrix *matrix,
                                      double x1, double y1, double x2,
                                      double y2, double x3, double y3) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderMatrix m = render_matrix(matrix);
    RasterPoint last;
    (void)userdata;
    if (ctx->raster.path_count == 0u) return QW_RENDER_STATUS_OK;
    last = ctx->raster.path[ctx->raster.path_count - 1u];
    qw_raster_flatten_curve(&ctx->raster, &m, last.x, last.y, x1, y1, x2, y2,
                            x3, y3, 0);
    return render_status(ctx);
}

static QwRenderStatus render_close_path(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    if (ctx->raster.has_subpath) {
        const RasterPoint start =
            ctx->raster.path[ctx->raster.subpath_start];
        (void)qw_raster_push(&ctx->raster, start.x, start.y);
    }
    return render_status(ctx);
}

static QwRenderStatus render_rect(void *userdata, void *opaque,
                                  const QgrMatrix *matrix, double x, double y,
                                  double width, double height) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    (void)matrix;
    ctx->raster.has_subpath = 1;
    ctx->raster.subpath_start = ctx->raster.path_count;
    (void)qw_raster_push(&ctx->raster, x, y);
    (void)qw_raster_push(&ctx->raster, x + width, y);
    (void)qw_raster_push(&ctx->raster, x + width, y + height);
    (void)qw_raster_push(&ctx->raster, x, y + height);
    (void)qw_raster_push(&ctx->raster, x, y);
    return render_status(ctx);
}

static QwRenderStatus render_fill(void *userdata, void *opaque,
                                  const QgrMatrix *matrix, int rule,
                                  const double rgb[3], double alpha,
                                  int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    uint8_t *knockout;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    op.kind = QW_PDF_RENDER_OP_FILL;
    op.ctm = render_matrix(matrix);
    op.data.paint.rule = rule;
    ctx->raster.fill[0] = rgb[0];
    ctx->raster.fill[1] = rgb[1];
    ctx->raster.fill[2] = rgb[2];
    ctx->raster.fill_alpha = alpha;
    ctx->raster.blend_mode = blend_mode;
    knockout = qw_raster_knockout_active(&ctx->raster)
                   ? qw_raster_knockout_begin(&ctx->raster)
                   : NULL;
    qw_raster_paint(&ctx->raster, &op, rule, ctx->raster.fill, alpha, 0);
    if (knockout != NULL) qw_raster_knockout_end(&ctx->raster, knockout);
    return render_status(ctx);
}

static QwRenderStatus render_stroke(void *userdata, void *opaque,
                                    const QgrMatrix *matrix, double width,
                                    const double rgb[3], double alpha,
                                    int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    uint8_t *knockout;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    op.kind = QW_PDF_RENDER_OP_STROKE;
    op.ctm = render_matrix(matrix);
    ctx->raster.stroke[0] = rgb[0];
    ctx->raster.stroke[1] = rgb[1];
    ctx->raster.stroke[2] = rgb[2];
    ctx->raster.line_width = width;
    ctx->raster.stroke_alpha = alpha;
    ctx->raster.blend_mode = blend_mode;
    knockout = qw_raster_knockout_active(&ctx->raster)
                   ? qw_raster_knockout_begin(&ctx->raster)
                   : NULL;
    qw_raster_stroke(&ctx->raster, &op);
    if (knockout != NULL) qw_raster_knockout_end(&ctx->raster, knockout);
    return render_status(ctx);
}

static QwRenderStatus render_glyph_clip_fill(RasterRenderCtx *ctx,
                                            const QgrMatrix *matrix,
                                            const QgrGlyphRun *run,
                                            int paint_fill) {
    QwPdfRenderOp op;
    memset(&op, 0, sizeof(op));
    op.kind = QW_PDF_RENDER_OP_FILL;
    op.ctm = render_matrix(matrix);
    op.data.paint.rule = QGR_FILL_RULE_NONZERO;
    ctx->raster.fill[0] = run->fill[0];
    ctx->raster.fill[1] = run->fill[1];
    ctx->raster.fill[2] = run->fill[2];
    ctx->raster.fill_alpha = run->fill_alpha;
    ctx->raster.blend_mode = run->blend_mode;
    qw_raster_paint(&ctx->raster, &op, QGR_FILL_RULE_NONZERO,
                    paint_fill ? run->fill : NULL, run->fill_alpha, 1);
    return render_status(ctx);
}

static QwRenderStatus render_clip(void *userdata, void *opaque,
                                  const QgrMatrix *matrix, int rule) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    op.kind = QW_PDF_RENDER_OP_CLIP;
    op.ctm = render_matrix(matrix);
    op.data.paint.rule = rule;
    qw_raster_clip(&ctx->raster, &op, rule);
    return render_status(ctx);
}

static QwRenderStatus render_reset_path(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    qw_raster_reset_path(&ctx->raster);
    return render_status(ctx);
}

static QwRenderStatus render_draw_image(
    void *userdata, void *opaque, const QgrMatrix *matrix,
    uint32_t image_index, double x, double y, double width, double height,
    double alpha, int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    QwPdfDisplayList image_list;
    uint8_t *knockout;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    memset(&image_list, 0, sizeof(image_list));
    op.kind = QW_PDF_RENDER_OP_IMAGE;
    op.ctm = render_matrix(matrix);
    op.data.image.image_index = image_index;
    op.data.image.x = x;
    op.data.image.y = y;
    op.data.image.width = width;
    op.data.image.height = height;
    image_list.images = ctx->views;
    image_list.image_count = ctx->view_count;
    ctx->raster.fill_alpha = alpha;
    ctx->raster.blend_mode = blend_mode;
    knockout = qw_raster_knockout_active(&ctx->raster)
                   ? qw_raster_knockout_begin(&ctx->raster)
                   : NULL;
    qw_raster_image(&ctx->raster, &op, &image_list);
    if (knockout != NULL) qw_raster_knockout_end(&ctx->raster, knockout);
    return render_status(ctx);
}

static QwRenderStatus render_draw_gradient(
    void *userdata, void *opaque, const QgrMatrix *matrix,
    const QgrGradientResource *gradient, double alpha, int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    QwPdfDisplayList list;
    QwPdfRenderRamp ramp;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    memset(&list, 0, sizeof(list));
    memset(&ramp, 0, sizeof(ramp));
    if (gradient->stop_count > 0u) {
        list.stops = (QwPdfRenderStop *)(void *)gradient->stops;
        list.stop_count = gradient->stop_count;
        ramp.stop_count = (uint32_t)gradient->stop_count;
        list.ramps = &ramp;
        list.ramp_count = 1u;
    }
    op.ctm = render_matrix(matrix);
    ctx->raster.fill_alpha = alpha;
    ctx->raster.blend_mode = blend_mode;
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
        qw_raster_axial(&ctx->raster, &op, &list);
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
        qw_raster_radial(&ctx->raster, &op, &list);
    }
    return render_status(ctx);
}

static QwRenderStatus render_draw_mesh(
    void *userdata, void *opaque, const QgrMatrix *matrix,
    const QgrMeshResource *mesh, double alpha, int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    QwPdfRenderOp op;
    QwPdfDisplayList list;
    (void)userdata;
    memset(&op, 0, sizeof(op));
    memset(&list, 0, sizeof(list));
    list.mesh_vertices = (QwPdfRenderMeshVertex *)(void *)mesh->vertices;
    list.mesh_vertex_count = mesh->vertex_count;
    list.mesh_triangles = (QwPdfRenderMeshTriangle *)(void *)mesh->triangles;
    list.mesh_triangle_count = mesh->triangle_count;
    op.kind = QW_PDF_RENDER_OP_MESH_GOURAUD;
    op.ctm = render_matrix(matrix);
    op.data.mesh.first_vertex = 0u;
    op.data.mesh.vertex_count = (uint32_t)mesh->vertex_count;
    op.data.mesh.first_triangle = 0u;
    op.data.mesh.triangle_count = (uint32_t)mesh->triangle_count;
    ctx->raster.fill_alpha = alpha;
    ctx->raster.blend_mode = blend_mode;
    qw_raster_mesh(&ctx->raster, &op, &list);
    return render_status(ctx);
}

static QwRenderStatus render_group_begin(
    void *userdata, void *opaque, int isolated, int knockout,
    double fill_alpha, double stroke_alpha, int blend_mode) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    if (ctx->raster.group_depth >= 8u)
        return QW_RENDER_STATUS_ERR_UNSUPPORTED;
    ctx->raster.fill_alpha = fill_alpha;
    ctx->raster.stroke_alpha = stroke_alpha;
    ctx->raster.blend_mode = blend_mode;
    qw_raster_group_begin(&ctx->raster, isolated, knockout);
    return render_status(ctx);
}

static QwRenderStatus render_group_end(void *userdata, void *opaque) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    (void)userdata;
    if (ctx->raster.group_depth == 0u)
        return QW_RENDER_STATUS_ERR_UNSUPPORTED;
    qw_raster_group_end(&ctx->raster);
    return render_status(ctx);
}

static QwRenderStatus render_mask_open(void *userdata, void *parent_opaque,
                                       void **out_mask_ctx) {
    RasterRenderCtx *parent = (RasterRenderCtx *)parent_opaque;
    RasterRenderCtx *child;
    size_t pixels;
    size_t p;
    (void)userdata;
    if (out_mask_ctx == NULL) return QW_RENDER_STATUS_ERR_INVALID_ARGUMENT;
    *out_mask_ctx = NULL;
    child = (RasterRenderCtx *)calloc(1u, sizeof(*child));
    if (child == NULL) return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    child->raster = parent->raster;
    child->graphics = parent->graphics;
    child->views = parent->views;
    child->view_count = parent->view_count;
    child->raster.clip = NULL;
    child->raster.group_depth = 0u;
    memset(child->raster.group_buffers, 0,
           sizeof(child->raster.group_buffers));
    memset(child->raster.group_backdrops, 0,
           sizeof(child->raster.group_backdrops));
    memset(child->raster.group_parent, 0,
           sizeof(child->raster.group_parent));
    child->raster.path = NULL;
    child->raster.path_count = 0u;
    child->raster.path_capacity = 0u;
    child->raster.paint_mask = NULL;
    child->raster.glyph = NULL;
    child->raster.text_clip = NULL;
    child->raster.mask = NULL;
    child->raster.subpath_start = 0u;
    child->raster.has_subpath = 0;
    child->raster.save_depth = 0u;
    child->raster.applied = 0u;
    child->raster.skipped = 0u;
    child->raster.oom = 0;
    child->raster.cancelled = parent->raster.cancelled;
    pixels = (size_t)child->raster.width * (size_t)child->raster.height;
    child->raster.pixels = (uint8_t *)calloc(pixels, 4u);
    if (child->raster.pixels == NULL) {
        free(child);
        return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (p = 0u; p < pixels; ++p) {
        if ((p & 0xFFFFu) == 0u &&
            qw_raster_cancelled(&parent->raster)) {
            free(child->raster.pixels);
            free(child);
            return QW_RENDER_STATUS_ERR_CANCELLED;
        }
        child->raster.pixels[p * 4u] = 255u;
        child->raster.pixels[p * 4u + 1u] = 255u;
        child->raster.pixels[p * 4u + 2u] = 255u;
    }
    *out_mask_ctx = child;
    return QW_RENDER_STATUS_OK;
}

static void render_mask_abort(void *userdata, void *mask_opaque) {
    RasterRenderCtx *child = (RasterRenderCtx *)mask_opaque;
    (void)userdata;
    if (child == NULL) return;
    qw_raster_ctx_release(&child->raster);
    free(child->raster.pixels);
    free(child);
}

static QwRenderStatus render_mask_commit(void *userdata, void *parent_opaque,
                                         void *mask_opaque,
                                         int luminosity) {
    RasterRenderCtx *parent = (RasterRenderCtx *)parent_opaque;
    RasterRenderCtx *child = (RasterRenderCtx *)mask_opaque;
    size_t pixels;
    size_t m;
    uint8_t *mask_bytes;
    RasterMask *mask;
    QwRenderStatus status = QW_RENDER_STATUS_OK;
    (void)userdata;
    while (child->raster.group_depth != 0u)
        qw_raster_group_end(&child->raster);
    /* Legacy replay folded child skips into the parent page report; keep
     * the same accounting for failed image/text work inside a soft mask. */
    parent->raster.skipped += child->raster.skipped;
    if (child->raster.oom) status = QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    if (status == QW_RENDER_STATUS_OK &&
        (qw_raster_cancelled(&parent->raster) ||
         qw_raster_cancelled(&child->raster)))
        status = QW_RENDER_STATUS_ERR_CANCELLED;
    pixels = (size_t)parent->raster.width * (size_t)parent->raster.height;
    if (status != QW_RENDER_STATUS_OK) {
        render_mask_abort(userdata, child);
        return status;
    }
    mask_bytes = (uint8_t *)malloc(pixels);
    if (mask_bytes == NULL) {
        render_mask_abort(userdata, child);
        return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (m = 0u; m < pixels; ++m) {
        const uint8_t *px = child->raster.pixels + m * 4u;
        if ((m & 0xFFFFu) == 0u &&
            (qw_raster_cancelled(&parent->raster) ||
             qw_raster_cancelled(&child->raster))) {
            status = QW_RENDER_STATUS_ERR_CANCELLED;
            break;
        }
        if (luminosity) {
            mask_bytes[m] = (uint8_t)(
                ((uint32_t)px[0] * 30u + (uint32_t)px[1] * 59u +
                 (uint32_t)px[2] * 11u) /
                100u);
        } else {
            mask_bytes[m] = px[3];
        }
    }
    if (status != QW_RENDER_STATUS_OK) {
        free(mask_bytes);
        render_mask_abort(userdata, child);
        return status;
    }
    mask = (RasterMask *)calloc(1u, sizeof(RasterMask));
    if (mask == NULL) {
        free(mask_bytes);
        render_mask_abort(userdata, child);
        return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    }
    mask->bytes = mask_bytes;
    mask->references = 1;
    qw_raster_mask_release(&parent->raster);
    parent->raster.mask = mask;
    render_mask_abort(userdata, child);
    return QW_RENDER_STATUS_OK;
}

/* Keep outlines in their own coordinate system until the target scale is
 * known. The combined transform also controls the curve error tolerance. */
static QwRenderStatus render_glyph_outline(
    RasterRenderCtx *ctx, const QgrMatrix *matrix, const QgrGlyphRun *run,
    const QgrPlacedGlyph *glyph) {
    const QgrMatrix *p = &glyph->placement;
    QgrMatrix m = {
        matrix->a * p->a + matrix->c * p->b,
        matrix->b * p->a + matrix->d * p->b,
        matrix->a * p->c + matrix->c * p->d,
        matrix->b * p->c + matrix->d * p->d,
        matrix->a * p->e + matrix->c * p->f + matrix->e,
        matrix->b * p->e + matrix->d * p->f + matrix->f
    };
    size_t i;
    GlyphPlacement generic_placement;
    int has_generic = 0;
    int self = (run->flags & QGR_GLYPH_RUN_FLAG_PROVENANCE) &&
               (glyph->reserved & QGR_GLYPH_SELF_DRAWN);
    int do_fill = run->paint_mode == QGR_TEXT_FILL ||
                  run->paint_mode == QGR_TEXT_FILL_STROKE ||
                  run->paint_mode == QGR_TEXT_FILL_CLIP;
    int do_clip = run->paint_mode == QGR_TEXT_FILL_CLIP;
    int do_stroke = run->paint_mode == QGR_TEXT_STROKE ||
                    run->paint_mode == QGR_TEXT_FILL_STROKE;
    const GlyphPlacement *outer_glyph = ctx->raster.glyph;
    if (!isfinite(m.a) || !isfinite(m.b) || !isfinite(m.c) ||
        !isfinite(m.d) || !isfinite(m.e) || !isfinite(m.f))
        return QW_RENDER_STATUS_ERR_RESOURCE_LIMIT;
    qw_raster_reset_path(&ctx->raster);
    if (!self && (do_fill != do_stroke) && !do_clip &&
        run->font_identity != 0u && run->font_size != 0u &&
        glyph->glyph_id != 0u) {
        QwPdfRenderMatrix generic_matrix = render_matrix(&m);
        if (qw_generic_glyph_placement(
                &ctx->raster, &generic_matrix, run->font_identity,
                run->font_size, glyph->glyph_id, glyph->advance_1000,
                do_stroke ? fabs(run->line_width) : -1.0, &generic_placement)) {
            RasterBounds cached_bounds;
            has_generic = 1;
            ctx->raster.glyph = &generic_placement;
            if (qw_glyph_load_mask(&ctx->raster, &cached_bounds)) {
                if (generic_placement.hint > 0.0) {
                    QgrMatrix identity = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
                    QwPdfRenderMatrix hint_matrix = render_matrix(&identity);
                    qw_glyph_hint(&ctx->raster, &hint_matrix);
                }
                ctx->raster.blend_mode = run->blend_mode;
                qw_glyph_apply_cached(&ctx->raster, cached_bounds,
                                      do_stroke ? run->stroke : run->fill,
                                      do_stroke ? run->stroke_alpha : run->fill_alpha);
                ctx->raster.glyph = outer_glyph;
                return render_status(ctx);
            }
        }
    }
    for (i = 0; i < glyph->segment_count; ++i) {
        const QgrGlyphSegment *segment =
            &run->segments[glyph->first_segment + i];
        const double *v = segment->xy;
        QwRenderStatus status;
        switch (segment->verb) {
        case QGR_GLYPH_MOVE:
            status = render_move_to(NULL, ctx, &m, v[0], v[1]);
            break;
        case QGR_GLYPH_LINE:
            status = render_line_to(NULL, ctx, &m, v[0], v[1]);
            break;
        case QGR_GLYPH_QUAD: {
            if ((run->flags & QGR_GLYPH_RUN_FLAG_LEGACY_QUAD) == 0u) {
                RasterPoint previous =
                    ctx->raster.path[ctx->raster.path_count - 1u];
                status = render_curve_to(NULL, ctx, &m,
                    previous.x / 3.0 + (2.0 / 3.0) * v[0],
                    previous.y / 3.0 + (2.0 / 3.0) * v[1],
                    v[2] / 3.0 + (2.0 / 3.0) * v[0],
                    v[3] / 3.0 + (2.0 / 3.0) * v[1], v[2], v[3]);
                break;
            }
            /* Keep the legacy TrueType outline error criterion: subdivide
             * the quadratic in target-scaled glyph space, not an elevated
             * cubic in generic raster space. */
            RasterPoint last;
            double cx, cy, ex, ey, dx, dy, error;
            int steps, step;
            if (ctx->raster.path_count == 0u) {
                status = QW_RENDER_STATUS_ERR_UNSUPPORTED;
                break;
            }
            last = ctx->raster.path[ctx->raster.path_count - 1u];
            cx = v[0];
            cy = v[1];
            ex = v[2];
            ey = v[3];
            dx = last.x - 2.0 * cx + ex;
            dy = last.y - 2.0 * cy + ey;
            {
                double tx = m.a * dx + m.c * dy;
                double ty = m.b * dx + m.d * dy;
                dx = tx;
                dy = ty;
            }
            error = 0.25 * ctx->raster.scale * hypot(dx, dy);
            steps = (int)fmin(256.0, fmax(1.0, ceil(sqrt(error * 64.0))));
            status = QW_RENDER_STATUS_OK;
            for (step = 1; step <= steps; ++step) {
                double u = (double)step / (double)steps, w = 1.0 - u;
                double x = w * w * last.x + 2.0 * w * u * cx + u * u * ex;
                double y = w * w * last.y + 2.0 * w * u * cy + u * u * ey;
                (void)qw_raster_push(&ctx->raster, x, y);
            }
            status = render_status(ctx);
            break;
        }
        case QGR_GLYPH_CUBIC:
            status = render_curve_to(NULL, ctx, &m, v[0], v[1], v[2], v[3],
                                     v[4], v[5]);
            break;
        case QGR_GLYPH_CLOSE:
            status = render_close_path(NULL, ctx);
            break;
        default:
            ctx->raster.glyph = outer_glyph;
            return QW_RENDER_STATUS_ERR_UNSUPPORTED;
        }
        if (status != QW_RENDER_STATUS_OK) {
            ctx->raster.glyph = outer_glyph;
            return status;
        }
    }
    if (!do_fill) {
        QgrMatrix identity = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
        for (i = 0u; i < ctx->raster.path_count; ++i) {
            RasterPoint *point = &ctx->raster.path[i];
            double x = m.a * point->x + m.c * point->y + m.e;
            double y = m.b * point->x + m.d * point->y + m.f;
            point->x = x;
            point->y = y;
        }
        QwRenderStatus stroke_status =
            render_stroke(NULL, ctx, &identity, run->line_width, run->stroke,
                          run->stroke_alpha, run->blend_mode);
        ctx->raster.glyph = outer_glyph;
        return stroke_status;
    }
    {
        GlyphPlacement hint_placement;
        double ppem = fabs(m.d * ctx->raster.scale);
        memset(&hint_placement, 0, sizeof(hint_placement));
        if (has_generic) {
            ctx->raster.glyph = &generic_placement;
        } else if (!self && glyph->advance_1000 >= 900u && glyph->advance_1000 <= 1100u &&
            ppem >= 6.0 && ppem < 21.0 &&
            fabs(m.a) > 0.75 * fabs(m.d) && fabs(m.a) < 1.25 * fabs(m.d) &&
            m.b == 0.0 && m.c == 0.0) {
            hint_placement.hint = fmin(1.0, (21.0 - ppem) / 8.0);
            ctx->raster.glyph = &hint_placement;
        }
        if (ctx->raster.glyph != NULL && ctx->raster.glyph->hint > 0.0) {
            QwPdfRenderMatrix hint_matrix = render_matrix(&m);
            qw_glyph_hint(&ctx->raster, &hint_matrix);
        }
        QwRenderStatus fill_status =
            do_clip
                ? render_glyph_clip_fill(ctx, &m, run, 1)
                : render_fill(NULL, ctx, &m, QGR_FILL_RULE_NONZERO, run->fill,
                              run->fill_alpha, run->blend_mode);
        ctx->raster.glyph = outer_glyph;
        if (fill_status != QW_RENDER_STATUS_OK || !do_stroke)
            return fill_status;
        {
            QgrMatrix identity = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
            for (i = 0u; i < ctx->raster.path_count; ++i) {
                RasterPoint *point = &ctx->raster.path[i];
                double x = m.a * point->x + m.c * point->y + m.e;
                double y = m.b * point->x + m.d * point->y + m.f;
                point->x = x;
                point->y = y;
            }
            return render_stroke(NULL, ctx, &identity, run->line_width,
                                 run->stroke, run->stroke_alpha,
                                 run->blend_mode);
        }
    }
}

static QwRenderStatus render_draw_glyphs(void *userdata, void *opaque,
                                         const QgrMatrix *matrix,
                                         const QgrGlyphRun *run) {
    RasterRenderCtx *ctx = (RasterRenderCtx *)opaque;
    RasterCtx *r = &ctx->raster;
    RasterPoint *path = r->path;
    size_t count = r->path_count, capacity = r->path_capacity;
    size_t start = r->subpath_start, i;
    int has_subpath = r->has_subpath, blend = r->blend_mode;
    double fill[3], alpha = r->fill_alpha;
    double stroke[3], stroke_alpha = r->stroke_alpha, width = r->line_width;
    const GlyphPlacement *placement = r->glyph;
    QwRenderStatus status = QW_RENDER_STATUS_OK;
    int clip_mode = run->paint_mode == QGR_TEXT_FILL_CLIP;
    size_t substituted = 0;
    (void)userdata;
    if (run->paint_mode != QGR_TEXT_FILL &&
        run->paint_mode != QGR_TEXT_STROKE &&
        run->paint_mode != QGR_TEXT_FILL_STROKE &&
        !clip_mode)
        return QW_RENDER_STATUS_ERR_UNSUPPORTED;
    if (r->paint_mask == NULL) {
        r->paint_mask = (uint8_t *)malloc((size_t)r->width * r->height);
        if (r->paint_mask == NULL)
            return QW_RENDER_STATUS_ERR_OUT_OF_MEMORY;
    }

    /* A text object can interrupt an unfinished path. Use a separate path
     * buffer across this run, retaining the target's clip, mask and groups.
     * A producer-local glyph ID alone cannot identify a cached font mask. */
    memcpy(fill, r->fill, sizeof(fill));
    memcpy(stroke, r->stroke, sizeof(stroke));
    r->glyph = NULL;
    r->path = NULL;
    r->path_capacity = 0;
    qw_raster_reset_path(r);
    if (clip_mode) qw_glyph_text_clip_begin(r);
    for (i = 0; i < run->glyph_count; ++i) {
        status = render_glyph_outline(ctx, matrix, run, &run->glyphs[i]);
        if (status != QW_RENDER_STATUS_OK) break;
        if ((run->flags & QGR_GLYPH_RUN_FLAG_PROVENANCE) &&
            (run->glyphs[i].reserved & QGR_GLYPH_SUBSTITUTED))
            ++substituted;
    }
    if (clip_mode) qw_glyph_text_clip_finish(r);
    if (status == QW_RENDER_STATUS_OK && r->diag &&
        (run->flags & QGR_GLYPH_RUN_FLAG_PROVENANCE)) {
        r->diag->text_glyphs_drawn += i;
        r->diag->text_glyphs_substituted += substituted;
        if (substituted) ++r->diag->text_ops_with_substitution;
    }
    free(r->path);
    r->path = path;
    r->path_capacity = capacity;
    r->path_count = count;
    r->subpath_start = start;
    r->has_subpath = has_subpath;
    r->glyph = placement;
    memcpy(r->fill, fill, sizeof(fill));
    r->fill_alpha = alpha;
    memcpy(r->stroke, stroke, sizeof(stroke));
    r->stroke_alpha = stroke_alpha;
    r->line_width = width;
    r->blend_mode = blend;
    return status;
}

static const QwRenderGlyphBackend qw_raster_render_backend = {
    {
        sizeof(QwRenderGlyphBackend),
        QW_RENDER_GLYPH_BACKEND_ABI_VERSION,
        QW_RASTER_RENDER_BACKEND_ID,
        "raster",
        QW_RASTER_RENDER_MAX_GROUP_DEPTH,
        QGR_DISPLAY_LIST_MAX_SOFT_MASK_DEPTH,
        NULL,
        render_open,
        render_finish,
        render_dispose,
        render_cancelled,
        render_save,
        render_restore,
        render_move_to,
        render_line_to,
        render_curve_to,
        render_close_path,
        render_rect,
        render_fill,
        render_stroke,
        render_clip,
        render_reset_path,
        render_draw_image,
        render_draw_gradient,
        render_draw_mesh,
        render_group_begin,
        render_group_end,
        render_mask_open,
        render_mask_commit,
        render_mask_abort
    },
    render_draw_glyphs
};

QW_API const QwRenderBackend *qw_pdf_raster_graphics_backend(void) {
    return &qw_raster_render_backend.base;
}
