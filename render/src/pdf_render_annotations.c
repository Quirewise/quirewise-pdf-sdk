/*
 * Annotation appearance emission for the historical renderer and the
 * purpose-aware VIEW/PRINT renderer. Kept out of pdf_render.c so the content
 * interpreter unit does not grow.
 */

#include "quirewise/pdf_render/pdf_render.h"

#include "pdf_render_internal.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

void qw_pdf_emit_annotations(QwPdfInterpreter *interpreter,
                                    QwPdfViewDoc *doc, size_t index) {
    QwPdfViewPageAnnotations annotations;
    size_t i;

    memset(&annotations, 0, sizeof(annotations));
    if (qw_pdf_view_page_annotations(doc, index, &annotations) !=
        QW_STATUS_OK) {
        return;
    }
    for (i = 0u; i < annotations.count; ++i) {
        const QwPdfViewAnnotation *annotation = &annotations.items[i];
        QwPdfRenderMatrix placement;
        double sx = 1.0;
        double sy = 1.0;
        double tx;
        double ty;

        if (qw_pdf_view_cancel_poll()) {
            interpreter->cancelled = 1;
            interpreter->stop = 1;
            break;
        }
        if (!annotation->visible || !annotation->has_appearance ||
            annotation->appearance == NULL) {
            continue;
        }
        if (interpreter->depth >= QW_PDF_MAX_DEPTH ||
            interpreter->form_depth >= 16u) {
            continue;
        }
        if (annotation->appearance_bbox.x1 > annotation->appearance_bbox.x0 &&
            annotation->appearance_bbox.y1 > annotation->appearance_bbox.y0 &&
            annotation->rect.x1 > annotation->rect.x0 &&
            annotation->rect.y1 > annotation->rect.y0) {
            sx = (annotation->rect.x1 - annotation->rect.x0) /
                 (annotation->appearance_bbox.x1 -
                  annotation->appearance_bbox.x0);
            sy = (annotation->rect.y1 - annotation->rect.y0) /
                 (annotation->appearance_bbox.y1 -
                  annotation->appearance_bbox.y0);
        }
        tx = annotation->rect.x0 - annotation->appearance_bbox.x0 * sx;
        ty = annotation->rect.y0 - annotation->appearance_bbox.y0 * sy;
        placement = qw_pdf_translate(tx, ty);
        placement.a = sx;
        placement.d = sy;

        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_SAVE);
        interpreter->stack[interpreter->depth++] = interpreter->state;
        interpreter->state.ctm = qw_pdf_multiply(placement,
                                                 interpreter->state.ctm);
        if (annotation->has_matrix) {
            QwPdfRenderMatrix matrix;
            matrix.a = annotation->matrix.a;
            matrix.b = annotation->matrix.b;
            matrix.c = annotation->matrix.c;
            matrix.d = annotation->matrix.d;
            matrix.e = annotation->matrix.e;
            matrix.f = annotation->matrix.f;
            interpreter->state.ctm =
                qw_pdf_multiply(matrix, interpreter->state.ctm);
        }
        ++interpreter->form_depth;
        {
            QwPdfViewScope *child = NULL;
            const QwPdfViewScope *parent =
                interpreter->scope_depth > 0u
                    ? interpreter->scopes[interpreter->scope_depth - 1u]
                    : NULL;
            int pushed = 0;
            if (interpreter->scope_depth < 16u &&
                qw_pdf_view_scope_annotation(interpreter->doc, index, parent,
                                             i, &child) == QW_STATUS_OK) {
                interpreter->scopes[interpreter->scope_depth++] = child;
                pushed = 1;
            }
            qw_pdf_emit_bbox_clip(interpreter, &annotation->appearance_bbox);
            qw_pdf_layout_push_unknown(interpreter);
            qw_pdf_interpret_stream(interpreter, annotation->appearance,
                                    annotation->appearance_size);
            qw_pdf_layout_pop_scope(interpreter);
            if (pushed) {
                --interpreter->scope_depth;
                qw_pdf_view_scope_free(child);
            }
        }
        --interpreter->form_depth;
        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
        interpreter->state = interpreter->stack[--interpreter->depth];
    }
    qw_pdf_view_page_annotations_free(&annotations);
}

void qw_pdf_emit_annotations_for_purpose(QwPdfInterpreter *interpreter,
                                                QwPdfViewDoc *doc,
                                                size_t index) {
    QwPdfViewPageAnnotationInfo annotations;
    size_t i;
    size_t for_purpose = 0u;

    memset(&annotations, 0, sizeof(annotations));
    if (qw_pdf_view_page_annotations_for_purpose(
            doc, index, interpreter->purpose, &annotations) != QW_STATUS_OK) {
        return;
    }
    for (i = 0u; i < annotations.count; ++i) {
        const QwPdfViewAnnotationInfo *annotation = &annotations.items[i];
        QwPdfRenderMatrix placement;
        double sx = 1.0;
        double sy = 1.0;
        double tx;
        double ty;

        if (qw_pdf_view_cancel_poll()) {
            interpreter->cancelled = 1;
            interpreter->stop = 1;
            break;
        }
        if (!annotation->paint) {
            continue;
        }
        ++for_purpose;
        if (!annotation->has_appearance || annotation->appearance == NULL) {
            continue;
        }
        if (interpreter->depth >= QW_PDF_MAX_DEPTH ||
            interpreter->form_depth >= 16u) {
            continue;
        }
        if (annotation->appearance_bbox.x1 > annotation->appearance_bbox.x0 &&
            annotation->appearance_bbox.y1 > annotation->appearance_bbox.y0 &&
            annotation->rect.x1 > annotation->rect.x0 &&
            annotation->rect.y1 > annotation->rect.y0) {
            sx = (annotation->rect.x1 - annotation->rect.x0) /
                 (annotation->appearance_bbox.x1 -
                  annotation->appearance_bbox.x0);
            sy = (annotation->rect.y1 - annotation->rect.y0) /
                 (annotation->appearance_bbox.y1 -
                  annotation->appearance_bbox.y0);
        }
        tx = annotation->rect.x0 - annotation->appearance_bbox.x0 * sx;
        ty = annotation->rect.y0 - annotation->appearance_bbox.y0 * sy;
        placement = qw_pdf_translate(tx, ty);
        placement.a = sx;
        placement.d = sy;

        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_SAVE);
        interpreter->stack[interpreter->depth++] = interpreter->state;
        interpreter->state.ctm = qw_pdf_multiply(placement,
                                                 interpreter->state.ctm);
        if (annotation->has_matrix) {
            QwPdfRenderMatrix matrix;
            matrix.a = annotation->matrix.a;
            matrix.b = annotation->matrix.b;
            matrix.c = annotation->matrix.c;
            matrix.d = annotation->matrix.d;
            matrix.e = annotation->matrix.e;
            matrix.f = annotation->matrix.f;
            interpreter->state.ctm =
                qw_pdf_multiply(matrix, interpreter->state.ctm);
        }
        ++interpreter->form_depth;
        {
            QwPdfViewScope *child = NULL;
            const QwPdfViewScope *parent =
                interpreter->scope_depth > 0u
                    ? interpreter->scopes[interpreter->scope_depth - 1u]
                    : NULL;
            int pushed = 0;
            if (interpreter->scope_depth < 16u &&
                qw_pdf_view_scope_annotation(
                    interpreter->doc, index, parent,
                    annotation->annotation_index, &child) == QW_STATUS_OK) {
                interpreter->scopes[interpreter->scope_depth++] = child;
                pushed = 1;
            }
            qw_pdf_emit_bbox_clip(interpreter, &annotation->appearance_bbox);
            qw_pdf_layout_push_unknown(interpreter);
            qw_pdf_interpret_stream(interpreter, annotation->appearance,
                                    annotation->appearance_size);
            qw_pdf_layout_pop_scope(interpreter);
            ++interpreter->annotations_painted;
            if (pushed) {
                --interpreter->scope_depth;
                qw_pdf_view_scope_free(child);
            }
        }
        --interpreter->form_depth;
        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
        interpreter->state = interpreter->stack[--interpreter->depth];
    }
    if (interpreter->diagnostics != NULL) {
        QwPdfRenderDiagnostics *diagnostics = interpreter->diagnostics;
        diagnostics->purpose = interpreter->purpose;
        diagnostics->annotations_total = annotations.count;
        diagnostics->annotations_for_purpose = for_purpose;
        diagnostics->annotations_painted = interpreter->annotations_painted;
        diagnostics->annotations_missing_appearance =
            annotations.missing_appearance;
        diagnostics->widgets_missing_appearance =
            annotations.missing_widget_appearance;
        diagnostics->needs_appearances = annotations.needs_appearances;
    }
    qw_pdf_view_page_annotation_info_free(&annotations);
}
