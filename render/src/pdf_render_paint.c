/*
 * Painting resources: exponential/stitched/sampled shading ramps, Gouraud
 * meshes, blend modes and tiling patterns.
 */

#include "pdf_render_internal.h"

#ifdef QUIREWISE_PDF_USE_COLOR
#include "quirewise/color/color.h"
#endif

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

int qw_pdf_emit_ramp(QwPdfInterpreter *interpreter,
                            const QwPdfViewShading *shading,
                            uint32_t *out_index) {
    QwPdfRenderRamp *ramp;
    size_t needed = shading->stop_count >= 2 ? (size_t)shading->stop_count : 2u;
    size_t i;

    if (interpreter->ramp_count == interpreter->ramp_capacity) {
        size_t next = interpreter->ramp_capacity == 0u
                          ? 4u
                          : interpreter->ramp_capacity * 2u;
        QwPdfRenderRamp *grown = (QwPdfRenderRamp *)realloc(
            interpreter->ramps, next * sizeof(QwPdfRenderRamp));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->ramps = grown;
        interpreter->ramp_capacity = next;
    }
    if (interpreter->stop_count + needed > interpreter->stop_capacity) {
        size_t next = interpreter->stop_capacity == 0u
                          ? 8u
                          : interpreter->stop_capacity;
        QwPdfRenderStop *grown;
        while (next < interpreter->stop_count + needed) {
            next *= 2u;
        }
        grown = (QwPdfRenderStop *)realloc(interpreter->stops,
                                           next * sizeof(QwPdfRenderStop));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->stops = grown;
        interpreter->stop_capacity = next;
    }
    ramp = &interpreter->ramps[interpreter->ramp_count];
    ramp->first_stop = (uint32_t)interpreter->stop_count;
    ramp->stop_count = (uint32_t)needed;
    if (shading->stop_count >= 2) {
        for (i = 0u; i < needed; ++i) {
            QwPdfRenderStop *stop = &interpreter->stops[interpreter->stop_count + i];
            stop->t = shading->stop_t[i];
            stop->r = shading->stop_rgb[i][0];
            stop->g = shading->stop_rgb[i][1];
            stop->b = shading->stop_rgb[i][2];
        }
    } else {
        QwPdfRenderStop *first = &interpreter->stops[interpreter->stop_count];
        QwPdfRenderStop *second = first + 1;
        first->t = 0.0;
        first->r = shading->c0[0];
        first->g = shading->c0[1];
        first->b = shading->c0[2];
        second->t = 1.0;
        second->r = shading->c1[0];
        second->g = shading->c1[1];
        second->b = shading->c1[2];
    }
    *out_index = (uint32_t)interpreter->ramp_count;
    ++interpreter->ramp_count;
    interpreter->stop_count += needed;
    return 1;
}

static int qw_pdf_ensure_mesh_capacity(QwPdfInterpreter *interpreter,
                                       size_t vertices, size_t triangles) {
    if (interpreter->mesh_vertex_count + vertices >
        interpreter->mesh_vertex_capacity) {
        size_t next = interpreter->mesh_vertex_capacity == 0u
                          ? 16u
                          : interpreter->mesh_vertex_capacity;
        QwPdfRenderMeshVertex *grown;
        while (next < interpreter->mesh_vertex_count + vertices) {
            next *= 2u;
        }
        grown = (QwPdfRenderMeshVertex *)realloc(
            interpreter->mesh_vertices, next * sizeof(QwPdfRenderMeshVertex));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->mesh_vertices = grown;
        interpreter->mesh_vertex_capacity = next;
    }
    if (interpreter->mesh_triangle_count + triangles >
        interpreter->mesh_triangle_capacity) {
        size_t next = interpreter->mesh_triangle_capacity == 0u
                          ? 16u
                          : interpreter->mesh_triangle_capacity;
        QwPdfRenderMeshTriangle *grown;
        while (next < interpreter->mesh_triangle_count + triangles) {
            next *= 2u;
        }
        grown = (QwPdfRenderMeshTriangle *)realloc(
            interpreter->mesh_triangles,
            next * sizeof(QwPdfRenderMeshTriangle));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->mesh_triangles = grown;
        interpreter->mesh_triangle_capacity = next;
    }
    return 1;
}

void qw_pdf_emit_mesh(QwPdfInterpreter *interpreter, const char *name) {
    QwPdfViewMesh mesh;
    QwPdfRenderOp *op;
    size_t i;

    if (interpreter->doc == NULL || interpreter->scope_depth == 0u) {
        return;
    }
    memset(&mesh, 0, sizeof(mesh));
    if (qw_pdf_view_mesh_in_scope(
            interpreter->doc,
            interpreter->scopes[interpreter->scope_depth - 1u], name,
            &mesh) != QW_STATUS_OK) {
        return;
    }
    if (mesh.triangle_count == 0u ||
        !qw_pdf_ensure_mesh_capacity(interpreter, mesh.vertex_count,
                                     mesh.triangle_count)) {
        qw_pdf_view_mesh_free(&mesh);
        return;
    }
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_MESH_GOURAUD);
    if (op == NULL) {
        qw_pdf_view_mesh_free(&mesh);
        return;
    }
    op->data.mesh.first_vertex = (uint32_t)interpreter->mesh_vertex_count;
    op->data.mesh.vertex_count = (uint32_t)mesh.vertex_count;
    op->data.mesh.first_triangle = (uint32_t)interpreter->mesh_triangle_count;
    op->data.mesh.triangle_count = (uint32_t)mesh.triangle_count;
    for (i = 0u; i < mesh.vertex_count; ++i) {
        QwPdfRenderMeshVertex *vertex =
            &interpreter->mesh_vertices[interpreter->mesh_vertex_count + i];
        vertex->x = mesh.vertices[i].x;
        vertex->y = mesh.vertices[i].y;
        vertex->r = mesh.vertices[i].rgb[0];
        vertex->g = mesh.vertices[i].rgb[1];
        vertex->b = mesh.vertices[i].rgb[2];
    }
    for (i = 0u; i < mesh.triangle_count; ++i) {
        QwPdfRenderMeshTriangle *triangle =
            &interpreter->mesh_triangles[interpreter->mesh_triangle_count + i];
        triangle->v0 = mesh.triangles[i].v0;
        triangle->v1 = mesh.triangles[i].v1;
        triangle->v2 = mesh.triangles[i].v2;
    }
    interpreter->mesh_vertex_count += mesh.vertex_count;
    interpreter->mesh_triangle_count += mesh.triangle_count;
    qw_pdf_view_mesh_free(&mesh);
}

int qw_pdf_blend_mode_from_name(const char *name) {
    if (name == NULL) return QW_PDF_BLEND_NORMAL;
    if (strcmp(name, "Normal") == 0) return QW_PDF_BLEND_NORMAL;
    if (strcmp(name, "Multiply") == 0) return QW_PDF_BLEND_MULTIPLY;
    if (strcmp(name, "Screen") == 0) return QW_PDF_BLEND_SCREEN;
    if (strcmp(name, "Overlay") == 0) return QW_PDF_BLEND_OVERLAY;
    if (strcmp(name, "Darken") == 0) return QW_PDF_BLEND_DARKEN;
    if (strcmp(name, "Lighten") == 0) return QW_PDF_BLEND_LIGHTEN;
    if (strcmp(name, "ColorDodge") == 0) return QW_PDF_BLEND_COLOR_DODGE;
    if (strcmp(name, "ColorBurn") == 0) return QW_PDF_BLEND_COLOR_BURN;
    if (strcmp(name, "HardLight") == 0) return QW_PDF_BLEND_HARD_LIGHT;
    if (strcmp(name, "SoftLight") == 0) return QW_PDF_BLEND_SOFT_LIGHT;
    if (strcmp(name, "Difference") == 0) return QW_PDF_BLEND_DIFFERENCE;
    if (strcmp(name, "Exclusion") == 0) return QW_PDF_BLEND_EXCLUSION;
    if (strcmp(name, "Hue") == 0) return QW_PDF_BLEND_HUE;
    if (strcmp(name, "Saturation") == 0) return QW_PDF_BLEND_SATURATION;
    if (strcmp(name, "Color") == 0) return QW_PDF_BLEND_COLOR;
    if (strcmp(name, "Luminosity") == 0) return QW_PDF_BLEND_LUMINOSITY;
    return QW_PDF_BLEND_UNKNOWN;
}

static int qw_pdf_ensure_pattern_capacity(QwPdfInterpreter *interpreter) {
    if (interpreter->pattern_count < interpreter->pattern_capacity) {
        return 1;
    }
    {
        size_t next = interpreter->pattern_capacity == 0u
                          ? 4u
                          : interpreter->pattern_capacity * 2u;
        QwPdfRenderPattern *grown = (QwPdfRenderPattern *)realloc(
            interpreter->patterns, next * sizeof(QwPdfRenderPattern));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->patterns = grown;
        interpreter->pattern_capacity = next;
        memset(&interpreter->patterns[interpreter->pattern_count], 0,
               (next - interpreter->pattern_count) * sizeof(QwPdfRenderPattern));
    }
    return 1;
}

void qw_pdf_paint_color_to_rgb(const double *color,
                                      size_t components, double rgb[3]) {
#ifdef QUIREWISE_PDF_USE_COLOR
    qwc_paint_to_rgb(color, components, rgb);
#else
    size_t i;
    if (color == NULL || components == 0u) {
        rgb[0] = 0.0;
        rgb[1] = 0.0;
        rgb[2] = 0.0;
        return;
    }
    if (components == 1u) {
        rgb[0] = color[0];
        rgb[1] = color[0];
        rgb[2] = color[0];
    } else if (components == 3u) {
        rgb[0] = color[0];
        rgb[1] = color[1];
        rgb[2] = color[2];
    } else {
        rgb[0] = (1.0 - color[0]) * (1.0 - color[3]);
        rgb[1] = (1.0 - color[1]) * (1.0 - color[3]);
        rgb[2] = (1.0 - color[2]) * (1.0 - color[3]);
    }
    for (i = 0u; i < 3u; ++i) {
        if (rgb[i] < 0.0) rgb[i] = 0.0;
        if (rgb[i] > 1.0) rgb[i] = 1.0;
    }
#endif
}

void qw_pdf_emit_pattern(QwPdfInterpreter *interpreter,
                                const char *name, const double *color,
                                size_t color_components) {
    QwPdfViewPattern pattern;
    QwPdfRenderPattern *entry;
    QwPdfViewScope *pattern_scope = NULL;
    int saved_pattern;

    if (interpreter->doc == NULL || interpreter->scope_depth == 0u ||
        interpreter->pattern_depth >= 8u || name == NULL) {
        return;
    }
    if (qw_pdf_view_pattern_in_scope(
            interpreter->doc,
            interpreter->scopes[interpreter->scope_depth - 1u], name,
            &pattern) != QW_STATUS_OK) {
        return;
    }
    if (pattern.type != 1 ||
        (pattern.paint_type != 1 && pattern.paint_type != 2) ||
        pattern.content == NULL || pattern.content_size == 0u) {
        return;
    }
    if (!qw_pdf_ensure_pattern_capacity(interpreter)) {
        return;
    }
    entry = &interpreter->patterns[interpreter->pattern_count];
    memset(entry, 0, sizeof(*entry));
    entry->bbox[0] = pattern.bbox[0];
    entry->bbox[1] = pattern.bbox[1];
    entry->bbox[2] = pattern.bbox[2];
    entry->bbox[3] = pattern.bbox[3];
    entry->xstep = pattern.xstep;
    entry->ystep = pattern.ystep;
    entry->matrix.a = pattern.matrix.a;
    entry->matrix.b = pattern.matrix.b;
    entry->matrix.c = pattern.matrix.c;
    entry->matrix.d = pattern.matrix.d;
    entry->matrix.e = pattern.matrix.e;
    entry->matrix.f = pattern.matrix.f;
    entry->has_matrix = pattern.has_matrix;
    entry->paint_type = pattern.paint_type;
    entry->first_op = (uint32_t)interpreter->op_count;

    if (interpreter->scope_depth < 16u &&
        qw_pdf_view_scope_pattern(interpreter->doc, interpreter->page_index,
                                  interpreter->scopes[interpreter->scope_depth -
                                                      1u],
                                  name, &pattern_scope) == QW_STATUS_OK) {
        interpreter->scopes[interpreter->scope_depth++] = pattern_scope;
    }
    saved_pattern = interpreter->current_pattern;
    interpreter->current_pattern = -1;
    ++interpreter->pattern_depth;
    {
        QwPdfRenderMatrix identity = qw_pdf_identity();
        if (interpreter->depth < QW_PDF_MAX_DEPTH) {
            interpreter->stack[interpreter->depth++] = interpreter->state;
            interpreter->state.ctm = identity;
            if (pattern.paint_type == 2) {
                double rgb[3];
                QwPdfRenderOp *color_op;
                qw_pdf_paint_color_to_rgb(color, color_components, rgb);
                interpreter->state.fill[0] = rgb[0];
                interpreter->state.fill[1] = rgb[1];
                interpreter->state.fill[2] = rgb[2];
                color_op = qw_pdf_emit(interpreter,
                                       QW_PDF_RENDER_OP_SET_FILL_COLOR);
                if (color_op != NULL) {
                    color_op->data.color.r = rgb[0];
                    color_op->data.color.g = rgb[1];
                    color_op->data.color.b = rgb[2];
                }
            }
            qw_pdf_layout_push_unknown(interpreter);
            qw_pdf_interpret_stream(interpreter, pattern.content,
                                    pattern.content_size);
            qw_pdf_layout_pop_scope(interpreter);
            interpreter->state = interpreter->stack[--interpreter->depth];
        }
    }
    --interpreter->pattern_depth;
    interpreter->current_pattern = saved_pattern;
    if (pattern_scope != NULL) {
        --interpreter->scope_depth;
        qw_pdf_view_scope_free(pattern_scope);
    }
    entry->op_count = (uint32_t)(interpreter->op_count - entry->first_op);
    interpreter->current_pattern = (int)interpreter->pattern_count;
    ++interpreter->pattern_count;
}
