/*
 * Page content flags: does a page contain text, visible text, searchable text
 * or transparency?
 *
 * This is a conservative content scan separate from the text extractor and
 * the renderer.  It does not rasterise anything, does not call
 * qw_pdf_extract_text(), and leaves the geometry path (page_info) untouched.
 * The scan walks the page content stream, invoked Form XObjects, tiling
 * patterns and painted annotation appearances.  It reports a tri-state
 * (-1 unknown / 0 absent / 1 present) per field; when the scan could not
 * decode or understand a region that could change a field, that field becomes
 * unknown instead of false.  A field that was positively observed stays 1 even
 * when other regions were unreadable.
 *
 * Approximation boundaries are documented on the public type in pdf_view.h;
 * the most important ones are: text visibility is a conservative geometric
 * estimate (render mode, paint alpha, OCG state, clip/crop overlap), contrast
 * and overpainting are not analysed, and text inside tiling patterns is only
 * considered visible when the first tile overlaps the page.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_view_content_internal.h"
#include "pdf_view_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>


/* ------------------------------------------------------------------ */
/* Unknown / evidence accounting                                       */

static void qw_content_mark_text_unknown(QwContentScan *scan,
                                         unsigned int reason) {
    scan->incomplete_text = 1;
    scan->incomplete_visible = 1;
    scan->unknown_reason |= reason;
}

static void qw_content_mark_transparency_unknown(QwContentScan *scan,
                                                 unsigned int reason) {
    scan->incomplete_transparency = 1;
    scan->unknown_reason |= reason;
}

static void qw_content_mark_searchable_unknown(QwContentScan *scan,
                                               unsigned int reason) {
    scan->incomplete_searchable = 1;
    scan->unknown_reason |= reason;
}

static void qw_content_mark_content_unknown(QwContentScan *scan,
                                            unsigned int reason) {
    qw_content_mark_text_unknown(scan, reason);
    qw_content_mark_transparency_unknown(scan, reason);
}

static void qw_content_mark_all_unknown(QwContentScan *scan,
                                        unsigned int reason, int root_page) {
    qw_content_mark_content_unknown(scan, reason);
    if (root_page) {
        qw_content_mark_searchable_unknown(scan, reason);
    }
}

/* ------------------------------------------------------------------ */
/* Text visibility                                                     */

static int qw_content_clip_empty(const QwContentState *state) {
    return state->clip_valid &&
           (state->clip_x1 <= state->clip_x0 || state->clip_y1 <= state->clip_y0);
}

static void qw_content_clip_intersect(QwContentState *state, double x0,
                                      double y0, double x1, double y1) {
    if (x1 < x0) {
        double swap = x0;
        x0 = x1;
        x1 = swap;
    }
    if (y1 < y0) {
        double swap = y0;
        y0 = y1;
        y1 = swap;
    }
    if (!state->clip_valid) {
        state->clip_valid = 1;
        state->clip_x0 = x0;
        state->clip_y0 = y0;
        state->clip_x1 = x1;
        state->clip_y1 = y1;
        return;
    }
    if (x0 > state->clip_x0) state->clip_x0 = x0;
    if (y0 > state->clip_y0) state->clip_y0 = y0;
    if (x1 < state->clip_x1) state->clip_x1 = x1;
    if (y1 < state->clip_y1) state->clip_y1 = y1;
}

/*
 * 1 = painted and inside the visible area, 0 = definitely not visible,
 * -1 = could not approximate (caller records an unknown reason).
 */
static int qw_content_text_visible(const QwContentState *state,
                                   size_t chars) {
    double size;
    double width;
    double x0, y0, x1, y1;
    double min_x, min_y, max_x, max_y;
    QwContentMatrix combined;
    int mode = state->render_mode;

    if (state->hidden > 0) {
        return 0;
    }
    if (mode == 3 || mode == 7) {
        return 0;
    }
    if (mode < 0 || mode > 7) {
        return -1;
    }
    if (mode == 0 || mode == 4) {
        if (state->fill_alpha <= 0.0) return 0;
    } else if (mode == 1 || mode == 5) {
        if (state->stroke_alpha <= 0.0) return 0;
    } else if (mode == 2 || mode == 6) {
        if (state->fill_alpha <= 0.0 && state->stroke_alpha <= 0.0) return 0;
    } else {
        return -1;
    }
    if (!state->text_active) {
        return 0;
    }
    if (!qw_content_finite(state->font_size) || !qw_content_finite(state->hscale) ||
        !qw_content_finite(state->rise)) {
        return -1;
    }
    size = fabs(state->font_size) > 0.0 ? fabs(state->font_size) : 10.0;
    width = (double)chars * size * 0.5 * fabs(state->hscale);
    if (!(width > 0.0)) {
        width = 1.0;
    }
    if (width > 1000000.0) {
        width = 1000000.0;
    }
    combined = qw_content_multiply(&state->tm, &state->ctm);
    {
        double points_x[4];
        double points_y[4];
        double base_x = 0.0;
        double base_y = state->rise;
        double top_y = state->rise + size * 0.8;
        size_t i;
        qw_content_apply(&combined, base_x, base_y, &points_x[0], &points_y[0]);
        qw_content_apply(&combined, width, base_y, &points_x[1], &points_y[1]);
        qw_content_apply(&combined, 0.0, top_y, &points_x[2], &points_y[2]);
        qw_content_apply(&combined, width, top_y, &points_x[3], &points_y[3]);
        for (i = 0u; i < 4u; ++i) {
            if (!qw_content_finite(points_x[i]) || !qw_content_finite(points_y[i])) {
                return -1;
            }
        }
        min_x = max_x = points_x[0];
        min_y = max_y = points_y[0];
        for (i = 1u; i < 4u; ++i) {
            if (points_x[i] < min_x) min_x = points_x[i];
            if (points_x[i] > max_x) max_x = points_x[i];
            if (points_y[i] < min_y) min_y = points_y[i];
            if (points_y[i] > max_y) max_y = points_y[i];
        }
    }
    if (qw_content_clip_empty(state)) {
        return 0;
    }
    if (!state->clip_valid) {
        return -1;
    }
    x0 = min_x;
    y0 = min_y;
    x1 = max_x;
    y1 = max_y;
    if (x1 < state->clip_x0 || x0 > state->clip_x1 ||
        y1 < state->clip_y0 || y0 > state->clip_y1) {
        return 0;
    }
    return 1;
}

static void qw_content_note_text(QwContentScan *scan, const QwContentState *state,
                                 size_t chars, int root_page, int in_pattern) {
    int visible;
    scan->found_text = 1;
    if (root_page) {
        scan->found_searchable = 1;
    }
    visible = qw_content_text_visible(state, chars);
    if (visible > 0) {
        scan->found_visible = 1;
    } else if (visible < 0) {
        scan->incomplete_visible = 1;
        scan->unknown_reason |= QW_PDF_VIEW_CONTENT_UNKNOWN_VISIBILITY;
    } else if (in_pattern) {
        /* A tile that misses the page now may still be painted by repetition. */
        scan->incomplete_visible = 1;
        scan->unknown_reason |= QW_PDF_VIEW_CONTENT_UNKNOWN_VISIBILITY;
    }
}

/* ------------------------------------------------------------------ */
/* Paths and clipping                                                  */

static void qw_content_path_reset(QwContentPath *path) {
    memset(path, 0, sizeof(*path));
}

static void qw_content_path_add(QwContentPath *path, const QwContentState *state,
                                double x, double y) {
    double ux, uy;
    qw_content_apply(&state->ctm, x, y, &ux, &uy);
    if (!qw_content_finite(ux) || !qw_content_finite(uy)) {
        return;
    }
    if (!path->has_point) {
        path->has_point = 1;
        path->x0 = path->x1 = ux;
        path->y0 = path->y1 = uy;
        return;
    }
    if (ux < path->x0) path->x0 = ux;
    if (ux > path->x1) path->x1 = ux;
    if (uy < path->y0) path->y0 = uy;
    if (uy > path->y1) path->y1 = uy;
}

static void qw_content_path_finish(QwContentPath *path, QwContentState *state) {
    if (path->pending_clip) {
        if (path->has_point) {
            qw_content_clip_intersect(state, path->x0, path->y0, path->x1,
                                      path->y1);
        } else {
            /* Clipping to an empty path hides everything. */
            state->clip_valid = 1;
            state->clip_x0 = 1.0;
            state->clip_y0 = 1.0;
            state->clip_x1 = 0.0;
            state->clip_y1 = 0.0;
        }
    }
    qw_content_path_reset(path);
}

/* ------------------------------------------------------------------ */
/* Stream scanner                                                      */

static void qw_content_state_init(QwContentState *state,
                                  const QwContentScan *scan) {
    memset(state, 0, sizeof(*state));
    state->ctm = qw_content_identity();
    state->tm = qw_content_identity();
    state->tlm = qw_content_identity();
    state->font_size = 10.0;
    state->hscale = 1.0;
    state->fill_alpha = 1.0;
    state->stroke_alpha = 1.0;
    if (scan->page_box_valid) {
        state->clip_valid = 1;
        state->clip_x0 = scan->page_x0;
        state->clip_y0 = scan->page_y0;
        state->clip_x1 = scan->page_x1;
        state->clip_y1 = scan->page_y1;
    }
}

static int qw_content_operand_number(const QwContentOperand *operands,
                                     size_t count, size_t from_end,
                                     double *out) {
    const QwContentOperand *operand;
    if (count <= from_end) {
        return 0;
    }
    operand = &operands[count - 1u - from_end];
    if (operand->kind != QW_OPERAND_NUMBER) {
        return 0;
    }
    *out = operand->number;
    return 1;
}

static int qw_content_operand_name(const QwContentOperand *operands,
                                   size_t count, size_t from_end,
                                   const char **out) {
    const QwContentOperand *operand;
    if (count <= from_end) {
        return 0;
    }
    operand = &operands[count - 1u - from_end];
    if (operand->kind != QW_OPERAND_NAME) {
        return 0;
    }
    *out = operand->name;
    return 1;
}

static int qw_content_active_find(const QwContentScan *scan, QwPdfObj *stream) {
    int i;
    for (i = 0; i < scan->active_count; ++i) {
        if (scan->active[i] == stream) {
            return 1;
        }
    }
    return 0;
}

static void qw_content_scan_stream(QwContentScan *scan, const uint8_t *data,
                                   size_t size, QwPdfObj *resources,
                                   int root_page, int depth,
                                   const QwContentState *initial,
                                   int in_pattern);

static void qw_content_do_form(QwContentScan *scan, const QwContentState *state,
                               QwPdfObj *resources, QwPdfObj *form, int depth,
                               int in_pattern) {
    QwPdfObj *group;
    QwPdfObj *own_resources;
    QwPdfObj *matrix_obj;
    QwPdfObj *bbox_obj;
    QwBuffer buffer;
    QwError error;
    QwContentState child;
    int hidden_inc = 0;

    if (qw_content_active_find(scan, form)) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_CYCLE);
        return;
    }
    if (depth >= QW_CONTENT_MAX_DEPTH || scan->active_count >= QW_CONTENT_MAX_ACTIVE) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_DEPTH);
        return;
    }
    group = qw_pdf_resolve(
        scan->document, qw_pdf_stream_dict_get(scan->document, form, "Group"));
    if (qw_content_group_transparent(scan->document, group)) {
        scan->found_transparency = 1;
    }
    {
        QwPdfObj *oc = qw_pdf_resolve(
            scan->document, qw_pdf_stream_dict_get(scan->document, form, "OC"));
        if (!qw_content_oc_visible(scan->document, oc)) {
            hidden_inc = 1;
        }
    }
    own_resources = qw_pdf_resolve(
        scan->document,
        qw_pdf_stream_dict_get(scan->document, form, "Resources"));
    if (own_resources == NULL || own_resources->kind != QW_PDF_DICT) {
        own_resources = resources;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (qw_pdf_stream_decode(scan->document, form, &buffer, &error) !=
        QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_STREAM_DECODE);
        return;
    }
    if (buffer.size > QW_CONTENT_MAX_DECODED ||
        scan->decoded_bytes + buffer.size > QW_CONTENT_MAX_DECODED) {
        qw_buffer_free(&buffer);
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT);
        return;
    }
    scan->decoded_bytes += buffer.size;
    scan->active[scan->active_count++] = form;

    child = *state;
    child.hidden += hidden_inc;
    matrix_obj = qw_pdf_resolve(
        scan->document, qw_pdf_stream_dict_get(scan->document, form, "Matrix"));
    if (matrix_obj != NULL && matrix_obj->kind == QW_PDF_ARRAY &&
        matrix_obj->value.array.count >= 6u) {
        QwContentMatrix matrix;
        size_t i;
        double values[6];
        for (i = 0u; i < 6u; ++i) {
            values[i] = qw_pdf_obj_number(
                scan->document,
                qw_pdf_array_get(scan->document, matrix_obj, i),
                i == 0u || i == 3u ? 1.0 : 0.0);
        }
        matrix.a = values[0];
        matrix.b = values[1];
        matrix.c = values[2];
        matrix.d = values[3];
        matrix.e = values[4];
        matrix.f = values[5];
        child.ctm = qw_content_multiply(&matrix, &child.ctm);
    }
    bbox_obj = qw_pdf_resolve(
        scan->document, qw_pdf_stream_dict_get(scan->document, form, "BBox"));
    if (bbox_obj != NULL && bbox_obj->kind == QW_PDF_ARRAY &&
        bbox_obj->value.array.count >= 4u) {
        double bx0 = qw_pdf_obj_number(
            scan->document, qw_pdf_array_get(scan->document, bbox_obj, 0u), 0.0);
        double by0 = qw_pdf_obj_number(
            scan->document, qw_pdf_array_get(scan->document, bbox_obj, 1u), 0.0);
        double bx1 = qw_pdf_obj_number(
            scan->document, qw_pdf_array_get(scan->document, bbox_obj, 2u), 0.0);
        double by1 = qw_pdf_obj_number(
            scan->document, qw_pdf_array_get(scan->document, bbox_obj, 3u), 0.0);
        if (bx1 > bx0 && by1 > by0) {
            double ux[4];
            double uy[4];
            double min_x, max_x, min_y, max_y;
            size_t i;
            qw_content_apply(&child.ctm, bx0, by0, &ux[0], &uy[0]);
            qw_content_apply(&child.ctm, bx0, by1, &ux[1], &uy[1]);
            qw_content_apply(&child.ctm, bx1, by0, &ux[2], &uy[2]);
            qw_content_apply(&child.ctm, bx1, by1, &ux[3], &uy[3]);
            min_x = max_x = ux[0];
            min_y = max_y = uy[0];
            for (i = 1u; i < 4u; ++i) {
                if (ux[i] < min_x) min_x = ux[i];
                if (ux[i] > max_x) max_x = ux[i];
                if (uy[i] < min_y) min_y = uy[i];
                if (uy[i] > max_y) max_y = uy[i];
            }
            if (qw_content_finite(min_x) && qw_content_finite(min_y) &&
                qw_content_finite(max_x) && qw_content_finite(max_y)) {
                qw_content_clip_intersect(&child, min_x, min_y, max_x, max_y);
            }
        }
    }
    qw_content_scan_stream(scan, buffer.data, buffer.size, own_resources, 0,
                           depth + 1, &child, in_pattern);
    scan->active_count--;
    qw_buffer_free(&buffer);
}

static void qw_content_do_pattern(QwContentScan *scan,
                                  const QwContentState *state,
                                  QwPdfObj *resources, const char *name,
                                  int depth, int in_pattern) {
    QwPdfObj *pattern = qw_content_resource_named(scan->document, resources,
                                                  "Pattern", name);
    QwPdfObj *own_resources;
    QwPdfObj *matrix_obj;
    QwBuffer buffer;
    QwError error;
    QwContentState child;

    if (pattern == NULL) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_PATTERN);
        return;
    }
    if (pattern->kind != QW_PDF_STREAM) {
        /* Shading pattern (PatternType 2): no text; alpha comes from gs. */
        return;
    }
    if (qw_content_active_find(scan, pattern)) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_CYCLE);
        return;
    }
    if (depth >= QW_CONTENT_MAX_DEPTH || scan->active_count >= QW_CONTENT_MAX_ACTIVE) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_FORM_DEPTH);
        return;
    }
    own_resources = qw_pdf_resolve(
        scan->document,
        qw_pdf_stream_dict_get(scan->document, pattern, "Resources"));
    if (own_resources == NULL || own_resources->kind != QW_PDF_DICT) {
        own_resources = resources;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (qw_pdf_stream_decode(scan->document, pattern, &buffer, &error) !=
        QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_PATTERN);
        return;
    }
    if (buffer.size > QW_CONTENT_MAX_DECODED ||
        scan->decoded_bytes + buffer.size > QW_CONTENT_MAX_DECODED) {
        qw_buffer_free(&buffer);
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT);
        return;
    }
    scan->decoded_bytes += buffer.size;
    scan->active[scan->active_count++] = pattern;

    child = *state;
    matrix_obj = qw_pdf_resolve(
        scan->document, qw_pdf_stream_dict_get(scan->document, pattern, "Matrix"));
    if (matrix_obj != NULL && matrix_obj->kind == QW_PDF_ARRAY &&
        matrix_obj->value.array.count >= 6u) {
        QwContentMatrix matrix;
        size_t i;
        double values[6];
        for (i = 0u; i < 6u; ++i) {
            values[i] = qw_pdf_obj_number(
                scan->document,
                qw_pdf_array_get(scan->document, matrix_obj, i),
                i == 0u || i == 3u ? 1.0 : 0.0);
        }
        matrix.a = values[0];
        matrix.b = values[1];
        matrix.c = values[2];
        matrix.d = values[3];
        matrix.e = values[4];
        matrix.f = values[5];
        child.ctm = qw_content_multiply(&matrix, &child.ctm);
    }
    qw_content_scan_stream(scan, buffer.data, buffer.size, own_resources, 0,
                           depth + 1, &child, 1);
    scan->active_count--;
    qw_buffer_free(&buffer);
    (void)in_pattern;
}

static void qw_content_do_xobject(QwContentScan *scan,
                                  const QwContentState *state,
                                  QwPdfObj *resources, const char *name,
                                  int depth, int in_pattern) {
    QwPdfObj *xobjects = qw_content_resource_dict(scan->document, resources,
                                                  "XObject");
    QwPdfObj *stream = NULL;
    const char *subtype;
    size_t i;

    if (xobjects != NULL) {
        for (i = 0u; i < xobjects->value.dict.count; ++i) {
            if (strcmp(xobjects->value.dict.entries[i].key, name) == 0) {
                stream = qw_pdf_resolve(scan->document,
                                        xobjects->value.dict.entries[i].value);
                break;
            }
        }
    }
    if (stream == NULL || stream->kind != QW_PDF_STREAM) {
        qw_content_mark_content_unknown(scan,
                                        QW_PDF_VIEW_CONTENT_UNKNOWN_RESOURCE);
        return;
    }
    subtype = qw_pdf_obj_name(
        scan->document,
        qw_pdf_resolve(scan->document,
                       qw_pdf_stream_dict_get(scan->document, stream,
                                              "Subtype")));
    if (subtype != NULL && strcmp(subtype, "Form") == 0) {
        qw_content_do_form(scan, state, resources, stream, depth, in_pattern);
        return;
    }
    if (subtype != NULL && strcmp(subtype, "Image") == 0) {
        if (qw_content_image_transparent(scan->document, stream)) {
            scan->found_transparency = 1;
        }
        return;
    }
    /* PostScript XObjects and unknown subtypes can paint content we do not
     * understand; refuse to claim absence. */
    qw_content_mark_content_unknown(scan,
                                    QW_PDF_VIEW_CONTENT_UNKNOWN_RESOURCE);
}

static void qw_content_execute(QwContentScan *scan, QwContentLexer *lexer,
                               const char *op, const QwContentOperand *operands,
                               size_t operand_count, QwPdfObj *resources,
                               QwContentState *state, QwContentState *stack,
                               int *stack_depth, QwContentPath *path,
                               int root_page, int depth, int in_pattern) {
    if (strcmp(op, "q") == 0) {
        if (*stack_depth >= (int)QW_CONTENT_MAX_STACK) {
            qw_content_mark_all_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT, root_page);
            scan->aborted = 1;
            return;
        }
        stack[(*stack_depth)++] = *state;
        return;
    }
    if (strcmp(op, "Q") == 0) {
        if (*stack_depth > 0) {
            *state = stack[--(*stack_depth)];
        }
        return;
    }
    if (strcmp(op, "cm") == 0) {
        double a, b, c, d, e, f;
        if (qw_content_operand_number(operands, operand_count, 5u, &a) &&
            qw_content_operand_number(operands, operand_count, 4u, &b) &&
            qw_content_operand_number(operands, operand_count, 3u, &c) &&
            qw_content_operand_number(operands, operand_count, 2u, &d) &&
            qw_content_operand_number(operands, operand_count, 1u, &e) &&
            qw_content_operand_number(operands, operand_count, 0u, &f)) {
            QwContentMatrix matrix;
            matrix.a = a;
            matrix.b = b;
            matrix.c = c;
            matrix.d = d;
            matrix.e = e;
            matrix.f = f;
            state->ctm = qw_content_multiply(&matrix, &state->ctm);
        }
        return;
    }
    if (strcmp(op, "gs") == 0) {
        const char *name = NULL;
        QwPdfObj *states;
        QwPdfObj *ext = NULL;
        size_t i;
        int unknown = 0;
        if (!qw_content_operand_name(operands, operand_count, 0u, &name)) {
            return;
        }
        states = qw_content_resource_dict(scan->document, resources,
                                          "ExtGState");
        if (states != NULL) {
            for (i = 0u; i < states->value.dict.count; ++i) {
                if (strcmp(states->value.dict.entries[i].key, name) == 0) {
                    ext = qw_pdf_resolve(
                        scan->document, states->value.dict.entries[i].value);
                    break;
                }
            }
        }
        if (ext == NULL || ext->kind != QW_PDF_DICT) {
            qw_content_mark_transparency_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_RESOURCE);
            return;
        }
        {
            double fill = state->fill_alpha;
            double stroke = state->stroke_alpha;
            if (qw_content_extgstate_transparent(scan->document, ext, &fill,
                                                 &stroke, &unknown)) {
                scan->found_transparency = 1;
            }
            state->fill_alpha = fill;
            state->stroke_alpha = stroke;
            if (unknown) {
                qw_content_mark_transparency_unknown(
                    scan, QW_PDF_VIEW_CONTENT_UNKNOWN_RESOURCE);
            }
        }
        return;
    }
    if (strcmp(op, "Do") == 0) {
        const char *name = NULL;
        if (!qw_content_operand_name(operands, operand_count, 0u, &name)) {
            return;
        }
        qw_content_do_xobject(scan, state, resources, name, depth, in_pattern);
        return;
    }
    if (strcmp(op, "BDC") == 0) {
        const char *tag = NULL;
        if (qw_content_operand_name(operands, operand_count, 1u, &tag) &&
            strcmp(tag, "OC") == 0) {
            if (operand_count >= 1u &&
                operands[operand_count - 1u].kind == QW_OPERAND_NAME) {
                if (!qw_content_oc_named_visible(
                        scan->document, resources,
                        operands[operand_count - 1u].name)) {
                    state->hidden++;
                }
            } else if (operand_count >= 1u &&
                       operands[operand_count - 1u].kind == QW_OPERAND_DICT) {
                const QwContentOperand *property = &operands[operand_count - 1u];
                QwPdfObj *oc = NULL;
                if (property->name[0] != '\0') {
                    oc = qw_content_resource_named(scan->document, resources,
                                                   "Properties",
                                                   property->name);
                } else {
                    /* Inline OC dictionary: inspect /OCGs if the object was
                     * captured; the renderer ignores dict properties, so the
                     * safe default matches it. */
                    oc = NULL;
                }
                if (oc != NULL && !qw_content_oc_visible(scan->document, oc)) {
                    state->hidden++;
                }
            }
        }
        return;
    }
    if (strcmp(op, "BMC") == 0) {
        return;
    }
    if (strcmp(op, "EMC") == 0) {
        if (state->hidden > 0) {
            state->hidden--;
        }
        return;
    }
    if (strcmp(op, "BT") == 0) {
        state->tm = qw_content_identity();
        state->tlm = state->tm;
        state->text_active = 1;
        return;
    }
    if (strcmp(op, "ET") == 0) {
        state->text_active = 0;
        return;
    }
    if (strcmp(op, "Tf") == 0) {
        const char *name = NULL;
        double size = 0.0;
        if (qw_content_operand_name(operands, operand_count, 1u, &name) &&
            qw_content_operand_number(operands, operand_count, 0u, &size)) {
            state->font_size = size;
        }
        return;
    }
    if (strcmp(op, "Td") == 0 || strcmp(op, "TD") == 0) {
        double tx = 0.0;
        double ty = 0.0;
        if (qw_content_operand_number(operands, operand_count, 1u, &tx) &&
            qw_content_operand_number(operands, operand_count, 0u, &ty)) {
            qw_content_translate_pre(&state->tlm, tx, ty);
            state->tm = state->tlm;
            if (strcmp(op, "TD") == 0) {
                state->leading = -ty;
            }
        }
        return;
    }
    if (strcmp(op, "Tm") == 0) {
        double a, b, c, d, e, f;
        if (qw_content_operand_number(operands, operand_count, 5u, &a) &&
            qw_content_operand_number(operands, operand_count, 4u, &b) &&
            qw_content_operand_number(operands, operand_count, 3u, &c) &&
            qw_content_operand_number(operands, operand_count, 2u, &d) &&
            qw_content_operand_number(operands, operand_count, 1u, &e) &&
            qw_content_operand_number(operands, operand_count, 0u, &f)) {
            state->tm.a = a;
            state->tm.b = b;
            state->tm.c = c;
            state->tm.d = d;
            state->tm.e = e;
            state->tm.f = f;
            state->tlm = state->tm;
        }
        return;
    }
    if (strcmp(op, "T*") == 0) {
        qw_content_translate_pre(&state->tlm, 0.0, -state->leading);
        state->tm = state->tlm;
        return;
    }
    if (strcmp(op, "TL") == 0) {
        double leading = 0.0;
        if (qw_content_operand_number(operands, operand_count, 0u, &leading)) {
            state->leading = leading;
        }
        return;
    }
    if (strcmp(op, "Tz") == 0) {
        double percent = 100.0;
        if (qw_content_operand_number(operands, operand_count, 0u, &percent)) {
            state->hscale = percent / 100.0;
        }
        return;
    }
    if (strcmp(op, "Ts") == 0) {
        double rise = 0.0;
        if (qw_content_operand_number(operands, operand_count, 0u, &rise)) {
            state->rise = rise;
        }
        return;
    }
    if (strcmp(op, "Tr") == 0) {
        double mode = 0.0;
        if (qw_content_operand_number(operands, operand_count, 0u, &mode) &&
            mode >= 0.0 && mode <= 7.0) {
            state->render_mode = (int)mode;
        } else {
            scan->incomplete_visible = 1;
            scan->unknown_reason |= QW_PDF_VIEW_CONTENT_UNKNOWN_VISIBILITY;
        }
        return;
    }
    if (strcmp(op, "Tj") == 0 || strcmp(op, "'") == 0 ||
        strcmp(op, "\"") == 0) {
        const QwContentOperand *operand = NULL;
        if (operand_count >= 1u) {
            operand = &operands[operand_count - 1u];
        }
        if (strcmp(op, "'") == 0 || strcmp(op, "\"") == 0) {
            qw_content_translate_pre(&state->tlm, 0.0, -state->leading);
            state->tm = state->tlm;
        }
        if (operand != NULL && operand->kind == QW_OPERAND_STRING &&
            operand->string_bytes > 0u) {
            qw_content_note_text(scan, state, operand->string_bytes, root_page,
                                 in_pattern);
        }
        return;
    }
    if (strcmp(op, "TJ") == 0) {
        const QwContentOperand *operand = NULL;
        if (operand_count >= 1u) {
            operand = &operands[operand_count - 1u];
        }
        if (operand != NULL && operand->kind == QW_OPERAND_ARRAY &&
            operand->has_string && operand->string_bytes > 0u) {
            qw_content_note_text(scan, state, operand->string_bytes, root_page,
                                 in_pattern);
        }
        return;
    }
    if (strcmp(op, "m") == 0 || strcmp(op, "l") == 0) {
        double x = 0.0;
        double y = 0.0;
        if (qw_content_operand_number(operands, operand_count, 1u, &x) &&
            qw_content_operand_number(operands, operand_count, 0u, &y)) {
            qw_content_path_add(path, state, x, y);
        }
        return;
    }
    if (strcmp(op, "c") == 0) {
        double x1, y1, x2, y2, x3, y3;
        if (qw_content_operand_number(operands, operand_count, 5u, &x1) &&
            qw_content_operand_number(operands, operand_count, 4u, &y1) &&
            qw_content_operand_number(operands, operand_count, 3u, &x2) &&
            qw_content_operand_number(operands, operand_count, 2u, &y2) &&
            qw_content_operand_number(operands, operand_count, 1u, &x3) &&
            qw_content_operand_number(operands, operand_count, 0u, &y3)) {
            qw_content_path_add(path, state, x1, y1);
            qw_content_path_add(path, state, x2, y2);
            qw_content_path_add(path, state, x3, y3);
        }
        return;
    }
    if (strcmp(op, "v") == 0 || strcmp(op, "y") == 0) {
        double x1, y1, x2, y2;
        if (qw_content_operand_number(operands, operand_count, 3u, &x1) &&
            qw_content_operand_number(operands, operand_count, 2u, &y1) &&
            qw_content_operand_number(operands, operand_count, 1u, &x2) &&
            qw_content_operand_number(operands, operand_count, 0u, &y2)) {
            qw_content_path_add(path, state, x1, y1);
            qw_content_path_add(path, state, x2, y2);
        }
        return;
    }
    if (strcmp(op, "re") == 0) {
        double x, y, w, h;
        if (qw_content_operand_number(operands, operand_count, 3u, &x) &&
            qw_content_operand_number(operands, operand_count, 2u, &y) &&
            qw_content_operand_number(operands, operand_count, 1u, &w) &&
            qw_content_operand_number(operands, operand_count, 0u, &h)) {
            qw_content_path_add(path, state, x, y);
            qw_content_path_add(path, state, x + w, y);
            qw_content_path_add(path, state, x + w, y + h);
            qw_content_path_add(path, state, x, y + h);
        }
        return;
    }
    if (strcmp(op, "h") == 0) {
        return;
    }
    if (strcmp(op, "W") == 0 || strcmp(op, "W*") == 0) {
        path->pending_clip = 1;
        return;
    }
    if (strcmp(op, "n") == 0 || strcmp(op, "f") == 0 ||
        strcmp(op, "F") == 0 || strcmp(op, "f*") == 0 ||
        strcmp(op, "S") == 0 || strcmp(op, "s") == 0 ||
        strcmp(op, "B") == 0 || strcmp(op, "B*") == 0 ||
        strcmp(op, "b") == 0 || strcmp(op, "b*") == 0) {
        qw_content_path_finish(path, state);
        return;
    }
    if (strcmp(op, "scn") == 0 || strcmp(op, "SCN") == 0) {
        const char *name = NULL;
        if (operand_count >= 1u &&
            operands[operand_count - 1u].kind == QW_OPERAND_NAME) {
            name = operands[operand_count - 1u].name;
            qw_content_do_pattern(scan, state, resources, name, depth,
                                  in_pattern);
        }
        return;
    }
    if (strcmp(op, "sh") == 0) {
        return;
    }
    if (strcmp(op, "BI") == 0) {
        size_t before = lexer->pos;
        if (!qw_content_skip_inline_image(lexer, scan)) {
            lexer->pos = before;
            qw_content_mark_all_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_INLINE_IMAGE, root_page);
            scan->aborted = 1;
        }
        return;
    }
}

static void qw_content_scan_stream(QwContentScan *scan, const uint8_t *data,
                                   size_t size, QwPdfObj *resources,
                                   int root_page, int depth,
                                   const QwContentState *initial,
                                   int in_pattern) {
    QwContentLexer lexer;
    QwContentOperand operands[QW_CONTENT_MAX_OPERANDS];
    size_t operand_count = 0u;
    QwContentState state;
    QwContentState stack[QW_CONTENT_MAX_STACK];
    int stack_depth = 0;
    QwContentPath path;
    char token[QW_CONTENT_NAME_CAP];

    if (data == NULL || size == 0u) {
        return;
    }
    memset(&lexer, 0, sizeof(lexer));
    lexer.data = data;
    lexer.size = size;
    state = *initial;
    qw_content_path_reset(&path);

    while (lexer.pos < lexer.size && !scan->aborted) {
        uint8_t c;
        qw_content_skip_ws(&lexer);
        if (lexer.pos >= lexer.size) {
            break;
        }
        if (scan->ops >= QW_CONTENT_MAX_OPS) {
            qw_content_mark_all_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT, root_page);
            scan->aborted = 1;
            break;
        }
        scan->ops++;
        c = lexer.data[lexer.pos];
        if (c == '(') {
            size_t bytes = 0u;
            if (!qw_content_read_literal(&lexer, &bytes)) {
                lexer.error = 1;
                break;
            }
            if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                QwContentOperand *operand = &operands[operand_count++];
                memset(operand, 0, sizeof(*operand));
                operand->kind = QW_OPERAND_STRING;
                operand->string_bytes = bytes;
                operand->has_string = bytes > 0u ? 1 : 0;
            }
            continue;
        }
        if (c == '<') {
            if (lexer.pos + 1u < lexer.size &&
                lexer.data[lexer.pos + 1u] == '<') {
                if (!qw_content_skip_dict(&lexer)) {
                    lexer.error = 1;
                    break;
                }
                if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                    QwContentOperand *operand = &operands[operand_count++];
                    memset(operand, 0, sizeof(*operand));
                    operand->kind = QW_OPERAND_DICT;
                }
            } else {
                size_t bytes = 0u;
                if (!qw_content_read_hex(&lexer, &bytes)) {
                    lexer.error = 1;
                    break;
                }
                if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                    QwContentOperand *operand = &operands[operand_count++];
                    memset(operand, 0, sizeof(*operand));
                    operand->kind = QW_OPERAND_STRING;
                    operand->string_bytes = bytes;
                    operand->has_string = bytes > 0u ? 1 : 0;
                }
            }
            continue;
        }
        if (c == '[') {
            size_t bytes = 0u;
            int has_string = 0;
            if (!qw_content_skip_array(&lexer, &bytes, &has_string)) {
                lexer.error = 1;
                break;
            }
            if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                QwContentOperand *operand = &operands[operand_count++];
                memset(operand, 0, sizeof(*operand));
                operand->kind = QW_OPERAND_ARRAY;
                operand->string_bytes = bytes;
                operand->has_string = has_string;
            }
            continue;
        }
        if (c == '/') {
            if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                QwContentOperand *operand = &operands[operand_count++];
                memset(operand, 0, sizeof(*operand));
                operand->kind = QW_OPERAND_NAME;
                if (!qw_content_read_name(&lexer, operand->name,
                                          sizeof(operand->name),
                                          &operand->name_length)) {
                    lexer.error = 1;
                    break;
                }
            } else {
                char scratch[QW_CONTENT_NAME_CAP];
                size_t length = 0u;
                (void)qw_content_read_name(&lexer, scratch, sizeof(scratch),
                                           &length);
            }
            continue;
        }
        if (c == ']' || c == '>' || c == ')' || c == '}' || c == '{') {
            lexer.error = 1;
            break;
        }
        {
            size_t length = qw_content_read_word(&lexer, token, sizeof(token));
            if (length == 0u) {
                lexer.error = 1;
                break;
            }
            {
                char *stop = NULL;
                double number;
                if (length + 1u < sizeof(token) &&
                    (token[0] == '+' || token[0] == '-' || token[0] == '.' ||
                     (token[0] >= '0' && token[0] <= '9'))) {
                    number = strtod(token, &stop);
                    if (stop != token && *stop == '\0') {
                        if (operand_count < QW_CONTENT_MAX_OPERANDS) {
                            QwContentOperand *operand = &operands[operand_count++];
                            memset(operand, 0, sizeof(*operand));
                            operand->kind = QW_OPERAND_NUMBER;
                            operand->number = number;
                        }
                        continue;
                    }
                }
            }
            qw_content_execute(scan, &lexer, token, operands, operand_count,
                               resources, &state, stack, &stack_depth, &path,
                               root_page, depth, in_pattern);
            operand_count = 0u;
        }
    }

    if (lexer.error) {
        qw_content_mark_all_unknown(
            scan, QW_PDF_VIEW_CONTENT_UNKNOWN_SYNTAX, root_page);
    }
}

/* ------------------------------------------------------------------ */
/* Annotation appearances                                              */

static QwPdfObj *qw_content_annotation_appearance(QwPdfDocument *document,
                                                  QwPdfObj *annotation) {
    QwPdfObj *ap = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, annotation, "AP"));
    QwPdfObj *normal;
    if (ap == NULL || ap->kind != QW_PDF_DICT) {
        return NULL;
    }
    normal = qw_pdf_resolve(document, qw_pdf_dict_get(document, ap, "N"));
    if (normal == NULL) {
        return NULL;
    }
    if (normal->kind == QW_PDF_STREAM) {
        return normal;
    }
    if (normal->kind == QW_PDF_DICT) {
        const char *state = qw_pdf_obj_name(
            document, qw_pdf_dict_get(document, annotation, "AS"));
        if (state != NULL) {
            size_t i;
            for (i = 0u; i < normal->value.dict.count; ++i) {
                if (strcmp(normal->value.dict.entries[i].key, state) == 0) {
                    return qw_pdf_resolve(
                        document, normal->value.dict.entries[i].value);
                }
            }
        }
        if (normal->value.dict.count > 0u) {
            return qw_pdf_resolve(document,
                                  normal->value.dict.entries[0].value);
        }
    }
    return NULL;
}

static int qw_content_array_box(QwPdfDocument *document, QwPdfObj *box,
                                double values[4]) {
    size_t i;
    box = qw_pdf_resolve(document, box);
    if (box == NULL || box->kind != QW_PDF_ARRAY ||
        box->value.array.count < 4u) {
        return 0;
    }
    for (i = 0u; i < 4u; ++i) {
        values[i] = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, box, i), 0.0);
    }
    return 1;
}

static void qw_content_scan_annotations(QwContentScan *scan, int depth) {
    QwPdfObj *annots = qw_pdf_resolve(
        scan->document,
        qw_pdf_dict_get(scan->document, scan->page->dict, "Annots"));
    size_t count;
    size_t i;

    if (annots == NULL || annots->kind == QW_PDF_NULL) {
        return;
    }
    if (annots->kind != QW_PDF_ARRAY) {
        qw_content_mark_content_unknown(
            scan, QW_PDF_VIEW_CONTENT_UNKNOWN_ANNOTATION);
        return;
    }
    count = annots->value.array.count;
    for (i = 0u; i < count; ++i) {
        QwPdfObj *annotation = qw_pdf_resolve(
            scan->document,
            qw_pdf_array_get(scan->document, annots, i));
        QwPdfObj *appearance;
        QwPdfObj *oc;
        QwPdfObj *appearance_oc;
        QwPdfObj *own_resources;
        QwPdfObj *matrix_obj;
        double bbox[4];
        double rect[4];
        int has_bbox = 0;
        int has_rect = 0;
        int hidden_inc = 0;
        QwContentState state;
        QwBuffer buffer;
        QwError error;

        if (annotation == NULL || annotation->kind != QW_PDF_DICT) {
            continue;
        }
        appearance = qw_content_annotation_appearance(scan->document, annotation);
        if (appearance == NULL || appearance->kind != QW_PDF_STREAM) {
            continue;
        }
        oc = qw_pdf_resolve(
            scan->document, qw_pdf_dict_get(scan->document, annotation, "OC"));
        if (!qw_content_oc_visible(scan->document, oc)) {
            hidden_inc = 1;
        }
        appearance_oc = qw_pdf_resolve(
            scan->document,
            qw_pdf_stream_dict_get(scan->document, appearance, "OC"));
        if (!qw_content_oc_visible(scan->document, appearance_oc)) {
            hidden_inc = 1;
        }
        own_resources = qw_pdf_resolve(
            scan->document,
            qw_pdf_stream_dict_get(scan->document, appearance, "Resources"));
        if (own_resources == NULL || own_resources->kind != QW_PDF_DICT) {
            own_resources = scan->page_resources;
        }
        has_bbox = qw_content_array_box(
            scan->document,
            qw_pdf_stream_dict_get(scan->document, appearance, "BBox"), bbox);
        has_rect = qw_content_array_box(
            scan->document, qw_pdf_dict_get(scan->document, annotation, "Rect"),
            rect);
        qw_error_clear(&error);
        qw_buffer_init(&buffer);
        if (qw_pdf_stream_decode(scan->document, appearance, &buffer, &error) !=
            QW_STATUS_OK) {
            qw_buffer_free(&buffer);
            qw_content_mark_content_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_ANNOTATION);
            continue;
        }
        if (buffer.size > QW_CONTENT_MAX_DECODED ||
            scan->decoded_bytes + buffer.size > QW_CONTENT_MAX_DECODED) {
            qw_buffer_free(&buffer);
            qw_content_mark_content_unknown(
                scan, QW_PDF_VIEW_CONTENT_UNKNOWN_OP_LIMIT);
            continue;
        }
        scan->decoded_bytes += buffer.size;
        qw_content_state_init(&state, scan);
        state.hidden += hidden_inc;
        if (has_bbox && has_rect && bbox[2] > bbox[0] && bbox[3] > bbox[1] &&
            rect[2] > rect[0] && rect[3] > rect[1]) {
            double sx = (rect[2] - rect[0]) / (bbox[2] - bbox[0]);
            double sy = (rect[3] - rect[1]) / (bbox[3] - bbox[1]);
            QwContentMatrix placement;
            placement.a = sx;
            placement.b = 0.0;
            placement.c = 0.0;
            placement.d = sy;
            placement.e = rect[0] - bbox[0] * sx;
            placement.f = rect[1] - bbox[1] * sy;
            state.ctm = qw_content_multiply(&placement, &state.ctm);
        }
        matrix_obj = qw_pdf_resolve(
            scan->document,
            qw_pdf_stream_dict_get(scan->document, appearance, "Matrix"));
        if (matrix_obj != NULL && matrix_obj->kind == QW_PDF_ARRAY &&
            matrix_obj->value.array.count >= 6u) {
            QwContentMatrix matrix;
            size_t m;
            double values[6];
            for (m = 0u; m < 6u; ++m) {
                values[m] = qw_pdf_obj_number(
                    scan->document,
                    qw_pdf_array_get(scan->document, matrix_obj, m),
                    m == 0u || m == 3u ? 1.0 : 0.0);
            }
            matrix.a = values[0];
            matrix.b = values[1];
            matrix.c = values[2];
            matrix.d = values[3];
            matrix.e = values[4];
            matrix.f = values[5];
            state.ctm = qw_content_multiply(&matrix, &state.ctm);
        }
        if (has_rect && rect[2] > rect[0] && rect[3] > rect[1]) {
            qw_content_clip_intersect(&state, rect[0], rect[1], rect[2],
                                      rect[3]);
        }
        qw_content_scan_stream(scan, buffer.data, buffer.size, own_resources, 0,
                               depth + 1, &state, 0);
        qw_buffer_free(&buffer);
    }
}

/* ------------------------------------------------------------------ */
/* Public entry point                                                  */

static int qw_content_tri(int found, int incomplete) {
    if (found) {
        return 1;
    }
    return incomplete ? -1 : 0;
}

QwStatus qw_pdf_view_page_content_flags(const QwPdfViewDoc *doc, size_t index,
                                        QwPdfViewPageContentFlags *out_flags) {
    const QwPdfPage *page;
    QwContentScan scan;
    QwContentState initial;
    const uint8_t *content = NULL;
    size_t content_size = 0u;

    if (out_flags == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_flags, 0, sizeof(*out_flags));
    out_flags->struct_size = sizeof(*out_flags);
    out_flags->has_text = -1;
    out_flags->has_visible_text = -1;
    out_flags->has_searchable_text = -1;
    out_flags->has_transparency = -1;
    if (doc == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&scan, 0, sizeof(scan));
    scan.document = doc->document;
    scan.page = page;
    scan.page_resources =
        qw_pdf_resolve(doc->document, page->resources);
    if (scan.page_resources == NULL ||
        scan.page_resources->kind != QW_PDF_DICT) {
        scan.page_resources = NULL;
    }
    if (page->has_crop) {
        scan.page_x0 = page->crop_x0 < page->crop_x1 ? page->crop_x0
                                                     : page->crop_x1;
        scan.page_x1 = page->crop_x0 < page->crop_x1 ? page->crop_x1
                                                     : page->crop_x0;
        scan.page_y0 = page->crop_y0 < page->crop_y1 ? page->crop_y0
                                                     : page->crop_y1;
        scan.page_y1 = page->crop_y0 < page->crop_y1 ? page->crop_y1
                                                     : page->crop_y0;
    } else {
        scan.page_x0 = page->media_x0 < page->media_x1 ? page->media_x0
                                                       : page->media_x1;
        scan.page_x1 = page->media_x0 < page->media_x1 ? page->media_x1
                                                       : page->media_x0;
        scan.page_y0 = page->media_y0 < page->media_y1 ? page->media_y0
                                                       : page->media_y1;
        scan.page_y1 = page->media_y0 < page->media_y1 ? page->media_y1
                                                       : page->media_y0;
    }
    scan.page_box_valid = scan.page_x1 > scan.page_x0 &&
                          scan.page_y1 > scan.page_y0;

    if (!qw_content_page_streams_supported(doc->document, page)) {
        qw_content_mark_all_unknown(
            &scan, QW_PDF_VIEW_CONTENT_UNKNOWN_CONTENT_FILTER, 1);
    }
    {
        QwPdfObj *page_group = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, page->dict, "Group"));
        if (qw_content_group_transparent(doc->document, page_group)) {
            scan.found_transparency = 1;
        }
    }
    qw_content_state_init(&initial, &scan);
    if (page->content.data != NULL && page->content.size > 0u) {
        content = page->content.data;
        content_size = page->content.size;
        qw_content_scan_stream(&scan, content, content_size, scan.page_resources,
                               1, 0, &initial, 0);
    }
    if (!scan.aborted) {
        qw_content_scan_annotations(&scan, 0);
    }
    if (!scan.page_box_valid) {
        scan.incomplete_visible = 1;
        scan.unknown_reason |= QW_PDF_VIEW_CONTENT_UNKNOWN_VISIBILITY;
    }
    out_flags->has_text = qw_content_tri(scan.found_text, scan.incomplete_text);
    out_flags->has_visible_text =
        qw_content_tri(scan.found_visible, scan.incomplete_visible);
    out_flags->has_searchable_text =
        qw_content_tri(scan.found_searchable, scan.incomplete_searchable);
    out_flags->has_transparency =
        qw_content_tri(scan.found_transparency, scan.incomplete_transparency);
    out_flags->unknown_reason = scan.unknown_reason;
    return QW_STATUS_OK;
}
