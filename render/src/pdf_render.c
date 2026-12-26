/*
 * Content stream interpreter (v1): paths, graphics state and colours.
 *
 * Tokenising is intentionally small and local: the parser in quirewise-pdf owns
 * the object model, this file only walks the decoded page content bytes.
 */

#include "quirewise/pdf_render/pdf_render.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "pdf_render_lexer.h"

#include "pdf_render_internal.h"


static char *qw_pdf_render_strdup(const char *text) {
    size_t length;
    char *copy;

    if (text == NULL) {
        return NULL;
    }
    length = strlen(text);
    copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        memcpy(copy, text, length + 1u);
    }
    return copy;
}

QwPdfRenderMatrix qw_pdf_identity(void) {
    QwPdfRenderMatrix matrix;
    matrix.a = 1.0;
    matrix.b = 0.0;
    matrix.c = 0.0;
    matrix.d = 1.0;
    matrix.e = 0.0;
    matrix.f = 0.0;
    return matrix;
}

QwPdfRenderMatrix qw_pdf_multiply(QwPdfRenderMatrix left,
                                         QwPdfRenderMatrix right) {
    QwPdfRenderMatrix result;
    result.a = left.a * right.a + left.b * right.c;
    result.b = left.a * right.b + left.b * right.d;
    result.c = left.c * right.a + left.d * right.c;
    result.d = left.c * right.b + left.d * right.d;
    result.e = left.e * right.a + left.f * right.c + right.e;
    result.f = left.e * right.b + left.f * right.d + right.f;
    return result;
}

QwPdfRenderOp *qw_pdf_emit(QwPdfInterpreter *interpreter,
                                  uint32_t kind) {
    QwPdfRenderOp *op;

    if (interpreter->oc_hidden > 0) {
        return NULL;
    }
    if (interpreter->op_count >= QW_PDF_MAX_OPS) {
        interpreter->stop = 1;
        return NULL;
    }
    if (interpreter->op_count == interpreter->op_capacity) {
        size_t next = interpreter->op_capacity == 0u
                          ? 64u
                          : interpreter->op_capacity * 2u;
        QwPdfRenderOp *grown = (QwPdfRenderOp *)realloc(
            interpreter->ops, next * sizeof(QwPdfRenderOp));
        if (grown == NULL) {
            interpreter->stop = 1;
            return NULL;
        }
        interpreter->ops = grown;
        interpreter->op_capacity = next;
    }
    op = &interpreter->ops[interpreter->op_count++];
    memset(op, 0, sizeof(*op));
    op->kind = kind;
    op->size = (uint32_t)sizeof(QwPdfRenderOp);
    op->ctm = interpreter->state.ctm;
    return op;
}

static int qw_pdf_operand(QwPdfInterpreter *interpreter, size_t index,
                          double *out) {
    if (index >= interpreter->operand_count) {
        return 0;
    }
    *out = interpreter->operands[interpreter->operand_count - 1u - index];
    return 1;
}

static void qw_pdf_reset_path(QwPdfInterpreter *interpreter) {
    interpreter->path_open = 0;
    interpreter->pending_clip = 0;
    interpreter->pending_clip_rule = QW_PDF_FILL_RULE_NONZERO;
}

static void qw_pdf_paint_begin(QwPdfInterpreter *interpreter) {
    if (!interpreter->path_open) {
        return;
    }
    if (interpreter->pending_clip) {
        QwPdfRenderOp *clip = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLIP);
        if (clip != NULL) {
            clip->data.paint.rule = interpreter->pending_clip_rule;
        }
        interpreter->pending_clip = 0;
    }
}

static void qw_pdf_emit_fill(QwPdfInterpreter *interpreter, int rule) {
    QwPdfRenderOp *op;
    qw_pdf_paint_begin(interpreter);
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_FILL);
    if (op != NULL) {
        op->data.paint.rule = rule;
        op->data.paint.pattern_index = interpreter->pattern_count
                                           ? interpreter->state.fill_pattern : 0;
    }
}

static void qw_pdf_emit_stroke(QwPdfInterpreter *interpreter) {
    QwPdfRenderOp *op;
    qw_pdf_paint_begin(interpreter);
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_STROKE);
    if (op != NULL) {
        op->data.paint.pattern_index = interpreter->pattern_count
                                           ? interpreter->state.stroke_pattern : 0;
    }
}

static void qw_pdf_set_color(QwPdfInterpreter *interpreter, int fill,
                             double r, double g, double b) {
    QwPdfRenderOp *op = qw_pdf_emit(
        interpreter, fill ? QW_PDF_RENDER_OP_SET_FILL_COLOR
                          : QW_PDF_RENDER_OP_SET_STROKE_COLOR);
    double *target = fill ? interpreter->state.fill : interpreter->state.stroke;
    if (r < 0.0) r = 0.0;
    if (g < 0.0) g = 0.0;
    if (b < 0.0) b = 0.0;
    if (r > 1.0) r = 1.0;
    if (g > 1.0) g = 1.0;
    if (b > 1.0) b = 1.0;
    if (op != NULL) {
        if (fill) interpreter->state.fill_pattern = -1;
        else interpreter->state.stroke_pattern = -1;
    }
    target[0] = r;
    target[1] = g;
    target[2] = b;
    if (op != NULL) {
        op->data.color.r = r;
        op->data.color.g = g;
        op->data.color.b = b;
    }
}

static void qw_pdf_cmyk(double c, double m, double y, double k,
                        double *out_r, double *out_g, double *out_b) {
    *out_r = (1.0 - c) * (1.0 - k);
    *out_g = (1.0 - m) * (1.0 - k);
    *out_b = (1.0 - y) * (1.0 - k);
}

QwPdfRenderMatrix qw_pdf_translate(double tx, double ty) {
    QwPdfRenderMatrix matrix = {1.0, 0.0, 0.0, 1.0, tx, ty};
    return matrix;
}

/* Apply Tz and Ts in text space. Tm and the line matrix stay unmodified. */

/* Polls the cancellation token bound to the current call. Returns 1 and
 * stops the interpreter once cancellation was requested. */
int qw_pdf_poll_cancel(QwPdfInterpreter *interpreter) {
    if (!qw_pdf_view_cancel_poll()) {
        return 0;
    }
    interpreter->cancelled = 1;
    interpreter->stop = 1;
    return 1;
}

/* Replay only arrays consumed by TJ. Keep a slice of the stream instead of
 * truncating long, finely kerned lines to a fixed number of operands. */

static int qw_pdf_ensure_image_capacity(QwPdfInterpreter *interpreter) {
    if (interpreter->image_count < interpreter->image_capacity) {
        return 1;
    }
    {
        size_t next = interpreter->image_capacity == 0u
                          ? 4u
                          : interpreter->image_capacity * 2u;
        QwPdfRenderImageEntry *grown = (QwPdfRenderImageEntry *)realloc(
            interpreter->images, next * sizeof(QwPdfRenderImageEntry));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->images = grown;
        interpreter->image_capacity = next;
    }
    return 1;
}

static int qw_pdf_image_use_matches(const QwPdfInterpreter *interpreter,
                                    const QwPdfImageResourceUse *use,
                                    const QwPdfViewImage *source,
                                    const QwPdfViewImageResourceId *resource_id,
                                    int flip_x, int flip_y) {
    const QwPdfRenderImageEntry *entry;
    if (use->object_number != resource_id->object_number ||
        use->generation != resource_id->generation ||
        use->flip_x != flip_x || use->flip_y != flip_y ||
        use->width != source->width || use->height != source->height ||
        use->bits_per_component != source->bits_per_component ||
        use->color_components != source->color_components ||
        use->has_decode != (source->has_decode != 0) ||
        use->size != source->size ||
        use->has_mask !=
            (source->mask != NULL && source->mask_size > 0u ? 1 : 0) ||
        use->mask_size != source->mask_size ||
        use->mask_width != source->mask_width ||
        use->mask_height != source->mask_height ||
        use->image_index >= interpreter->image_count) {
        return 0;
    }
    if (memcmp(use->decode, source->decode, sizeof(use->decode)) != 0) {
        return 0;
    }
    entry = &interpreter->images[use->image_index];
    return entry->media_type != NULL && source->media_type != NULL &&
           strcmp(entry->media_type, source->media_type) == 0;
}

static void qw_pdf_remember_image_use(QwPdfInterpreter *interpreter,
                                      const QwPdfViewImageResourceId *resource_id,
                                      const QwPdfViewImage *source,
                                      int flip_x, int flip_y,
                                      uint32_t image_index) {
    QwPdfImageResourceUse *use;
    if (resource_id == NULL || resource_id->object_number == 0u) {
        return;
    }
    if (interpreter->image_use_count == interpreter->image_use_capacity) {
        size_t next = interpreter->image_use_capacity == 0u
                          ? 4u
                          : interpreter->image_use_capacity * 2u;
        QwPdfImageResourceUse *grown = (QwPdfImageResourceUse *)realloc(
            interpreter->image_uses, next * sizeof(QwPdfImageResourceUse));
        if (grown == NULL) {
            /* Reuse is an optimisation; the emitted entry stays valid. */
            return;
        }
        interpreter->image_uses = grown;
        interpreter->image_use_capacity = next;
    }
    use = &interpreter->image_uses[interpreter->image_use_count++];
    memset(use, 0, sizeof(*use));
    use->object_number = resource_id->object_number;
    use->generation = resource_id->generation;
    use->image_index = image_index;
    use->width = source->width;
    use->height = source->height;
    use->bits_per_component = source->bits_per_component;
    use->color_components = source->color_components;
    use->flip_x = flip_x;
    use->flip_y = flip_y;
    use->has_decode = source->has_decode != 0 ? 1 : 0;
    memcpy(use->decode, source->decode, sizeof(use->decode));
    use->size = source->size;
    use->has_mask = source->mask != NULL && source->mask_size > 0u ? 1 : 0;
    use->mask_size = source->mask_size;
    use->mask_width = source->mask_width;
    use->mask_height = source->mask_height;
}

static void qw_pdf_emit_image_entry(
    QwPdfInterpreter *interpreter, const QwPdfViewImage *source,
    const QwPdfViewImageResourceId *resource_id) {
    QwPdfRenderImageEntry *entry;
    QwPdfRenderOp *op;
    int flip_x;
    int flip_y;
    size_t use_index;
    if (!source->visible) return;
    if (source->data == NULL || source->size == 0u) {
        return;
    }
    flip_x = interpreter->state.ctm.a < 0.0 ? 1 : 0;
    flip_y = interpreter->state.ctm.d < 0.0 ? 1 : 0;
    if (resource_id != NULL && resource_id->object_number != 0u) {
        for (use_index = 0u; use_index < interpreter->image_use_count;
             ++use_index) {
            const QwPdfImageResourceUse *use =
                &interpreter->image_uses[use_index];
            if (!qw_pdf_image_use_matches(interpreter, use, source,
                                          resource_id, flip_x, flip_y)) {
                continue;
            }
            op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_IMAGE);
            if (op == NULL) {
                return;
            }
            op->data.image.x = 0.0;
            op->data.image.y = 0.0;
            op->data.image.width = 1.0;
            op->data.image.height = 1.0;
            op->data.image.image_index = use->image_index;
            return;
        }
    }
    if (!qw_pdf_ensure_image_capacity(interpreter)) {
        return;
    }
    entry = &interpreter->images[interpreter->image_count];
    memset(entry, 0, sizeof(*entry));
    entry->data = (const uint8_t *)malloc(source->size);
    if (entry->data == NULL) {
        interpreter->stop = 1;
        return;
    }
    memcpy((void *)entry->data, source->data, source->size);
    entry->size = source->size;
    entry->media_type = qw_pdf_render_strdup(source->media_type);
    entry->width = source->width;
    entry->height = source->height;
    entry->bits_per_component = source->bits_per_component;
    entry->color_components = source->color_components;
    entry->has_decode = source->has_decode;
    memcpy(entry->decode, source->decode, sizeof(entry->decode));
    entry->flip_x = flip_x;
    entry->flip_y = flip_y;
    if (source->mask != NULL && source->mask_size > 0u) {
        uint8_t *mask_copy = (uint8_t *)malloc(source->mask_size);
        if (mask_copy != NULL) {
            memcpy(mask_copy, source->mask, source->mask_size);
            entry->mask = mask_copy;
            entry->mask_size = source->mask_size;
            entry->mask_width = source->mask_width;
            entry->mask_height = source->mask_height;
        }
    }
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_IMAGE);
    if (op == NULL) {
        free((void *)entry->data);
        free((void *)entry->media_type);
        free((void *)entry->mask);
        return;
    }
    op->data.image.x = 0.0;
    op->data.image.y = 0.0;
    op->data.image.width = 1.0;
    op->data.image.height = 1.0;
    op->data.image.image_index = (uint32_t)interpreter->image_count;
    qw_pdf_remember_image_use(interpreter, resource_id, source, flip_x, flip_y,
                              (uint32_t)interpreter->image_count);
    ++interpreter->image_count;
}

static void qw_pdf_emit_image(QwPdfInterpreter *interpreter,
                              const char *name) {
    size_t i;
    if (name == NULL || name[0] == '\0') return;
    /* A form can shadow a page XObject with the same resource name. The
     * view's child scope already handles forms without a Resources dict. */
    if (interpreter->scope_depth <= 1u && interpreter->page_images != NULL) {
        for (i = 0u; i < interpreter->page_images->count; ++i) {
            const QwPdfViewImage *source = &interpreter->page_images->items[i];
            if (source->name != NULL && strcmp(source->name, name) == 0) {
                QwPdfViewImageResourceId resource_id;
                memset(&resource_id, 0, sizeof(resource_id));
                if (interpreter->doc != NULL && interpreter->scope_depth > 0u) {
                    (void)qw_pdf_view_image_resource_id_in_scope(
                        interpreter->doc, interpreter->scopes[0], name,
                        &resource_id);
                }
                qw_pdf_emit_image_entry(interpreter, source, &resource_id);
                return;
            }
        }
    }
    if (interpreter->doc != NULL && interpreter->scope_depth > 0u) {
        QwPdfViewImage image;
        QwStatus image_status;
        if (interpreter->legacy_purpose) {
            image_status = qw_pdf_view_image_in_scope(
                interpreter->doc,
                interpreter->scopes[interpreter->scope_depth - 1u], name,
                &image);
        } else {
            image_status = qw_pdf_view_image_in_scope_for_purpose(
                interpreter->doc,
                interpreter->scopes[interpreter->scope_depth - 1u], name,
                interpreter->purpose, &image);
        }
        if (image_status == QW_STATUS_OK) {
            QwPdfViewImageResourceId resource_id;
            memset(&resource_id, 0, sizeof(resource_id));
            (void)qw_pdf_view_image_resource_id_in_scope(
                interpreter->doc,
                interpreter->scopes[interpreter->scope_depth - 1u], name,
                &resource_id);
            qw_pdf_emit_image_entry(interpreter, &image, &resource_id);
            qw_pdf_view_image_free(&image);
        }
    }
}

void qw_pdf_interpret_stream(QwPdfInterpreter *interpreter,
                                    const uint8_t *data, size_t size);

void qw_pdf_emit_bbox_clip(QwPdfInterpreter *interpreter,
                                  const QwPdfViewBox *box) {
    QwPdfRenderOp *rect;
    if (box == NULL || box->x1 <= box->x0 || box->y1 <= box->y0) {
        return;
    }
    rect = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RECT);
    if (rect == NULL) {
        return;
    }
    rect->data.rect.x = box->x0;
    rect->data.rect.y = box->y0;
    rect->data.rect.width = box->x1 - box->x0;
    rect->data.rect.height = box->y1 - box->y0;
    interpreter->path_open = 1;
    interpreter->pending_clip = 1;
    interpreter->pending_clip_rule = QW_PDF_FILL_RULE_NONZERO;
    qw_pdf_paint_begin(interpreter);
    interpreter->path_open = 0;
    interpreter->pending_clip = 0;
}

void qw_pdf_layout_push_unknown(QwPdfInterpreter *interpreter) {
    if (interpreter->layout_scope_depth > 0u &&
        interpreter->layout_scope_depth < 16u) {
        interpreter->layout_scopes[interpreter->layout_scope_depth++] =
            QW_PDF_LAYOUT_NO_SCOPE;
    }
}

void qw_pdf_layout_pop_scope(QwPdfInterpreter *interpreter) {
    if (interpreter->layout_scope_depth > 0u)
        --interpreter->layout_scope_depth;
}

/* Matches the layout Form scope created for this execution of `form`: same
 * parent scope and resource name, not yet consumed by an earlier execution.
 * layout does not model annotation appearances, patterns or soft-mask streams,
 * so those scopes push QW_PDF_LAYOUT_NO_SCOPE and keep the legacy text path. */
static uint32_t qw_pdf_layout_form_scope(QwPdfInterpreter *interpreter,
                                         const QwPdfViewForm *form) {
    uint32_t parent;
    uint32_t count;
    uint32_t i;
    if (interpreter->layout_snapshot == NULL ||
        interpreter->layout_scope_depth == 0u || form == NULL)
        return QW_PDF_LAYOUT_NO_SCOPE;
    parent = interpreter->layout_scopes[interpreter->layout_scope_depth - 1u];
    if (parent == QW_PDF_LAYOUT_NO_SCOPE)
        return QW_PDF_LAYOUT_NO_SCOPE;
    count = interpreter->layout_info.scope_count;
    for (i = 0u; i < count; ++i) {
        const QwPdfLayoutScope *scope =
            qw_pdf_layout_scope(interpreter->layout_snapshot, i);
        const char *name;
        if (scope == NULL ||
            scope->kind != QW_PDF_LAYOUT_SCOPE_FORM_XOBJECT ||
            scope->parent != parent)
            continue;
        if (interpreter->layout_scope_used != NULL &&
            interpreter->layout_scope_used[i])
            continue;
        name = qw_pdf_layout_scope_name(interpreter->layout_snapshot, i, NULL);
        if (name == NULL || form->name == NULL ||
            strcmp(name, form->name) != 0)
            continue;
        if (interpreter->layout_scope_used != NULL)
            interpreter->layout_scope_used[i] = 1u;
        return i;
    }
    return QW_PDF_LAYOUT_NO_SCOPE;
}

static void qw_pdf_emit_form(QwPdfInterpreter *interpreter,
                             const char *name) {
    size_t i;

    if (interpreter->forms == NULL || name == NULL || name[0] == '\0' ||
        interpreter->form_depth >= 16u ||
        interpreter->depth >= QW_PDF_MAX_DEPTH) {
        return;
    }
    for (i = 0u; i < interpreter->forms->count; ++i) {
        const QwPdfViewForm *form = &interpreter->forms->items[i];
        QwPdfRenderMatrix matrix;

        if (!form->visible) {
            continue;
        }
        if (form->content == NULL || form->name == NULL ||
            strcmp(form->name, name) != 0) {
            continue;
        }
        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_SAVE);
        interpreter->stack[interpreter->depth++] = interpreter->state;
        if (form->has_matrix) {
            matrix.a = form->matrix.a;
            matrix.b = form->matrix.b;
            matrix.c = form->matrix.c;
            matrix.d = form->matrix.d;
            matrix.e = form->matrix.e;
            matrix.f = form->matrix.f;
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
            if (interpreter->scope_depth < 16u && interpreter->doc != NULL &&
                qw_pdf_view_scope_form(interpreter->doc,
                                       interpreter->page_index, parent,
                                       form->name, &child) == QW_STATUS_OK) {
                interpreter->scopes[interpreter->scope_depth++] = child;
                pushed = 1;
            }
            if (interpreter->layout_scope_depth < 16u) {
                /* Evaluate the match before advancing the depth: the helper
                 * reads the current scope stack, so the post-increment must
                 * not be sequenced ahead of the call. */
                uint32_t form_scope =
                    qw_pdf_layout_form_scope(interpreter, form);
                interpreter->layout_scopes[interpreter->layout_scope_depth++] =
                    form_scope;
            }
            qw_pdf_emit_bbox_clip(interpreter, &form->bbox);
            if (form->has_group) {
                QwPdfRenderOp *group = qw_pdf_emit(
                    interpreter, QW_PDF_RENDER_OP_GROUP_BEGIN);
                if (group != NULL) {
                    group->data.group.isolated = form->group_isolated;
                    group->data.group.knockout = form->group_knockout;
                }
            }
            qw_pdf_interpret_stream(interpreter, form->content,
                                    form->content_size);
            if (form->has_group) {
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_GROUP_END);
            }
            if (pushed) {
                --interpreter->scope_depth;
                qw_pdf_view_scope_free(child);
            }
            qw_pdf_layout_pop_scope(interpreter);
        }
        --interpreter->form_depth;
        interpreter->state = interpreter->stack[--interpreter->depth];
        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
        return;
    }
}

void qw_pdf_interpret_stream(QwPdfInterpreter *interpreter,
                             const uint8_t *data, size_t size) {
    QwPdfLexer lexer;
    QwPdfLexer array = {0};
    QwPdfToken pending = {0};
    QwPdfToken token;
    size_t entry_depth = interpreter->depth;

    lexer.data = data;
    lexer.size = size;
    lexer.pos = 0u;
    while (!interpreter->stop && qw_pdf_lexer_next(&lexer, &token)) {
        if (qw_pdf_poll_cancel(interpreter)) break;
        if (token.kind == QW_PDF_TOK_NUMBER) {
            if (interpreter->operand_count < QW_PDF_MAX_OPERANDS) {
                interpreter->operands[interpreter->operand_count++] =
                    token.number;
            }
            continue;
        }
        if (token.kind == QW_PDF_TOK_NAME) {
            size_t name_length = strlen(token.text);
            if (name_length > sizeof(interpreter->pending_name) - 1u) {
                name_length = sizeof(interpreter->pending_name) - 1u;
            }
            memcpy(interpreter->pending_name, token.text, name_length);
            interpreter->pending_name[name_length] = '\0';
            interpreter->has_pending_name = 1;
            continue;
        }
        if (token.kind == QW_PDF_TOK_STRING) {
            pending = token;
            continue;
        }
        if (token.kind == QW_PDF_TOK_OTHER) {
            if (token.text[0] == '[') {
                size_t depth = 1u;
                array = lexer;
                while (depth != 0u && !qw_pdf_poll_cancel(interpreter) &&
                       qw_pdf_lexer_next(&lexer, &token)) {
                    if (token.kind != QW_PDF_TOK_OTHER) continue;
                    if (token.text[0] == '[') ++depth;
                    if (token.text[0] == ']') --depth;
                }
                array.size = lexer.pos - 1u;
            }
            continue;
        }
        if (token.kind != QW_PDF_TOK_OP) {
            continue;
        }
        if (interpreter->oc_hidden > 0 &&
            (strcmp(token.text, "BDC") == 0 || strcmp(token.text, "BMC") == 0)) {
            /* Inner marked content must not close the hidden parent. */
            ++interpreter->oc_hidden;
        } else if (strcmp(token.text, "q") == 0) {
            if (interpreter->depth < QW_PDF_MAX_DEPTH) {
                interpreter->stack[interpreter->depth++] = interpreter->state;
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_SAVE);
            } else if (interpreter->pattern_depth) {
                interpreter->pattern_status = QW_STATUS_ERR_RESOURCE_LIMIT;
                interpreter->stop = 1;
            }
        } else if (strcmp(token.text, "Q") == 0) {
            if (interpreter->depth > entry_depth) {
                interpreter->state = interpreter->stack[--interpreter->depth];
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
            } else if (interpreter->pattern_depth) {
                interpreter->pattern_status = QW_STATUS_ERR_UNSUPPORTED;
                interpreter->stop = 1;
            }
        } else if (strcmp(token.text, "cm") == 0) {
            double a, b, c, d, e, f;
            if (qw_pdf_operand(interpreter, 0u, &f) &&
                qw_pdf_operand(interpreter, 1u, &e) &&
                qw_pdf_operand(interpreter, 2u, &d) &&
                qw_pdf_operand(interpreter, 3u, &c) &&
                qw_pdf_operand(interpreter, 4u, &b) &&
                qw_pdf_operand(interpreter, 5u, &a)) {
                QwPdfRenderMatrix matrix;
                QwPdfRenderOp *op = qw_pdf_emit(
                    interpreter, QW_PDF_RENDER_OP_SET_TRANSFORM);
                matrix.a = a;
                matrix.b = b;
                matrix.c = c;
                matrix.d = d;
                matrix.e = e;
                matrix.f = f;
                interpreter->state.ctm =
                    qw_pdf_multiply(matrix, interpreter->state.ctm);
                if (op != NULL) {
                    op->data.transform.matrix = interpreter->state.ctm;
                }
            }
        } else if (strcmp(token.text, "w") == 0) {
            double width;
            if (qw_pdf_operand(interpreter, 0u, &width)) {
                QwPdfRenderOp *op = qw_pdf_emit(
                    interpreter, QW_PDF_RENDER_OP_SET_LINE_WIDTH);
                if (width < 0.0) width = 0.0;
                interpreter->state.line_width = width;
                if (op != NULL) {
                    op->data.line.width = width;
                }
            }
        } else if (strcmp(token.text, "RG") == 0 || strcmp(token.text, "rg") == 0) {
            double r, g, b;
            if (qw_pdf_operand(interpreter, 0u, &b) &&
                qw_pdf_operand(interpreter, 1u, &g) &&
                qw_pdf_operand(interpreter, 2u, &r)) {
                qw_pdf_set_color(interpreter,
                                 token.text[0] >= 'a' && token.text[0] <= 'z',
                                 r, g, b);
            }
        } else if (strcmp(token.text, "G") == 0 || strcmp(token.text, "g") == 0) {
            double v;
            if (qw_pdf_operand(interpreter, 0u, &v)) {
                qw_pdf_set_color(interpreter,
                                 token.text[0] >= 'a' && token.text[0] <= 'z',
                                 v, v, v);
            }
        } else if (strcmp(token.text, "K") == 0 || strcmp(token.text, "k") == 0) {
            double c, m, y, k, r, g, b;
            if (qw_pdf_operand(interpreter, 0u, &k) &&
                qw_pdf_operand(interpreter, 1u, &y) &&
                qw_pdf_operand(interpreter, 2u, &m) &&
                qw_pdf_operand(interpreter, 3u, &c)) {
                qw_pdf_cmyk(c, m, y, k, &r, &g, &b);
                qw_pdf_set_color(interpreter,
                                 token.text[0] >= 'a' && token.text[0] <= 'z',
                                 r, g, b);
            }
        } else if (strcmp(token.text, "BDC") == 0) {
            int visible = 1;
            if (interpreter->has_pending_name &&
                interpreter->scope_depth > 0u) {
                QwStatus oc_status;
                if (interpreter->legacy_purpose) {
                    oc_status = qw_pdf_view_oc_visible_in_scope(
                        interpreter->doc,
                        interpreter->scopes[interpreter->scope_depth - 1u],
                        interpreter->pending_name, &visible);
                } else {
                    oc_status = qw_pdf_view_oc_visible_in_scope_for_purpose(
                        interpreter->doc,
                        interpreter->scopes[interpreter->scope_depth - 1u],
                        interpreter->pending_name, interpreter->purpose,
                        &visible);
                }
                if (oc_status == QW_STATUS_OK && !visible) {
                    ++interpreter->oc_hidden;
                }
            }
        } else if (strcmp(token.text, "EMC") == 0) {
            if (interpreter->oc_hidden > 0) {
                --interpreter->oc_hidden;
            }
        } else if (strcmp(token.text, "BT") == 0) {
            interpreter->last_clip_op = 0u;
            interpreter->text_active = 1;
            interpreter->tm = qw_pdf_identity();
            interpreter->tlm = interpreter->tm;
        } else if (strcmp(token.text, "ET") == 0) {
            interpreter->text_active = 0;
        } else if (strcmp(token.text, "Tf") == 0) {
            double font_size = 0.0;
            if (interpreter->has_pending_name &&
                qw_pdf_operand(interpreter, 0u, &font_size)) {
                size_t name_length = strlen(interpreter->pending_name);
                if (name_length >= sizeof(interpreter->state.font_name)) {
                    name_length = sizeof(interpreter->state.font_name) - 1u;
                }
                memcpy(interpreter->state.font_name, interpreter->pending_name,
                       name_length);
                interpreter->state.font_name[name_length] = '\0';
                interpreter->state.font_size = font_size;
            }
        } else if (strcmp(token.text, "Td") == 0 ||
                   strcmp(token.text, "TD") == 0) {
            double tx, ty;
            if (qw_pdf_operand(interpreter, 0u, &ty) &&
                qw_pdf_operand(interpreter, 1u, &tx)) {
                interpreter->tlm =
                    qw_pdf_multiply(qw_pdf_translate(tx, ty),
                                    interpreter->tlm);
                interpreter->tm = interpreter->tlm;
                if (strcmp(token.text, "TD") == 0) {
                    interpreter->state.leading = -ty;
                }
            }
        } else if (strcmp(token.text, "Tm") == 0) {
            double a, b, c, d, e, f;
            if (qw_pdf_operand(interpreter, 0u, &f) &&
                qw_pdf_operand(interpreter, 1u, &e) &&
                qw_pdf_operand(interpreter, 2u, &d) &&
                qw_pdf_operand(interpreter, 3u, &c) &&
                qw_pdf_operand(interpreter, 4u, &b) &&
                qw_pdf_operand(interpreter, 5u, &a)) {
                interpreter->tm.a = a;
                interpreter->tm.b = b;
                interpreter->tm.c = c;
                interpreter->tm.d = d;
                interpreter->tm.e = e;
                interpreter->tm.f = f;
                interpreter->tlm = interpreter->tm;
            }
        } else if (strcmp(token.text, "T*") == 0) {
            interpreter->tlm =
                qw_pdf_multiply(qw_pdf_translate(0.0, -interpreter->state.leading),
                                interpreter->tlm);
            interpreter->tm = interpreter->tlm;
        } else if (strcmp(token.text, "TL") == 0) {
            double leading = 0.0;
            if (qw_pdf_operand(interpreter, 0u, &leading)) {
                interpreter->state.leading = leading;
            }
        } else if (strcmp(token.text, "Tz") == 0) {
            double percent;
            if (qw_pdf_operand(interpreter, 0u, &percent)) {
                interpreter->state.horizontal_scale = percent / 100.0;
            }
        } else if (strcmp(token.text, "Ts") == 0) {
            qw_pdf_operand(interpreter, 0u, &interpreter->state.rise);
        } else if (strcmp(token.text, "Tc") == 0) {
            qw_pdf_operand(interpreter, 0u, &interpreter->state.char_spacing);
        } else if (strcmp(token.text, "Tw") == 0) {
            qw_pdf_operand(interpreter, 0u, &interpreter->state.word_spacing);
        } else if (strcmp(token.text, "Tj") == 0) {
            qw_pdf_show_token(interpreter, &pending);
        } else if (strcmp(token.text, "TJ") == 0) {
            qw_pdf_show_array(interpreter, array);
        } else if (strcmp(token.text, "'") == 0) {
            interpreter->tlm =
                qw_pdf_multiply(qw_pdf_translate(0.0, -interpreter->state.leading),
                                interpreter->tlm);
            interpreter->tm = interpreter->tlm;
            qw_pdf_show_token(interpreter, &pending);
        } else if (strcmp(token.text, "\"") == 0) {
            qw_pdf_operand(interpreter, 1u, &interpreter->state.word_spacing);
            qw_pdf_operand(interpreter, 0u, &interpreter->state.char_spacing);
            interpreter->tlm =
                qw_pdf_multiply(qw_pdf_translate(0.0, -interpreter->state.leading),
                                interpreter->tlm);
            interpreter->tm = interpreter->tlm;
            qw_pdf_show_token(interpreter, &pending);
        } else if (strcmp(token.text, "cs") == 0 ||
                   strcmp(token.text, "CS") == 0) {
            if (!interpreter->oc_hidden) {
                if (token.text[0] == 'c') interpreter->state.fill_pattern = -1;
                else interpreter->state.stroke_pattern = -1;
            }
        } else if (strcmp(token.text, "scn") == 0 ||
                   strcmp(token.text, "SCN") == 0 ||
                   strcmp(token.text, "sc") == 0 ||
                   strcmp(token.text, "SC") == 0) {
            size_t count = interpreter->operand_count;
            if (token.text[2] != '\0' && interpreter->has_pending_name) {
                if (!interpreter->oc_hidden) {
                    int index = (int)interpreter->pattern_count;
                    QwStatus status = qw_pdf_emit_pattern(
                        interpreter, interpreter->pending_name,
                        interpreter->operands, count);
                    if (status != QW_STATUS_OK) {
                        interpreter->pattern_status = status;
                        interpreter->stop = 1;
                    } else {
                        if (token.text[0] == 's') interpreter->state.fill_pattern = index;
                        else interpreter->state.stroke_pattern = index;
                    }
                }
            } else if (count == 1u || count == 3u || count == 4u) {
                /* Numeric device components, including ICC alternate values. */
                double rgb[3];
                qw_pdf_paint_color_to_rgb(interpreter->operands, count, rgb);
                qw_pdf_set_color(interpreter, token.text[0] == 's',
                                 rgb[0], rgb[1], rgb[2]);
            }
        } else if (strcmp(token.text, "gs") == 0) {
            if (interpreter->has_pending_name && interpreter->doc != NULL &&
                interpreter->scope_depth > 0u) {
                QwPdfViewExtGState state;
                if (qw_pdf_view_extgstate_in_scope(
                        interpreter->doc,
                        interpreter->scopes[interpreter->scope_depth - 1u],
                        interpreter->pending_name, &state) == QW_STATUS_OK) {
                    QwPdfRenderOp *op = qw_pdf_emit(
                        interpreter, QW_PDF_RENDER_OP_SET_FILL_ALPHA);
                    if (op != NULL) {
                        op->data.alpha.alpha = state.fill_alpha;
                    }
                    op = qw_pdf_emit(interpreter,
                                     QW_PDF_RENDER_OP_SET_STROKE_ALPHA);
                    if (op != NULL) {
                        op->data.alpha.alpha = state.stroke_alpha;
                    }
                    op = qw_pdf_emit(interpreter,
                                     QW_PDF_RENDER_OP_SET_BLEND_MODE);
                    if (op != NULL) {
                        op->data.blend.mode =
                            qw_pdf_blend_mode_from_name(state.blend_mode);
                    }
                    if (state.has_soft_mask) {
                        QwPdfViewSoftMask soft_mask;
                        memset(&soft_mask, 0, sizeof(soft_mask));
                        if (interpreter->scope_depth > 0u &&
                            qw_pdf_view_soft_mask_in_scope(
                                interpreter->doc,
                                interpreter->scopes[interpreter->scope_depth -
                                                    1u],
                                interpreter->pending_name, &soft_mask) ==
                                QW_STATUS_OK) {
                            if (interpreter->depth + 2u < QW_PDF_MAX_DEPTH) {
                            op = qw_pdf_emit(
                                interpreter, QW_PDF_RENDER_OP_SOFT_MASK_BEGIN);
                            if (op != NULL) {
                                op->data.soft_mask.luminosity =
                                    soft_mask.luminosity;
                            }
                            interpreter->stack[interpreter->depth++] =
                                interpreter->state;
                            if (soft_mask.has_matrix) {
                                QwPdfRenderMatrix matrix;
                                matrix.a = soft_mask.matrix[0];
                                matrix.b = soft_mask.matrix[1];
                                matrix.c = soft_mask.matrix[2];
                                matrix.d = soft_mask.matrix[3];
                                matrix.e = soft_mask.matrix[4];
                                matrix.f = soft_mask.matrix[5];
                                interpreter->state.ctm = qw_pdf_multiply(
                                    matrix, interpreter->state.ctm);
                            }
                            {
                                int pushed = 0;
                                if (soft_mask.scope != NULL &&
                                    interpreter->scope_depth < 16u) {
                                    interpreter->scopes
                                        [interpreter->scope_depth++] =
                                        soft_mask.scope;
                                    pushed = 1;
                                }
                                qw_pdf_layout_push_unknown(interpreter);
                                qw_pdf_interpret_stream(
                                    interpreter, soft_mask.content,
                                    soft_mask.size);
                                qw_pdf_layout_pop_scope(interpreter);
                                if (soft_mask.scope != NULL) {
                                    if (pushed) {
                                        --interpreter->scope_depth;
                                    }
                                    qw_pdf_view_scope_free(soft_mask.scope);
                                }
                            }
                            if (interpreter->depth > 0) {
                                interpreter->state =
                                    interpreter->stack[--interpreter->depth];
                            }
                            qw_pdf_emit(interpreter,
                                        QW_PDF_RENDER_OP_SOFT_MASK_END);
                            } else if (soft_mask.scope != NULL) {
                                qw_pdf_view_scope_free(soft_mask.scope);
                            }
                        }
                    }
                }
            }
        } else if (strcmp(token.text, "sh") == 0) {
            if (interpreter->has_pending_name && interpreter->doc != NULL &&
                interpreter->scope_depth > 0u) {
                QwPdfViewShading shading;
                QwStatus shading_status = qw_pdf_view_shading_in_scope(
                    interpreter->doc,
                    interpreter->scopes[interpreter->scope_depth - 1u],
                    interpreter->pending_name, &shading);
                if (shading_status == QW_STATUS_OK &&
                    (shading.type == 4 || shading.type == 5 ||
                     shading.type == 6 || shading.type == 7)) {
                    qw_pdf_emit_mesh(interpreter, interpreter->pending_name);
                } else if (shading_status == QW_STATUS_OK && shading.has_ramp) {
                    if (shading.type == 2) {
                        QwPdfRenderOp *op = qw_pdf_emit(
                            interpreter, QW_PDF_RENDER_OP_SHADING_AXIAL);
                        if (op != NULL) {
                            op->data.shading.x0 = shading.coords[0];
                            op->data.shading.y0 = shading.coords[1];
                            op->data.shading.x1 = shading.coords[2];
                            op->data.shading.y1 = shading.coords[3];
                            op->data.shading.r0 = shading.c0[0];
                            op->data.shading.g0 = shading.c0[1];
                            op->data.shading.b0 = shading.c0[2];
                            op->data.shading.r1 = shading.c1[0];
                            op->data.shading.g1 = shading.c1[1];
                            op->data.shading.b1 = shading.c1[2];
                            op->data.shading.exponent = shading.exponent;
                            op->data.shading.extend0 = shading.extend[0];
                            op->data.shading.extend1 = shading.extend[1];
                            op->data.shading.ramp_index = 0u;
                            (void)qw_pdf_emit_ramp(
                                interpreter, &shading,
                                &op->data.shading.ramp_index);
                        }
                    } else if (shading.type == 3) {
                        QwPdfRenderOp *op = qw_pdf_emit(
                            interpreter, QW_PDF_RENDER_OP_SHADING_RADIAL);
                        if (op != NULL) {
                            op->data.shading_radial.x0 = shading.coords[0];
                            op->data.shading_radial.y0 = shading.coords[1];
                            op->data.shading_radial.radius0 = shading.coords[2];
                            op->data.shading_radial.x1 = shading.coords[3];
                            op->data.shading_radial.y1 = shading.coords[4];
                            op->data.shading_radial.radius1 = shading.coords[5];
                            op->data.shading_radial.r0 = shading.c0[0];
                            op->data.shading_radial.g0 = shading.c0[1];
                            op->data.shading_radial.b0 = shading.c0[2];
                            op->data.shading_radial.r1 = shading.c1[0];
                            op->data.shading_radial.g1 = shading.c1[1];
                            op->data.shading_radial.b1 = shading.c1[2];
                            op->data.shading_radial.exponent = shading.exponent;
                            op->data.shading_radial.extend0 = shading.extend[0];
                            op->data.shading_radial.extend1 = shading.extend[1];
                            op->data.shading_radial.ramp_index = 0u;
                            (void)qw_pdf_emit_ramp(
                                interpreter, &shading,
                                &op->data.shading_radial.ramp_index);
                        }
                    }
                }
            }
        } else if (strcmp(token.text, "BI") == 0) {
            if (interpreter->inlines != NULL &&
                interpreter->inline_cursor < interpreter->inlines->count) {
                const QwPdfViewInlineImage *inline_image =
                    &interpreter->inlines->items[interpreter->inline_cursor];
                if (inline_image->image.data != NULL &&
                    inline_image->image.size > 0u &&
                    qw_pdf_ensure_image_capacity(interpreter)) {
                    QwPdfRenderImageEntry *entry =
                        &interpreter->images[interpreter->image_count];
                    QwPdfRenderOp *op;
                    memset(entry, 0, sizeof(*entry));
                    entry->data = (const uint8_t *)malloc(
                        inline_image->image.size);
                    if (entry->data != NULL) {
                        memcpy((void *)entry->data, inline_image->image.data,
                               inline_image->image.size);
                        entry->size = inline_image->image.size;
                        entry->media_type = qw_pdf_render_strdup(
                            inline_image->image.media_type);
                        entry->width = inline_image->image.width;
                        entry->height = inline_image->image.height;
                        entry->bits_per_component =
                            inline_image->image.bits_per_component;
                        entry->color_components =
                            inline_image->image.color_components;
                        op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_IMAGE);
                        if (op != NULL && entry->media_type != NULL) {
                            op->data.image.x = 0.0;
                            op->data.image.y = 0.0;
                            op->data.image.width = 1.0;
                            op->data.image.height = 1.0;
                            op->data.image.image_index =
                                (uint32_t)interpreter->image_count;
                            ++interpreter->image_count;
                        } else {
                            free((void *)entry->data);
                            free((void *)entry->media_type);
                        }
                    }
                }
                if (inline_image->end_offset <= lexer.size &&
                    inline_image->end_offset > lexer.pos) {
                    lexer.pos = inline_image->end_offset;
                } else {
                    interpreter->stop = 1;
                }
                ++interpreter->inline_cursor;
            } else {
                interpreter->stop = 1;
            }
        } else if (strcmp(token.text, "Do") == 0) {
            if (interpreter->has_pending_name) {
                qw_pdf_emit_image(interpreter, interpreter->pending_name);
                qw_pdf_emit_form(interpreter, interpreter->pending_name);
            }
        } else if (strcmp(token.text, "m") == 0) {
            double x, y;
            if (qw_pdf_operand(interpreter, 0u, &y) &&
                qw_pdf_operand(interpreter, 1u, &x)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_MOVE_TO);
                if (op != NULL) {
                    op->data.point.x = x;
                    op->data.point.y = y;
                }
                interpreter->current_x = x;
                interpreter->current_y = y;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "l") == 0) {
            double x, y;
            if (qw_pdf_operand(interpreter, 0u, &y) &&
                qw_pdf_operand(interpreter, 1u, &x)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_LINE_TO);
                if (op != NULL) {
                    op->data.point.x = x;
                    op->data.point.y = y;
                }
                interpreter->current_x = x;
                interpreter->current_y = y;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "c") == 0) {
            double x1, y1, x2, y2, x3, y3;
            if (qw_pdf_operand(interpreter, 0u, &y3) &&
                qw_pdf_operand(interpreter, 1u, &x3) &&
                qw_pdf_operand(interpreter, 2u, &y2) &&
                qw_pdf_operand(interpreter, 3u, &x2) &&
                qw_pdf_operand(interpreter, 4u, &y1) &&
                qw_pdf_operand(interpreter, 5u, &x1)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CURVE_TO);
                if (op != NULL) {
                    op->data.curve.x1 = x1;
                    op->data.curve.y1 = y1;
                    op->data.curve.x2 = x2;
                    op->data.curve.y2 = y2;
                    op->data.curve.x3 = x3;
                    op->data.curve.y3 = y3;
                }
                interpreter->current_x = x3;
                interpreter->current_y = y3;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "v") == 0) {
            double x2, y2, x3, y3;
            if (qw_pdf_operand(interpreter, 0u, &y3) &&
                qw_pdf_operand(interpreter, 1u, &x3) &&
                qw_pdf_operand(interpreter, 2u, &y2) &&
                qw_pdf_operand(interpreter, 3u, &x2)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CURVE_TO);
                if (op != NULL) {
                    op->data.curve.x1 = interpreter->current_x;
                    op->data.curve.y1 = interpreter->current_y;
                    op->data.curve.x2 = x2;
                    op->data.curve.y2 = y2;
                    op->data.curve.x3 = x3;
                    op->data.curve.y3 = y3;
                }
                interpreter->current_x = x3;
                interpreter->current_y = y3;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "y") == 0) {
            double x1, y1, x3, y3;
            if (qw_pdf_operand(interpreter, 0u, &y3) &&
                qw_pdf_operand(interpreter, 1u, &x3) &&
                qw_pdf_operand(interpreter, 2u, &y1) &&
                qw_pdf_operand(interpreter, 3u, &x1)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CURVE_TO);
                if (op != NULL) {
                    op->data.curve.x1 = x1;
                    op->data.curve.y1 = y1;
                    op->data.curve.x2 = x3;
                    op->data.curve.y2 = y3;
                    op->data.curve.x3 = x3;
                    op->data.curve.y3 = y3;
                }
                interpreter->current_x = x3;
                interpreter->current_y = y3;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "re") == 0) {
            double x, y, width, height;
            if (qw_pdf_operand(interpreter, 0u, &height) &&
                qw_pdf_operand(interpreter, 1u, &width) &&
                qw_pdf_operand(interpreter, 2u, &y) &&
                qw_pdf_operand(interpreter, 3u, &x)) {
                QwPdfRenderOp *op =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RECT);
                if (op != NULL) {
                    op->data.rect.x = x;
                    op->data.rect.y = y;
                    op->data.rect.width = width;
                    op->data.rect.height = height;
                }
                interpreter->current_x = x;
                interpreter->current_y = y;
                interpreter->path_open = 1;
            }
        } else if (strcmp(token.text, "h") == 0) {
            (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLOSE_PATH);
            interpreter->path_open = 1;
        } else if (strcmp(token.text, "f") == 0 ||
                   strcmp(token.text, "F") == 0) {
            qw_pdf_emit_fill(interpreter, QW_PDF_FILL_RULE_NONZERO);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "f*") == 0) {
            qw_pdf_emit_fill(interpreter, QW_PDF_FILL_RULE_EVEN_ODD);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "S") == 0) {
            qw_pdf_emit_stroke(interpreter);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "s") == 0) {
            (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLOSE_PATH);
            qw_pdf_emit_stroke(interpreter);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "B") == 0 ||
                   strcmp(token.text, "b") == 0) {
            if (token.text[0] == 'b') {
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLOSE_PATH);
            }
            qw_pdf_emit_fill(interpreter, QW_PDF_FILL_RULE_NONZERO);
            qw_pdf_emit_stroke(interpreter);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "B*") == 0 ||
                   strcmp(token.text, "b*") == 0) {
            if (token.text[0] == 'b') {
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLOSE_PATH);
            }
            qw_pdf_emit_fill(interpreter, QW_PDF_FILL_RULE_EVEN_ODD);
            qw_pdf_emit_stroke(interpreter);
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "Tr") == 0) {
            double mode;
            if (qw_pdf_operand(interpreter, 0u, &mode)) {
                interpreter->state.text_render_mode = (int)mode;
            }
        } else if (strcmp(token.text, "W") == 0 ||
                   strcmp(token.text, "W*") == 0) {
            interpreter->pending_clip = 1;
            interpreter->pending_clip_rule =
                token.text[1] == '*' ? QW_PDF_FILL_RULE_EVEN_ODD
                                     : QW_PDF_FILL_RULE_NONZERO;
        } else if (strcmp(token.text, "n") == 0) {
            if (interpreter->pending_clip) {
                QwPdfRenderOp *clip =
                    qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_CLIP);
                if (clip != NULL) {
                    clip->data.paint.rule = interpreter->pending_clip_rule;
                }
            } else if (interpreter->path_open) {
                (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_END_PATH);
            }
            qw_pdf_reset_path(interpreter);
        } else if (strcmp(token.text, "BI") == 0) {
            /* Inline images start binary data; v1 stops here. */
            interpreter->stop = 1;
        }
        interpreter->operand_count = 0u;
        interpreter->has_pending_name = 0;
        pending.length = 0u;
        interpreter->pending_name[0] = '\0';
        array.size = 0u;
    }
    /* A nested stream must leave its caller's save frame on top. */
    if (interpreter->pattern_depth && !interpreter->stop &&
        interpreter->depth > entry_depth) {
        interpreter->pattern_status = QW_STATUS_ERR_UNSUPPORTED;
        interpreter->stop = 1;
    }
    while (interpreter->depth > entry_depth) {
        interpreter->state = interpreter->stack[--interpreter->depth];
        (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
    }
}

static int qw_pdf_interpret(QwPdfInterpreter *interpreter,
                            const uint8_t *data, size_t size) {
    interpreter->state.fill_pattern = -1;
    interpreter->state.stroke_pattern = -1;
    interpreter->state.fill[0] = 0.0;
    interpreter->state.fill[1] = 0.0;
    interpreter->state.fill[2] = 0.0;
    memcpy(interpreter->state.stroke, interpreter->state.fill,
           sizeof(interpreter->state.stroke));
    interpreter->state.line_width = 1.0;
    interpreter->state.font_size = 10.0;
    interpreter->state.horizontal_scale = 1.0;
    qw_pdf_interpret_stream(interpreter, data, size);
    return interpreter->stop ? 0 : 1;
}

static QwStatus qw_pdf_render_page_impl(QwPdfViewDoc *doc, size_t index,
                                        int legacy_purpose,
                                        QwPdfPurpose purpose,
                                        QwPdfDisplayList *out_list,
                                        QwPdfRenderDiagnostics *out_diag) {
    const uint8_t *content = NULL;
    size_t content_size = 0u;
    QwPdfInterpreter interpreter;
    QwPdfViewPageImages page_images;
    QwPdfViewPageForms forms;
    QwPdfViewPageInlineImages inlines;
    QwPdfViewScope *page_scope = NULL;
    QwPdfViewLayout *layout = NULL;
    QwError layout_error;
    QwStatus status;

    if (doc == NULL || out_list == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(*out_diag));
        out_diag->struct_size = sizeof(*out_diag);
        out_diag->purpose = purpose;
    }
    memset(out_list, 0, sizeof(*out_list));
    if (qw_pdf_view_cancel_poll()) {
        return QW_STATUS_ERR_CANCELLED;
    }
    status = qw_pdf_view_page_content(doc, index, &content, &content_size);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_pdf_view_cancel_poll()) {
        return QW_STATUS_ERR_CANCELLED;
    }
    out_list->struct_size = sizeof(*out_list);
    out_list->version = QW_PDF_DISPLAY_LIST_VERSION;
    out_list->page_index = index;
    if (legacy_purpose && (content == NULL || content_size == 0u)) {
        return QW_STATUS_OK;
    }
    if (content == NULL) {
        content = (const uint8_t *)"";
    }
    memset(&interpreter, 0, sizeof(interpreter));
    memset(&page_images, 0, sizeof(page_images));
    memset(&forms, 0, sizeof(forms));
    memset(&inlines, 0, sizeof(inlines));
    if (legacy_purpose) {
        status = qw_pdf_view_page_images(doc, index, &page_images);
    } else {
        status = qw_pdf_view_page_images_for_purpose(doc, index, purpose,
                                                     &page_images);
    }
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_pdf_view_cancel_poll()) {
        qw_pdf_view_page_images_free(&page_images);
        return QW_STATUS_ERR_CANCELLED;
    }
    if (legacy_purpose) {
        status = qw_pdf_view_page_forms(doc, index, &forms);
    } else {
        status = qw_pdf_view_page_forms_for_purpose(doc, index, purpose,
                                                    &forms);
    }
    if (status != QW_STATUS_OK) {
        qw_pdf_view_page_images_free(&page_images);
        return status;
    }
    if (qw_pdf_view_cancel_poll()) {
        qw_pdf_view_page_images_free(&page_images);
        qw_pdf_view_page_forms_free(&forms);
        return QW_STATUS_ERR_CANCELLED;
    }
    status = qw_pdf_view_scope_page(doc, index, &page_scope);
    if (status != QW_STATUS_OK) {
        qw_pdf_view_page_images_free(&page_images);
        qw_pdf_view_page_forms_free(&forms);
        return status;
    }
    if (qw_pdf_view_cancel_poll()) {
        qw_pdf_view_page_images_free(&page_images);
        qw_pdf_view_page_forms_free(&forms);
        qw_pdf_view_scope_free(page_scope);
        return QW_STATUS_ERR_CANCELLED;
    }
    status = qw_pdf_view_page_inline_images(doc, index, &inlines);
    if (status != QW_STATUS_OK) {
        qw_pdf_view_page_images_free(&page_images);
        qw_pdf_view_page_forms_free(&forms);
        return status;
    }
    if (qw_pdf_view_cancel_poll()) {
        qw_pdf_view_page_images_free(&page_images);
        qw_pdf_view_page_forms_free(&forms);
        qw_pdf_view_scope_free(page_scope);
        return QW_STATUS_ERR_CANCELLED;
    }
    interpreter.page_images = &page_images;
    interpreter.forms = &forms;
    interpreter.inlines = &inlines;
    interpreter.scopes[0] = page_scope;
    interpreter.scope_depth = 1u;
    memset(&layout_error, 0, sizeof(layout_error));
    if (qw_pdf_view_page_layout(doc, index, &layout, &layout_error) ==
        QW_STATUS_OK) {
        interpreter.layout = layout;
        interpreter.layout_snapshot = qw_pdf_view_layout_snapshot(layout);
        if (interpreter.layout_snapshot != NULL) {
            memset(&interpreter.layout_info, 0, sizeof(interpreter.layout_info));
            interpreter.layout_info.struct_size =
                sizeof(interpreter.layout_info);
            if (qw_pdf_layout_snapshot_info(interpreter.layout_snapshot,
                                            &interpreter.layout_info) !=
                    QW_STATUS_OK ||
                interpreter.layout_info.scope_count == 0u) {
                interpreter.layout_snapshot = NULL;
            } else {
                interpreter.layout_scopes[0] = 0u;
                interpreter.layout_scope_depth = 1u;
                if (interpreter.layout_info.scope_count > 0u) {
                    interpreter.layout_scope_used = (uint8_t *)calloc(
                        (size_t)interpreter.layout_info.scope_count, 1u);
                    if (interpreter.layout_scope_used != NULL)
                        interpreter.layout_scope_used[0] = 1u;
                }
            }
        }
    } else {
        layout = NULL;
    }
    interpreter.doc = doc;
    interpreter.page_index = index;
    interpreter.purpose = purpose;
    interpreter.legacy_purpose = legacy_purpose;
    interpreter.diagnostics = out_diag;
    {
        QwPdfViewPageInfo info;
        memset(&info, 0, sizeof(info));
        interpreter.state.ctm = qw_pdf_identity();
        if (qw_pdf_view_page_info(doc, index, &info) == QW_STATUS_OK) {
            if (info.rotation == 90) {
                interpreter.state.ctm.a = 0.0;
                interpreter.state.ctm.b = -1.0;
                interpreter.state.ctm.c = 1.0;
                interpreter.state.ctm.d = 0.0;
                interpreter.state.ctm.e = -info.crop_box.y0;
                interpreter.state.ctm.f = info.crop_box.x1;
            } else if (info.rotation == 180) {
                interpreter.state.ctm.a = -1.0;
                interpreter.state.ctm.b = 0.0;
                interpreter.state.ctm.c = 0.0;
                interpreter.state.ctm.d = -1.0;
                interpreter.state.ctm.e = info.crop_box.x1;
                interpreter.state.ctm.f = info.crop_box.y1;
            } else if (info.rotation == 270) {
                interpreter.state.ctm.a = 0.0;
                interpreter.state.ctm.b = 1.0;
                interpreter.state.ctm.c = -1.0;
                interpreter.state.ctm.d = 0.0;
                interpreter.state.ctm.e = info.crop_box.y1;
                interpreter.state.ctm.f = -info.crop_box.x0;
            }
        }
        interpreter.page_ctm = interpreter.state.ctm;
    }
    qw_pdf_interpret(&interpreter, content, content_size);
    if (legacy_purpose) {
        qw_pdf_emit_annotations(&interpreter, doc, index);
    } else {
        qw_pdf_emit_annotations_for_purpose(&interpreter, doc, index);
    }
    if (!legacy_purpose) {
        out_list->flags = purpose == QW_PDF_PURPOSE_PRINT
                              ? QW_PDF_DISPLAY_LIST_FLAG_PRINT_PURPOSE
                              : QW_PDF_DISPLAY_LIST_FLAG_VIEW_PURPOSE;
    }
    out_list->ops = interpreter.ops;
    out_list->op_count = interpreter.op_count;
    out_list->strings = interpreter.strings;
    out_list->strings_size = interpreter.strings_size;
    out_list->texts = interpreter.texts;
    out_list->text_count = interpreter.text_count;
    out_list->fonts = interpreter.fonts;
    out_list->font_count = interpreter.font_count;
    out_list->glyphs = interpreter.glyphs;
    out_list->glyph_count = interpreter.glyph_count;
    out_list->images = interpreter.images;
    out_list->image_count = interpreter.image_count;
    out_list->patterns = interpreter.patterns;
    out_list->pattern_count = interpreter.pattern_count;
    out_list->stops = interpreter.stops;
    out_list->stop_count = interpreter.stop_count;
    out_list->ramps = interpreter.ramps;
    out_list->ramp_count = interpreter.ramp_count;
    out_list->mesh_vertices = interpreter.mesh_vertices;
    out_list->mesh_vertex_count = interpreter.mesh_vertex_count;
    out_list->mesh_triangles = interpreter.mesh_triangles;
    out_list->mesh_triangle_count = interpreter.mesh_triangle_count;
    out_list->layout_glyphs = interpreter.layout_glyphs;
    out_list->layout_glyph_count = interpreter.layout_glyph_count;
    out_list->layout = interpreter.layout;
    free(interpreter.image_uses);
    free(interpreter.layout_scope_used);
    qw_pdf_view_page_images_free(&page_images);
    qw_pdf_view_page_forms_free(&forms);
    qw_pdf_view_page_inline_images_free(&inlines);
    qw_pdf_view_scope_free(page_scope);
    if (interpreter.cancelled) {
        qw_pdf_display_list_free(out_list);
        return QW_STATUS_ERR_CANCELLED;
    }
    if (interpreter.pattern_status != QW_STATUS_OK) {
        qw_pdf_display_list_free(out_list);
        return interpreter.pattern_status;
    }
    if (interpreter.op_count >= QW_PDF_MAX_OPS) {
        qw_pdf_display_list_free(out_list);
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_render_page(QwPdfViewDoc *doc, size_t index,
                            QwPdfDisplayList *out_list) {
    return qw_pdf_render_page_impl(doc, index, 1, QW_PDF_PURPOSE_VIEW,
                                   out_list, NULL);
}

QwStatus qw_pdf_render_page_for_purpose(
    QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QwPdfDisplayList *out_list, QwPdfRenderDiagnostics *out_diagnostics) {
    if (doc == NULL || out_list == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
        if (out_diagnostics != NULL) {
            memset(out_diagnostics, 0, sizeof(*out_diagnostics));
            out_diagnostics->struct_size = sizeof(*out_diagnostics);
        }
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_render_page_impl(doc, index, 0, purpose, out_list,
                                   out_diagnostics);
}

void qw_pdf_display_list_free(QwPdfDisplayList *list) {
    size_t i;

    if (list == NULL) {
        return;
    }
    for (i = 0u; i < list->font_count; ++i) {
        free(list->fonts[i].data);
    }
    free(list->fonts);
    free(list->glyphs);
    for (i = 0u; i < list->image_count; ++i) {
        free((void *)list->images[i].data);
        free((void *)list->images[i].media_type);
        free((void *)list->images[i].mask);
    }
    free(list->images);
    free(list->patterns);
    free(list->stops);
    free(list->ramps);
    free(list->mesh_vertices);
    free(list->mesh_triangles);
    free(list->layout_glyphs);
    qw_pdf_view_layout_free(list->layout);
    free(list->texts);
    free(list->strings);
    free(list->ops);
    memset(list, 0, sizeof(*list));
}

uint32_t qw_pdf_render_abi_version(void) {
    return QUIREWISE_PDF_RENDER_ABI_VERSION;
}
