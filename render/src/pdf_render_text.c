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

/* ---- Unified unified layout text path  ---------------------------------- */

static size_t qw_pdf_utf8_put(char *out, uint32_t scalar) {
    if (scalar < 0x80u) {
        out[0] = (char)scalar;
        return 1u;
    }
    if (scalar < 0x800u) {
        out[0] = (char)(0xC0u | (scalar >> 6));
        out[1] = (char)(0x80u | (scalar & 0x3Fu));
        return 2u;
    }
    if (scalar < 0x10000u) {
        out[0] = (char)(0xE0u | (scalar >> 12));
        out[1] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (scalar & 0x3Fu));
        return 3u;
    }
    out[0] = (char)(0xF0u | (scalar >> 18));
    out[1] = (char)(0x80u | ((scalar >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (scalar & 0x3Fu));
    return 4u;
}

static int qw_pdf_layout_reserve(QwPdfInterpreter *interpreter, size_t count,
                                 uint32_t *out_offset) {
    size_t needed;
    if (count == 0u) {
        *out_offset = (uint32_t)interpreter->layout_glyph_count;
        return 1;
    }
    if (interpreter->layout_glyph_count > (size_t)UINT32_MAX - count) {
        interpreter->stop = 1;
        return 0;
    }
    needed = interpreter->layout_glyph_count + count;
    if (needed > interpreter->layout_glyph_capacity) {
        size_t next = interpreter->layout_glyph_capacity == 0u
                          ? 16u
                          : interpreter->layout_glyph_capacity;
        QwPdfRenderLayoutGlyph *grown;
        while (next < needed)
            next *= 2u;
        grown = (QwPdfRenderLayoutGlyph *)realloc(
            interpreter->layout_glyphs,
            next * sizeof(QwPdfRenderLayoutGlyph));
        if (grown == NULL) {
            interpreter->stop = 1;
            return 0;
        }
        interpreter->layout_glyphs = grown;
        interpreter->layout_glyph_capacity = next;
    }
    *out_offset = (uint32_t)interpreter->layout_glyph_count;
    return 1;
}

/* Page displacement -> text-matrix advance. `advance` is the page-space
 * advance of the shown glyphs (layout glyph/cluster advances); axis is the
 * text-space x (horizontal) or y (vertical) axis mapped through Tm and the
 * current CTM. Widths are never recomputed from the UTF-8 projection. */
static void qw_pdf_layout_advance_text(QwPdfInterpreter *interpreter,
                                       double advance_x, double advance_y,
                                       int vertical) {
    const QwPdfRenderMatrix *tm = &interpreter->tm;
    const QwPdfRenderMatrix *ctm = &interpreter->state.ctm;
    double ux = vertical ? tm->c : tm->a;
    double uy = vertical ? tm->d : tm->b;
    double px = ctm->a * ux + ctm->c * uy;
    double py = ctm->b * ux + ctm->d * uy;
    double len2 = px * px + py * py;
    double distance;
    if (!(len2 > 0.0))
        return;
    distance = (advance_x * px + advance_y * py) / len2;
    if (vertical) {
        interpreter->tm.e += distance * tm->c;
        interpreter->tm.f += distance * tm->d;
    } else {
        double scale = interpreter->state.horizontal_scale;
        qw_pdf_advance_text(interpreter,
                            distance / (scale != 0.0 ? scale : 1.0));
    }
}

/*
 * Emits one show-token from the unified unified layout. Returns 1 when the token
 * was handled (including blank tokens with no glyphs) and 0 to keep the
 * legacy path (annotation appearances, pattern tiles, Type 3 or a scope
 * mismatch).
 */
static int qw_pdf_layout_show_text(QwPdfInterpreter *interpreter,
                                   const uint8_t *bytes, size_t length,
                                   uint64_t source_offset,
                                   uint64_t source_end) {
    const QwPdfLayoutSnapshot *layout = interpreter->layout_snapshot;
    uint32_t scope;
    size_t scope_size = 0u;
    const uint8_t *scope_content;
    uint32_t stack_ids[64];
    uint32_t *glyph_ids = stack_ids;
    size_t glyph_count = 0u;
    uint32_t *clusters = NULL;
    size_t cluster_count = 0u;
    size_t cluster_capacity = 0u;
    size_t i;
    char *utf8 = NULL;
    size_t utf8_length = 0u;
    size_t utf8_capacity = 0u;
    uint32_t text_offset = 0u;
    uint32_t text_length = 0u;
    uint32_t font_offset = 0u;
    uint32_t font_length = 0u;
    uint32_t raw_offset = 0u;
    uint32_t raw_length = 0u;
    uint32_t layout_offset = 0u;
    QwPdfRenderTextEntry *entry;
    QwPdfRenderOp *op;
    uint32_t color;
    double advance_x = 0.0;
    double advance_y = 0.0;
    int vertical = 0;
    int have_vertical = 0;

    if (layout == NULL || interpreter->layout_scope_depth == 0u)
        return 0;
    scope = interpreter->layout_scopes[interpreter->layout_scope_depth - 1u];
    if (scope == QW_PDF_LAYOUT_NO_SCOPE || scope == QW_PDF_LAYOUT_NO_INDEX)
        return 0;
    scope_content = qw_pdf_layout_scope_content(layout, scope, &scope_size);
    if (scope_content == NULL || source_offset > scope_size)
        return 0;
    if (source_end > scope_size)
        source_end = scope_size;
    if (source_end <= source_offset)
        return 0;
    /* Collect the layout glyphs whose first source byte falls inside this token.
     * layout glyph order is paint order, so the slice keeps the authored order. */
    for (i = 0u; i < interpreter->layout_info.glyph_count; ++i) {
        const QwPdfLayoutGlyph *glyph = qw_pdf_layout_glyph(layout, (uint32_t)i);
        if (glyph != NULL && glyph->scope == scope &&
            glyph->offset >= source_offset && glyph->offset < source_end)
            ++glyph_count;
    }
    if (glyph_count > sizeof(stack_ids) / sizeof(stack_ids[0])) {
        glyph_ids = (uint32_t *)malloc(glyph_count * sizeof(uint32_t));
        if (glyph_ids == NULL) {
            interpreter->stop = 1;
            return 1;
        }
    }
    glyph_count = 0u;
    for (i = 0u; i < interpreter->layout_info.glyph_count; ++i) {
        const QwPdfLayoutGlyph *glyph = qw_pdf_layout_glyph(layout, (uint32_t)i);
        if (glyph != NULL && glyph->scope == scope &&
            glyph->offset >= source_offset && glyph->offset < source_end)
            glyph_ids[glyph_count++] = (uint32_t)i;
    }
    /* A layout font of kind TYPE3 stays on the legacy CharProc path. */
    if (glyph_count > 0u) {
        const QwPdfLayoutGlyph *first =
            qw_pdf_layout_glyph(layout, glyph_ids[0]);
        const QwPdfLayoutFont *font =
            first != NULL && first->font != QW_PDF_LAYOUT_NO_FONT
                ? qw_pdf_layout_font(layout, first->font)
                : NULL;
        if (font != NULL && font->kind == QW_PDF_LAYOUT_FONT_TYPE3) {
            if (glyph_ids != stack_ids)
                free(glyph_ids);
            return 0;
        }
        if (first != NULL) {
            vertical = first->writing_mode == QW_PDF_LAYOUT_WRITING_VERTICAL;
            have_vertical = 1;
        }
    }
    /* Clusters touched by this token: their Unicode scalars are the text
     * projection and glyphless clusters carry the blank advance. */
    for (i = 0u; i < interpreter->layout_info.source_count; ++i) {
        const QwPdfLayoutSourceChar *source =
            qw_pdf_layout_source(layout, (uint32_t)i);
        size_t c;
        int known = 0;
        if (source == NULL || source->scope != scope ||
            source->offset < source_offset || source->offset >= source_end)
            continue;
        for (c = 0u; c < cluster_count; ++c) {
            if (clusters[c] == source->cluster) {
                known = 1;
                break;
            }
        }
        if (known)
            continue;
        if (cluster_count == cluster_capacity) {
            size_t next = cluster_capacity == 0u ? 16u : cluster_capacity * 2u;
            uint32_t *grown =
                (uint32_t *)realloc(clusters, next * sizeof(uint32_t));
            if (grown == NULL) {
                free(clusters);
                if (glyph_ids != stack_ids)
                    free(glyph_ids);
                interpreter->stop = 1;
                return 1;
            }
            clusters = grown;
            cluster_capacity = next;
        }
        clusters[cluster_count++] = source->cluster;
    }
    if (glyph_count == 0u && cluster_count == 0u) {
        free(clusters);
        if (glyph_ids != stack_ids)
            free(glyph_ids);
        return 0;
    }
    /* Text projection: cluster Unicode scalars in source order encoded as
     * real UTF-8 (no byte-to-UTF-8 widening). */
    for (i = 0u; i < cluster_count; ++i) {
        const QwPdfLayoutCluster *cluster =
            qw_pdf_layout_cluster(layout, clusters[i]);
        const uint32_t *scalars;
        uint32_t s;
        size_t bytes_needed;
        if (cluster == NULL)
            continue;
        scalars = qw_pdf_layout_unicode(layout, cluster->unicode_offset,
                                        cluster->unicode_count);
        if (scalars == NULL)
            continue;
        bytes_needed = utf8_length + (size_t)cluster->unicode_count * 4u;
        if (bytes_needed > utf8_capacity) {
            size_t next = utf8_capacity == 0u ? 64u : utf8_capacity;
            char *grown;
            while (next < bytes_needed)
                next *= 2u;
            grown = (char *)realloc(utf8, next);
            if (grown == NULL) {
                free(utf8);
                free(clusters);
                if (glyph_ids != stack_ids)
                    free(glyph_ids);
                interpreter->stop = 1;
                return 1;
            }
            utf8 = grown;
            utf8_capacity = next;
        }
        for (s = 0u; s < cluster->unicode_count; ++s)
            utf8_length += qw_pdf_utf8_put(utf8 + utf8_length, scalars[s]);
        if (!have_vertical) {
            vertical =
                cluster->writing_mode == QW_PDF_LAYOUT_WRITING_VERTICAL;
            have_vertical = 1;
        }
        if (cluster->glyph_count == 0u) {
            advance_x += cluster->advance.dx;
            advance_y += cluster->advance.dy;
        }
    }
    for (i = 0u; i < glyph_count; ++i) {
        const QwPdfLayoutGlyph *glyph =
            qw_pdf_layout_glyph(layout, glyph_ids[i]);
        if (glyph != NULL) {
            advance_x += glyph->advance.dx;
            advance_y += glyph->advance.dy;
        }
    }
    if ((utf8_length == 0u && glyph_count == 0u) ||
        !qw_pdf_append_string(interpreter, utf8 != NULL ? utf8 : "",
                              utf8_length, &text_offset, &text_length)) {
        free(utf8);
        free(clusters);
        if (glyph_ids != stack_ids)
            free(glyph_ids);
        return 1;
    }
    free(utf8);
    if (interpreter->state.font_name[0] != '\0') {
        qw_pdf_append_string(interpreter, interpreter->state.font_name,
                             strlen(interpreter->state.font_name), &font_offset,
                             &font_length);
    }
    qw_pdf_append_string(interpreter, (const char *)bytes, length, &raw_offset,
                         &raw_length);
    if (!qw_pdf_layout_reserve(interpreter, glyph_count, &layout_offset)) {
        free(clusters);
        if (glyph_ids != stack_ids)
            free(glyph_ids);
        return 1;
    }
    for (i = 0u; i < glyph_count; ++i) {
        const QwPdfLayoutGlyph *glyph =
            qw_pdf_layout_glyph(layout, glyph_ids[i]);
        QwPdfRenderLayoutGlyph *record =
            &interpreter->layout_glyphs[layout_offset + i];
        memset(record, 0, sizeof(*record));
        if (glyph != NULL) {
            QwPdfRenderMatrix placement;
            placement.a = glyph->matrix.a;
            placement.b = glyph->matrix.b;
            placement.c = glyph->matrix.c;
            placement.d = glyph->matrix.d;
            placement.e = glyph->matrix.e;
            placement.f = glyph->matrix.f;
            record->matrix = qw_pdf_multiply(placement, interpreter->page_ctm);
            record->glyph_id = glyph->id;
            record->cluster_id = glyph->cluster;
            record->source_offset =
                glyph->offset <= UINT32_MAX ? (uint32_t)glyph->offset : 0u;
            record->source_span = glyph->span;
            {
                /* Em size along the writing axis and the layout pen displacement
                 * give the full-em advance ratio used by glyph hinting; no
                 * width is recomputed from the text projection. */
                double em = glyph->writing_mode ==
                                    QW_PDF_LAYOUT_WRITING_VERTICAL
                                ? hypot(glyph->matrix.c, glyph->matrix.d)
                                : hypot(glyph->matrix.a, glyph->matrix.b);
                double advance = hypot(glyph->advance.dx, glyph->advance.dy);
                double ratio = em > 0.0 ? advance / em * 1000.0 : 0.0;
                record->advance_1000 =
                    ratio > 0.0 && ratio < 65535.0
                        ? (uint32_t)(ratio + 0.5)
                        : 0u;
            }
            record->flags = glyph->flags;
            record->visibility = (uint8_t)glyph->visibility;
            record->mapping_source = (uint8_t)glyph->mapping_source;
            record->writing_mode = (uint8_t)glyph->writing_mode;
            record->direction = (uint8_t)glyph->direction;
        } else {
            record->matrix = qw_pdf_identity();
        }
    }
    interpreter->layout_glyph_count += glyph_count;
    free(clusters);
    if (glyph_ids != stack_ids)
        free(glyph_ids);
    if (!qw_pdf_ensure_text_capacity(interpreter))
        return 1;
    entry = &interpreter->texts[interpreter->text_count];
    memset(entry, 0, sizeof(*entry));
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
    entry->font_index = UINT32_MAX;
    entry->glyph_offset = 0u;
    entry->glyph_count = (uint32_t)glyph_count;
    entry->layout_glyph_offset = layout_offset;
    entry->layout_glyph_count = (uint32_t)glyph_count;
    entry->flags = QW_PDF_RENDER_TEXT_FLAG_LAYOUT;
    op = qw_pdf_emit(interpreter, QW_PDF_RENDER_OP_TEXT);
    if (op == NULL)
        return 1;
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
    op->data.text.char_spacing = interpreter->state.char_spacing;
    op->data.text.word_spacing = interpreter->state.word_spacing;
    if (entry->mode >= 4u && entry->mode <= 7u && glyph_count != 0u) {
        if (interpreter->last_clip_op != 0u)
            interpreter->ops[interpreter->last_clip_op - 1u]
                .data.text.defer_clip = 1;
        interpreter->last_clip_op = interpreter->op_count;
    }
    ++interpreter->text_count;
    qw_pdf_layout_advance_text(interpreter, advance_x, advance_y, vertical);
    return 1;
}

static void qw_pdf_show_text(QwPdfInterpreter *interpreter, const uint8_t *bytes,
                             size_t length, uint64_t source_offset,
                             uint64_t source_end) {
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
        const QwPdfViewScope *type3_scope =
            interpreter->scope_depth > 0u
                ? interpreter->scopes[interpreter->scope_depth - 1u]
                : NULL;
        if (interpreter->doc != NULL && type3_scope != NULL &&
            interpreter->state.font_name[0] != '\0' &&
            qw_pdf_view_font_is_type3_in_scope(
                interpreter->doc, type3_scope, interpreter->state.font_name,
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
                           qw_pdf_view_type3_glyph_in_scope(
                               interpreter->doc, type3_scope,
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
                if (qw_pdf_view_font_advance_in_scope(
                        interpreter->doc, type3_scope,
                        interpreter->state.font_name, code, &advance) ==
                    QW_STATUS_OK) {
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
    if (qw_pdf_layout_show_text(interpreter, bytes, length, source_offset,
                                source_end))
        return;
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
    memset(entry, 0, sizeof(*entry));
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
    uint64_t source_offset = (uint64_t)token->encoded.pos;
    uint64_t source_end = (uint64_t)token->encoded.size;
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
    qw_pdf_show_text(interpreter, decoded.bytes, decoded.length,
                     source_offset, source_end);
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
