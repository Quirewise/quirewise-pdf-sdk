/*
 * Text operator emission: text state, font/glyph tables and displayed-string
 * collection into the display list.
 */

#include "pdf_render_internal.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static void qw_pdf_advance_text(QwPdfInterpreter *interpreter, double tx) {
    /* Displacements follow the text baseline, including its scale/rotation. */
    tx *= interpreter->state.horizontal_scale;
    interpreter->tm.e += tx * interpreter->tm.a;
    interpreter->tm.f += tx * interpreter->tm.b;
}

/* Apply Tz and Ts in text space. Tm and the line matrix stay unmodified. */
static QwPdfRenderMatrix qw_pdf_text_placement(const QwPdfInterpreter *interpreter) {
    QwPdfRenderMatrix adjust = qw_pdf_translate(0.0, interpreter->state.rise);
    adjust.a = interpreter->state.horizontal_scale;
    return qw_pdf_multiply(adjust, interpreter->tm);
}

static int qw_pdf_ensure_text_capacity(QwPdfInterpreter *interpreter) {
    if (interpreter->text_count < interpreter->text_capacity) {
        return 1;
    }
    {
        size_t next = interpreter->text_capacity == 0u
                          ? 8u
                          : interpreter->text_capacity * 2u;
        QwPdfRenderTextEntry *grown = (QwPdfRenderTextEntry *)realloc(
            interpreter->texts, next * sizeof(QwPdfRenderTextEntry));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->texts = grown;
        interpreter->text_capacity = next;
    }
    return 1;
}

static int qw_pdf_append_string(QwPdfInterpreter *interpreter,
                                const char *text, size_t length,
                                uint32_t *out_offset, uint32_t *out_length) {
    size_t needed;
    if (length > UINT32_MAX - interpreter->strings_size) {
        interpreter->stop = 1;
        return 0;
    }
    needed = interpreter->strings_size + length;
    if (needed > interpreter->strings_capacity) {
        size_t next = interpreter->strings_capacity == 0u
                          ? 256u
                          : interpreter->strings_capacity;
        while (next < needed) {
            if (next > SIZE_MAX / 2u) {
                next = needed;
                break;
            }
            next *= 2u;
        }
        {
            char *grown = (char *)realloc(interpreter->strings, next);
            if (grown == NULL) {
                interpreter->stop = 1;
                return 0;
            }
            interpreter->strings = grown;
            interpreter->strings_capacity = next;
        }
    }
    if (length > 0u) {
        memcpy(interpreter->strings + interpreter->strings_size, text, length);
    }
    *out_offset = (uint32_t)interpreter->strings_size;
    *out_length = (uint32_t)length;
    interpreter->strings_size += length;
    return 1;
}



static uint32_t qw_pdf_render_font_index(QwPdfInterpreter *interpreter,
                                         const char *font_name,
                                         const QwPdfViewFontProgram *program) {
    size_t i;
    QwPdfRenderFontEntry *grown;
    if (interpreter->doc == NULL || program->data == NULL || font_name == NULL) {
        return UINT32_MAX;
    }
    /* Form scopes are temporary and their addresses can be reused. The
     * view caches each font stream for the lifetime of this document. */
    for (i = 0u; i < interpreter->font_count; ++i) {
        if (interpreter->fonts[i].data != NULL &&
            strcmp(interpreter->fonts[i].name, font_name) == 0 &&
            interpreter->fonts[i].scope == program->data) {
            return (uint32_t)i;
        }
    }
    grown = (QwPdfRenderFontEntry *)realloc(
        interpreter->fonts,
        (interpreter->font_count + 1u) * sizeof(QwPdfRenderFontEntry));
    if (grown == NULL) {
        return UINT32_MAX;
    }
    interpreter->fonts = grown;
    memset(&interpreter->fonts[interpreter->font_count], 0,
           sizeof(QwPdfRenderFontEntry));
    {
        QwPdfRenderFontEntry *entry = &interpreter->fonts[interpreter->font_count];
        entry->data = (uint8_t *)malloc(program->size == 0u ? 1u
                                                            : program->size);
        if (entry->data == NULL) {
            return UINT32_MAX;
        }
        if (program->size != 0u) {
            memcpy(entry->data, program->data, program->size);
        }
        entry->size = program->size;
        entry->is_cff = program->is_cff;
        entry->units_per_em = program->units_per_em;
        snprintf(entry->name, sizeof(entry->name), "%.63s", font_name);
        entry->scope = program->data;
    }
    ++interpreter->font_count;
    return (uint32_t)(interpreter->font_count - 1u);
}

static int qw_pdf_render_append_glyphs(QwPdfInterpreter *interpreter,
                                       const QwPdfViewGlyph *glyphs,
                                       size_t count, uint32_t *out_offset) {
    QwPdfRenderGlyph *grown;
    size_t i;
    if (count == 0u) {
        *out_offset = (uint32_t)interpreter->glyph_count;
        return 1;
    }
    grown = (QwPdfRenderGlyph *)realloc(
        interpreter->glyphs,
        (interpreter->glyph_count + count) * sizeof(QwPdfRenderGlyph));
    if (grown == NULL) {
        return 0;
    }
    interpreter->glyphs = grown;
    *out_offset = (uint32_t)interpreter->glyph_count;
    for (i = 0u; i < count; ++i) {
        interpreter->glyphs[interpreter->glyph_count + i].gid = glyphs[i].gid;
        interpreter->glyphs[interpreter->glyph_count + i].advance =
            glyphs[i].advance;
    }
    interpreter->glyph_count += count;
    return 1;
}

static void qw_pdf_show_text(QwPdfInterpreter *interpreter, const uint8_t *bytes,
                             size_t length) {
    char local_utf8[1024];
    char *utf8 = local_utf8;
    size_t length_utf8 = 0u;
    size_t i;
    uint32_t text_offset = 0u;
    uint32_t text_length = 0u;
    uint32_t font_offset = 0u;
    uint32_t font_length = 0u;
    uint32_t raw_offset = 0u;
    uint32_t raw_length = 0u;
    QwPdfRenderTextEntry *entry;
    QwPdfRenderOp *op;
    uint32_t color;
    uint32_t run_font_index = UINT32_MAX;
    uint32_t run_glyph_offset = 0u;
    uint32_t run_glyph_count = 0u;

    if (!interpreter->text_active || length == 0u) {
        return;
    }
    {
        int is_type3 = 0;
        if (interpreter->doc != NULL && interpreter->state.font_name[0] != '\0' &&
            qw_pdf_view_font_is_type3(interpreter->doc, interpreter->page_index,
                                      interpreter->state.font_name,
                                      &is_type3) == QW_STATUS_OK &&
            is_type3) {
            double size = interpreter->state.font_size;
            double offset = 0.0;
            size_t code_index;
            for (code_index = 0u; code_index < length; ++code_index) {
                uint32_t code = bytes[code_index];
                QwPdfViewType3Glyph glyph;
                QwPdfRenderMatrix font_matrix;
                QwPdfRenderMatrix size_matrix;
                QwPdfRenderMatrix text_matrix;
                QwPdfRenderMatrix matrix;
                uint16_t advance = 0u;
                if (qw_pdf_poll_cancel(interpreter)) break;
                memset(&glyph, 0, sizeof(glyph));
                if (interpreter->state.text_render_mode == 3) {
                    glyph.content = NULL;
                    glyph.size = 0u;
                } else if (interpreter->depth < QW_PDF_MAX_DEPTH &&
                           qw_pdf_view_type3_glyph(interpreter->doc,
                                            interpreter->page_index,
                                            interpreter->state.font_name, code,
                                            &glyph) == QW_STATUS_OK) {
                    QwPdfRenderMatrix saved_tm = interpreter->tm;
                    QwPdfRenderMatrix saved_tlm = interpreter->tlm;
                    size_t saved_clip_op = interpreter->last_clip_op;
                    font_matrix.a = glyph.has_matrix ? glyph.matrix[0] : 0.001;
                    font_matrix.b = glyph.has_matrix ? glyph.matrix[1] : 0.0;
                    font_matrix.c = glyph.has_matrix ? glyph.matrix[2] : 0.0;
                    font_matrix.d = glyph.has_matrix ? glyph.matrix[3] : 0.001;
                    font_matrix.e = glyph.has_matrix ? glyph.matrix[4] : 0.0;
                    font_matrix.f = glyph.has_matrix ? glyph.matrix[5] : 0.0;
                    size_matrix.a = size;
                    size_matrix.b = 0.0;
                    size_matrix.c = 0.0;
                    size_matrix.d = size;
                    size_matrix.e = 0.0;
                    size_matrix.f = 0.0;
                    text_matrix = qw_pdf_multiply(
                        qw_pdf_translate(offset, 0.0), qw_pdf_text_placement(interpreter));
                    matrix = qw_pdf_multiply(font_matrix, size_matrix);
                    matrix = qw_pdf_multiply(matrix, text_matrix);
                    matrix = qw_pdf_multiply(matrix, interpreter->state.ctm);
                    /* A CharProc has its own graphics state and may itself
                     * contain text. Keep the outer text object intact. */
                    (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_SAVE);
                    interpreter->stack[interpreter->depth++] = interpreter->state;
                    interpreter->state.ctm = matrix;
                    interpreter->text_active = 0;
                    interpreter->last_clip_op = 0u;
                    qw_pdf_interpret_stream(interpreter, glyph.content,
                                            glyph.size);
                    interpreter->tm = saved_tm;
                    interpreter->tlm = saved_tlm;
                    interpreter->text_active = 1;
                    interpreter->last_clip_op = saved_clip_op;
                    interpreter->state = interpreter->stack[--interpreter->depth];
                    (void)qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_RESTORE);
                    if (interpreter->stop) {
                        break;
                    }
                }
                if (qw_pdf_view_font_advance(interpreter->doc,
                                             interpreter->page_index,
                                             interpreter->state.font_name, code,
                                             &advance) == QW_STATUS_OK) {
                    offset += (double)advance / 1000.0 * size;
                } else {
                    offset += 0.5 * size;
                }
                offset += interpreter->state.char_spacing;
                if (code == 32u) offset += interpreter->state.word_spacing;
            }
            qw_pdf_advance_text(interpreter, offset);
            return;
        }
    }
    /* Resolve the glyphs first: custom subset codes (0x01..0x0B and friends)
     * are drawable even though they do not form printable UTF-8, so the
     * readable string below is a projection and never a precondition. */
    if (interpreter->doc != NULL && interpreter->scope_depth > 0u) {
        QwPdfViewFontProgram program;
        QwPdfViewGlyph *glyphs = NULL;
        size_t count = 0u;
        memset(&program, 0, sizeof(program));
        if (qw_pdf_view_text_run_in_scope(
                interpreter->doc,
                interpreter->scopes[interpreter->scope_depth - 1u],
                interpreter->state.font_name, bytes, length, &program, &glyphs,
                &count) == QW_STATUS_OK) {
            run_font_index = qw_pdf_render_font_index(
                interpreter, interpreter->state.font_name, &program);
            if (qw_pdf_render_append_glyphs(interpreter, glyphs, count,
                                            &run_glyph_offset)) {
                run_glyph_count = (uint32_t)count;
            }
            free(glyphs);
        }
    }
    if (length > sizeof(local_utf8) / 2u) {
        utf8 = (char *)malloc(length * 2u);
        if (utf8 == NULL) {
            interpreter->stop = 1;
            return;
        }
    }
    for (i = 0u; i < length; ++i) {
        uint8_t byte = bytes[i];
        if (byte < 0x20u && byte != 0x09u) {
            continue;
        }
        if (byte < 0x80u) {
            utf8[length_utf8++] = (char)byte;
        } else {
            utf8[length_utf8++] = (char)(0xC0u | (byte >> 6));
            utf8[length_utf8++] = (char)(0x80u | (byte & 0x3Fu));
        }
    }
    if ((length_utf8 == 0u && run_glyph_count == 0u) ||
        !qw_pdf_append_string(interpreter, utf8, length_utf8, &text_offset,
                              &text_length)) {
        if (utf8 != local_utf8) free(utf8);
        return;
    }
    if (utf8 != local_utf8) free(utf8);
    if (interpreter->state.font_name[0] != '\0') {
        qw_pdf_append_string(interpreter, interpreter->state.font_name,
                             strlen(interpreter->state.font_name), &font_offset,
                             &font_length);
    }
    qw_pdf_append_string(interpreter, (const char *)bytes, length,
                         &raw_offset, &raw_length);
    interpreter->pending_font_index = run_font_index;
    interpreter->pending_glyph_offset = run_glyph_offset;
    interpreter->pending_glyph_count = run_glyph_count;
    if (!qw_pdf_ensure_text_capacity(interpreter)) {
        return;
    }
    entry = &interpreter->texts[interpreter->text_count];
    entry->offset = text_offset;
    entry->length = text_length;
    entry->font_offset = font_offset;
    entry->font_length = font_length;
    entry->raw_offset = raw_offset;
    entry->raw_length = raw_length;
    entry->mode = (uint8_t)interpreter->state.text_render_mode;
    entry->stroke_color = 0xFF000000u |
                          ((uint32_t)(interpreter->state.stroke[0] * 255.0) &
                           0xFFu) << 16 |
                          ((uint32_t)(interpreter->state.stroke[1] * 255.0) &
                           0xFFu) << 8 |
                          ((uint32_t)(interpreter->state.stroke[2] * 255.0) &
                           0xFFu);
    entry->stroke_width = interpreter->state.line_width;
    entry->font_index = interpreter->pending_font_index;
    entry->glyph_offset = interpreter->pending_glyph_offset;
    entry->glyph_count = interpreter->pending_glyph_count;
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_TEXT);
    if (op == NULL) {
        return;
    }
    color = 0xFF000000u |
            ((uint32_t)(interpreter->state.fill[0] * 255.0) & 0xFFu) << 16 |
            ((uint32_t)(interpreter->state.fill[1] * 255.0) & 0xFFu) << 8 |
            ((uint32_t)(interpreter->state.fill[2] * 255.0) & 0xFFu);
    op->data.text.matrix = qw_pdf_text_placement(interpreter);
    op->data.text.x = op->data.text.matrix.e;
    op->data.text.y = op->data.text.matrix.f;
    op->data.text.size = interpreter->state.font_size;
    op->data.text.color = color;
    op->data.text.text_index = (uint32_t)interpreter->text_count;
    if (entry->mode >= 4u && entry->mode <= 7u && run_glyph_count != 0u &&
        run_font_index != UINT32_MAX) {
        /* Accumulate all clipping runs in this text object. Index the op
         * rather than retaining its address across display-list growth. */
        if (interpreter->last_clip_op != 0u) {
            interpreter->ops[interpreter->last_clip_op - 1u].data.text.defer_clip = 1;
        }
        interpreter->last_clip_op = interpreter->op_count;
    }
    op->data.text.char_spacing = interpreter->state.char_spacing;
    op->data.text.word_spacing = interpreter->state.word_spacing;
    ++interpreter->text_count;
    {
        double advance = 0.0;
        QwStatus width_status = QW_STATUS_ERR_UNSUPPORTED;
        if (interpreter->doc != NULL && interpreter->scope_depth > 0u) {
            width_status = qw_pdf_view_text_width_in_scope(
                interpreter->doc,
                interpreter->scopes[interpreter->scope_depth - 1u],
                interpreter->state.font_name, 1000.0, bytes, length,
                &advance);
        }
        size_t codes = run_glyph_count != 0u ? run_glyph_count : length;
        if (width_status != QW_STATUS_OK) {
            advance = 0.5 * op->data.text.size * (double)codes;
        } else {
            advance = advance / 1000.0 * op->data.text.size;
        }
        advance += (double)codes * interpreter->state.char_spacing;
        if (codes == length && interpreter->state.word_spacing != 0.0) {
            for (i = 0u; i < length; ++i) {
                if (bytes[i] == 32u) advance += interpreter->state.word_spacing;
            }
        }
        qw_pdf_advance_text(interpreter, advance);
    }
}

void qw_pdf_show_token(QwPdfInterpreter *interpreter, QwPdfToken *token) {
    uint8_t local[512];
    QwPdfToken decoded = {0};
    QwPdfLexer input = token->encoded;
    if (token->length == 0u) return;
    if (token->length > SIZE_MAX / 2u || token->length > UINT32_MAX) {
        interpreter->stop = 1;
        return;
    }
    decoded.bytes = token->length <= sizeof(local) ? local :
                    (uint8_t *)malloc(token->length);
    if (decoded.bytes == NULL) {
        interpreter->stop = 1;
        return;
    }
    if (input.data[input.pos++] == '(') qw_pdf_lexer_string(&input, &decoded);
    else qw_pdf_lexer_hex(&input, &decoded);
    qw_pdf_show_text(interpreter, decoded.bytes, decoded.length);
    if (decoded.bytes != local) free(decoded.bytes);
}

/* Replay only arrays consumed by TJ. Keep a slice of the stream instead of
 * truncating long, finely kerned lines to a fixed number of operands. */
void qw_pdf_show_array(QwPdfInterpreter *interpreter, QwPdfLexer array) {
    QwPdfToken item;
    double size = interpreter->state.font_size;
    while (!interpreter->stop && qw_pdf_lexer_next(&array, &item)) {
        if (qw_pdf_poll_cancel(interpreter)) break;
        if (item.kind == QW_PDF_TOK_NUMBER) {
            qw_pdf_advance_text(interpreter, -item.number / 1000.0 * size);
        } else if (item.kind == QW_PDF_TOK_STRING) {
            qw_pdf_show_token(interpreter, &item);
        }
    }
}
