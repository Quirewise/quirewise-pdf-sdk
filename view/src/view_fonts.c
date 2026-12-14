#include "view_private.h"

static QwStatus qw_pdf_view_font_lookup(const QwPdfViewDoc *doc,
                                        size_t page_index, const char *name,
                                        QwPdfViewScope **out_scope,
                                        QwPdfObj **out_font);

QwStatus qw_pdf_view_font_is_type3(const QwPdfViewDoc *doc, size_t page_index,
                                   const char *font_name, int *out_is_type3) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    const char *subtype;
    QwStatus status;

    if (out_is_type3 == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    subtype = qw_pdf_obj_name(doc->document,
                              qw_pdf_dict_get(doc->document, font, "Subtype"));
    *out_is_type3 = subtype != NULL && strcmp(subtype, "Type3") == 0;
    qw_pdf_view_scope_free(scope);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_type3_glyph(const QwPdfViewDoc *doc, size_t page_index,
                                 const char *font_name, uint32_t code,
                                 QwPdfViewType3Glyph *out_glyph) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwPdfObj *char_procs;
    QwPdfObj *stream = NULL;
    QwBuffer buffer;
    QwError error;
    QwStatus status;
    char name[64];
    size_t i;
    int have_name = 0;

    if (out_glyph == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    if (qw_pdf_font_code_glyph_name(doc->document, font, code, name,
                                    sizeof(name)) == QW_STATUS_OK) {
        have_name = 1;
    }
    if (!have_name) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    char_procs = qw_pdf_resolve(
        doc->document, qw_pdf_dict_get(doc->document, font, "CharProcs"));
    if (char_procs == NULL || char_procs->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < char_procs->value.dict.count; ++i) {
        if (strcmp(char_procs->value.dict.entries[i].key, name) == 0) {
            stream = qw_pdf_resolve(doc->document,
                                    char_procs->value.dict.entries[i].value);
            break;
        }
    }
    if (stream == NULL || stream->kind != QW_PDF_STREAM) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    status = qw_pdf_stream_decode(doc->document, stream, &buffer, &error);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        qw_pdf_view_scope_free(scope);
        return status;
    }
    {
        uint8_t *copy = (uint8_t *)qw_arena_alloc(
            doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
        if (copy == NULL) {
            qw_buffer_free(&buffer);
            qw_pdf_view_scope_free(scope);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (buffer.size != 0u) {
            memcpy(copy, buffer.data, buffer.size);
        }
        memset(out_glyph, 0, sizeof(*out_glyph));
        out_glyph->struct_size = sizeof(*out_glyph);
        out_glyph->content = copy;
        out_glyph->size = buffer.size;
    }
    qw_buffer_free(&buffer);
    {
        QwPdfObj *matrix = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, font, "FontMatrix"));
        if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
            matrix->value.array.count >= 6u) {
            size_t m;
            for (m = 0u; m < 6u; ++m) {
                out_glyph->matrix[m] = qw_pdf_obj_number(
                    doc->document,
                    qw_pdf_array_get(doc->document, matrix, m),
                    m == 0u || m == 3u ? 0.001 : 0.0);
            }
            out_glyph->has_matrix = 1;
        }
    }
    qw_pdf_view_scope_free(scope);
    return QW_STATUS_OK;
}

static uint16_t qw_pdf_view_scope_advance(QwPdfDocument *document,
                                          QwPdfObj *font, uint32_t code) {
    QwPdfObj *target = font;
    const char *subtype = qw_pdf_obj_name(
        document, qw_pdf_dict_get(document, font, "Subtype"));
    if (subtype != NULL && strcmp(subtype, "Type0") == 0) {
        QwPdfObj *descendants = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, font, "DescendantFonts"));
        if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
            descendants->value.array.count > 0u) {
            QwPdfObj *child = qw_pdf_resolve(
                document, descendants->value.array.items[0]);
            QwPdfObj *w_array;
            double default_width = qw_pdf_obj_number(
                document, qw_pdf_dict_get(document, child, "DW"), 1000.0);
            if (child == NULL || child->kind != QW_PDF_DICT) {
                return 1000u;
            }
            w_array = qw_pdf_resolve(
                document, qw_pdf_dict_get(document, child, "W"));
            if (w_array != NULL && w_array->kind == QW_PDF_ARRAY) {
                size_t i = 0u;
                while (i < w_array->value.array.count) {
                    double first = qw_pdf_obj_number(
                        document,
                        qw_pdf_resolve(document,
                                       w_array->value.array.items[i]), -1.0);
                    QwPdfObj *next;
                    if (first < 0.0 || i + 1u >= w_array->value.array.count) {
                        break;
                    }
                    next = qw_pdf_resolve(document,
                                          w_array->value.array.items[i + 1u]);
                    if (next != NULL && next->kind == QW_PDF_ARRAY) {
                        if (code >= (uint32_t)first &&
                            code - (uint32_t)first < next->value.array.count) {
                            double width = qw_pdf_obj_number(
                                document,
                                qw_pdf_resolve(document,
                                               next->value.array
                                                   .items[code -
                                                          (uint32_t)first]),
                                default_width);
                            return (uint16_t)width;
                        }
                        i += 2u;
                    } else {
                        double last = qw_pdf_obj_number(document, next, -1.0);
                        double width = i + 2u < w_array->value.array.count
                                           ? qw_pdf_obj_number(
                                                 document,
                                                 qw_pdf_resolve(
                                                     document,
                                                     w_array->value.array
                                                         .items[i + 2u]),
                                                 default_width)
                                           : default_width;
                        if (last >= first && code >= (uint32_t)first &&
                            code <= (uint32_t)last) {
                            return (uint16_t)width;
                        }
                        i += 3u;
                    }
                }
            }
            return (uint16_t)default_width;
        }
        return 500u;
    }
    {
        QwPdfObj *widths = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, target, "Widths"));
        double first = qw_pdf_obj_number(
            document, qw_pdf_dict_get(document, target, "FirstChar"), -1.0);
        if (widths != NULL && widths->kind == QW_PDF_ARRAY && first >= 0.0 &&
            code >= (uint32_t)first &&
            code - (uint32_t)first < widths->value.array.count) {
            return (uint16_t)qw_pdf_obj_number(
                document, qw_pdf_resolve(document,
                                         widths->value.array
                                             .items[code - (uint32_t)first]),
                500.0);
        }
    }
    return 0u;
}

static QwStatus qw_pdf_view_scope_font(const QwPdfViewDoc *doc,
                                       const QwPdfViewScope *scope,
                                       const char *name, QwPdfObj **out_font);
QwStatus qw_pdf_view_font_program_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *name,
    QwPdfViewFontProgram *out_program);

QwStatus qw_pdf_view_text_run_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *font_name,
    const uint8_t *text, size_t length, QwPdfViewFontProgram *out_program,
    QwPdfViewGlyph **out_glyphs, size_t *out_count) {
    QwPdfObj *font = NULL;
    const char *subtype;
    int type0;
    size_t code_size;
    size_t count;
    QwPdfViewGlyph *glyphs;
    size_t i;
    QwStatus status;

    if (out_program == NULL || out_glyphs == NULL || out_count == NULL ||
        text == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_glyphs = NULL;
    *out_count = 0u;
    status = qw_pdf_view_scope_font(doc, scope, font_name, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_pdf_view_font_program_in_scope(doc, scope, font_name,
                                               out_program);
    if (status != QW_STATUS_OK) {
        return status;
    }
    subtype = qw_pdf_obj_name(doc->document,
                              qw_pdf_dict_get(doc->document, font, "Subtype"));
    type0 = subtype != NULL && strcmp(subtype, "Type0") == 0;
    code_size = type0 ? 2u : 1u;
    count = length / code_size;
    if (count == 0u) {
        return QW_STATUS_OK;
    }
    glyphs = (QwPdfViewGlyph *)calloc(count, sizeof(QwPdfViewGlyph));
    if (glyphs == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < count; ++i) {
        uint32_t code = text[i * code_size];
        uint32_t gid = 0u;
        if (type0) {
            code = ((uint32_t)text[i * 2u] << 8) | text[i * 2u + 1u];
            if (out_program->is_cff) {
                qw_pdf_cff_gid_for_cid(out_program->data, out_program->size,
                                       code, &gid);
            } else {
                QwPdfObj *descendants = qw_pdf_resolve(
                    doc->document,
                    qw_pdf_dict_get(doc->document, font, "DescendantFonts"));
                QwPdfObj *child =
                    descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
                            descendants->value.array.count > 0u
                        ? qw_pdf_resolve(doc->document,
                                         descendants->value.array.items[0])
                        : NULL;
                QwPdfObj *map = child != NULL
                                    ? qw_pdf_resolve(
                                          doc->document,
                                          qw_pdf_dict_get(doc->document, child,
                                                          "CIDToGIDMap"))
                                    : NULL;
                if (map != NULL && map->kind == QW_PDF_STREAM) {
                    QwBuffer buffer;
                    QwError error;
                    qw_error_clear(&error);
                    qw_buffer_init(&buffer);
                    if (qw_pdf_stream_decode(doc->document, map, &buffer,
                                             &error) == QW_STATUS_OK &&
                        (size_t)code * 2u + 2u <= buffer.size) {
                        gid = ((uint32_t)buffer.data[(size_t)code * 2u] << 8) |
                              buffer.data[(size_t)code * 2u + 1u];
                    }
                    qw_buffer_free(&buffer);
                } else {
                    gid = code;
                }
            }
        } else if (out_program->is_cff) {
            char name[64];
            if (qw_pdf_font_code_glyph_name(doc->document, font, code, name,
                                            sizeof(name)) == QW_STATUS_OK) {
                qw_pdf_cff_gid_for_name(out_program->data, out_program->size,
                                        name, &gid);
            }
        } else {
            uint32_t unicode = code;
            if (qw_pdf_font_code_unicode(doc->document, font, code, &unicode) !=
                QW_STATUS_OK) {
                unicode = code;
            }
            gid = qw_pdf_glyph_gid_for_code(out_program->data,
                                            out_program->size, unicode);
            if (gid == 0u && unicode != code) {
                gid = qw_pdf_glyph_gid_for_code(out_program->data,
                                                out_program->size, code);
            }
        }
        glyphs[i].gid = gid;
        glyphs[i].advance = qw_pdf_view_scope_advance(doc->document, font, code);
    }
    *out_glyphs = glyphs;
    *out_count = count;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_font_is_type0(const QwPdfViewDoc *doc, size_t page_index,
                                   const char *font_name, int *out_is_type0) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    const char *subtype;
    QwStatus status;

    if (out_is_type0 == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    subtype = qw_pdf_obj_name(doc->document,
                              qw_pdf_dict_get(doc->document, font, "Subtype"));
    *out_is_type0 = subtype != NULL && strcmp(subtype, "Type0") == 0;
    qw_pdf_view_scope_free(scope);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_font_cid_gid(const QwPdfViewDoc *doc, size_t page_index,
                                  const char *font_name, uint32_t cid,
                                  uint32_t *out_gid) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwPdfObj *child = NULL;
    QwPdfObj *descendants;
    QwPdfObj *map;
    QwStatus status;

    if (out_gid == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    descendants = qw_pdf_resolve(
        doc->document, qw_pdf_dict_get(doc->document, font, "DescendantFonts"));
    if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
        descendants->value.array.count > 0u) {
        child = qw_pdf_resolve(doc->document,
                               descendants->value.array.items[0]);
    }
    if (child == NULL || child->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    map = qw_pdf_resolve(doc->document,
                         qw_pdf_dict_get(doc->document, child, "CIDToGIDMap"));
    if (map != NULL && map->kind == QW_PDF_STREAM) {
        QwBuffer buffer;
        QwError error;
        qw_error_clear(&error);
        qw_buffer_init(&buffer);
        if (qw_pdf_stream_decode(doc->document, map, &buffer, &error) !=
            QW_STATUS_OK) {
            qw_buffer_free(&buffer);
            qw_pdf_view_scope_free(scope);
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if ((size_t)cid * 2u + 2u <= buffer.size) {
            *out_gid = ((uint32_t)buffer.data[(size_t)cid * 2u] << 8) |
                       buffer.data[(size_t)cid * 2u + 1u];
        } else {
            *out_gid = cid;
        }
        qw_buffer_free(&buffer);
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_OK;
    }
    *out_gid = cid;
    qw_pdf_view_scope_free(scope);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_font_glyph_name(const QwPdfViewDoc *doc,
                                     size_t page_index, const char *font_name,
                                     uint32_t code, char *out,
                                     size_t capacity) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwStatus status;

    if (out == NULL || capacity < 2u) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_pdf_font_code_glyph_name(doc->document, font, code, out,
                                         capacity);
    qw_pdf_view_scope_free(scope);
    return status;
}

QwStatus qw_pdf_view_font_unicode(const QwPdfViewDoc *doc, size_t page_index,
                                  const char *font_name, uint32_t code,
                                  uint32_t *out_codepoint) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwStatus status;

    if (out_codepoint == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_pdf_font_code_unicode(doc->document, font, code, out_codepoint);
    qw_pdf_view_scope_free(scope);
    return status;
}

QwStatus qw_pdf_view_font_advance(const QwPdfViewDoc *doc, size_t page_index,
                                  const char *font_name, uint32_t code,
                                  uint16_t *out_advance) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwPdfObj *target;
    const char *subtype;
    QwStatus status;

    if (out_advance == NULL || doc == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope,
                                     &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    target = font;
    subtype = qw_pdf_obj_name(doc->document,
                              qw_pdf_dict_get(doc->document, font, "Subtype"));
    if (subtype != NULL && strcmp(subtype, "Type0") == 0) {
        QwPdfObj *descendants = qw_pdf_resolve(
            doc->document,
            qw_pdf_dict_get(doc->document, font, "DescendantFonts"));
        QwPdfObj *child = NULL;
        if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
            descendants->value.array.count > 0u) {
            child = qw_pdf_resolve(doc->document,
                                   descendants->value.array.items[0]);
        }
        if (child == NULL || child->kind != QW_PDF_DICT) {
            qw_pdf_view_scope_free(scope);
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        target = child;
    }
    if (subtype != NULL && strcmp(subtype, "Type0") == 0) {
        QwPdfObj *w_array = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, target, "W"));
        double default_width = qw_pdf_obj_number(
            doc->document, qw_pdf_dict_get(doc->document, target, "DW"), 1000.0);
        *out_advance = (uint16_t)default_width;
        if (w_array != NULL && w_array->kind == QW_PDF_ARRAY) {
            size_t i = 0u;
            while (i < w_array->value.array.count) {
                QwPdfObj *first_obj = qw_pdf_resolve(
                    doc->document, w_array->value.array.items[i]);
                double first = qw_pdf_obj_number(doc->document, first_obj, -1.0);
                QwPdfObj *next;
                if (first < 0.0 || i + 1u >= w_array->value.array.count) break;
                next = qw_pdf_resolve(doc->document,
                                      w_array->value.array.items[i + 1u]);
                if (next != NULL && next->kind == QW_PDF_ARRAY) {
                    if (code >= (uint32_t)first &&
                        code - (uint32_t)first < next->value.array.count) {
                        QwPdfObj *width = qw_pdf_resolve(
                            doc->document,
                            next->value.array.items[code - (uint32_t)first]);
                        double w = qw_pdf_obj_number(doc->document, width,
                                                     default_width);
                        *out_advance = (uint16_t)w;
                        qw_pdf_view_scope_free(scope);
                        return QW_STATUS_OK;
                    }
                    i += 2u;
                } else {
                    double last = qw_pdf_obj_number(doc->document, next, -1.0);
                    QwPdfObj *width_obj = i + 2u < w_array->value.array.count
                                              ? qw_pdf_resolve(
                                                    doc->document,
                                                    w_array->value.array
                                                        .items[i + 2u])
                                              : NULL;
                    double width = qw_pdf_obj_number(doc->document, width_obj,
                                                     default_width);
                    if (last >= first && code >= (uint32_t)first &&
                        code <= (uint32_t)last) {
                        *out_advance = (uint16_t)width;
                        qw_pdf_view_scope_free(scope);
                        return QW_STATUS_OK;
                    }
                    i += 3u;
                }
            }
        }
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_OK;
    }
    {
        QwPdfObj *widths = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, target, "Widths"));
        double first_char = qw_pdf_obj_number(
            doc->document, qw_pdf_dict_get(doc->document, target, "FirstChar"),
            -1.0);
        if (widths == NULL || widths->kind != QW_PDF_ARRAY || first_char < 0.0) {
            qw_pdf_view_scope_free(scope);
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (code >= (uint32_t)first_char &&
            code - (uint32_t)first_char < widths->value.array.count) {
            QwPdfObj *width = qw_pdf_resolve(
                doc->document, widths->value.array.items[code -
                                                         (uint32_t)first_char]);
            *out_advance = (uint16_t)qw_pdf_obj_number(doc->document, width,
                                                       0.0);
            qw_pdf_view_scope_free(scope);
            return QW_STATUS_OK;
        }
    }
    qw_pdf_view_scope_free(scope);
    return QW_STATUS_ERR_UNSUPPORTED;
}

static QwStatus qw_pdf_view_font_lookup(const QwPdfViewDoc *doc,
                                        size_t page_index, const char *name,
                                        QwPdfViewScope **out_scope,
                                        QwPdfObj **out_font) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *fonts;
    QwPdfObj *font = NULL;
    QwStatus status;
    size_t i;

    *out_scope = NULL;
    *out_font = NULL;
    if (doc == NULL || doc->document == NULL || name == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    status = qw_pdf_view_scope_page(doc, page_index, &scope);
    if (status != QW_STATUS_OK) {
        return status;
    }
    fonts = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, scope->resources,
                                           "Font"));
    if (fonts == NULL || fonts->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < fonts->value.dict.count; ++i) {
        QwPdfObj *candidate = qw_pdf_resolve(
            doc->document, fonts->value.dict.entries[i].value);
        const char *base;
        if (strcmp(fonts->value.dict.entries[i].key, name) == 0) {
            font = candidate;
            break;
        }
        base = candidate != NULL && candidate->kind == QW_PDF_DICT
                   ? qw_pdf_obj_name(
                         doc->document,
                         qw_pdf_dict_get(doc->document, candidate, "BaseFont"))
                   : NULL;
        if (base != NULL && strcmp(base, name) == 0) {
            font = candidate;
            break;
        }
    }
    if (font == NULL || font->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    *out_scope = scope;
    *out_font = font;
    return QW_STATUS_OK;
}

static QwStatus qw_pdf_view_scope_font(const QwPdfViewDoc *doc,
                                       const QwPdfViewScope *scope,
                                       const char *name, QwPdfObj **out_font) {
    QwPdfObj *fonts;
    size_t i;

    *out_font = NULL;
    if (doc == NULL || scope == NULL || name == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    fonts = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, scope->resources,
                                           "Font"));
    if (fonts == NULL || fonts->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < fonts->value.dict.count; ++i) {
        QwPdfObj *candidate = qw_pdf_resolve(
            doc->document, fonts->value.dict.entries[i].value);
        const char *base;
        if (strcmp(fonts->value.dict.entries[i].key, name) == 0) {
            *out_font = candidate;
            return candidate != NULL && candidate->kind == QW_PDF_DICT
                       ? QW_STATUS_OK
                       : QW_STATUS_ERR_UNSUPPORTED;
        }
        base = candidate != NULL && candidate->kind == QW_PDF_DICT
                   ? qw_pdf_obj_name(
                         doc->document,
                         qw_pdf_dict_get(doc->document, candidate, "BaseFont"))
                   : NULL;
        if (base != NULL && strcmp(base, name) == 0) {
            *out_font = candidate;
            return QW_STATUS_OK;
        }
    }
    return QW_STATUS_ERR_UNSUPPORTED;
}

/*
 * Decodes `stream` at most once per document and hands out the memoised copy.
 *
 * The result borrows the document arena, exactly like the previous per-call
 * copy did; only the copy count changes. Memoisation is logically const state,
 * so the const handle is cast here rather than widening the public API.
 */
static QwStatus qw_pdf_view_font_program_cached(const QwPdfViewDoc *doc,
                                                QwPdfObj *stream, int is_cff,
                                                QwPdfViewFontProgram *out_program) {
    QwPdfViewDoc *mutable_doc = (QwPdfViewDoc *)(uintptr_t)doc;
    struct QwPdfViewFontProgramCache *node;
    QwBuffer buffer;
    QwError error;
    QwStatus status;

    for (node = mutable_doc->font_programs; node != NULL; node = node->next) {
        if (node->stream == stream) {
            break;
        }
    }
    if (node == NULL) {
        qw_error_clear(&error);
        qw_buffer_init(&buffer);
        status = qw_pdf_stream_decode(doc->document, stream, &buffer, &error);
        if (status != QW_STATUS_OK) {
            qw_buffer_free(&buffer);
            return status;
        }
        node = (struct QwPdfViewFontProgramCache *)calloc(1u, sizeof(*node));
        if (node == NULL) {
            qw_buffer_free(&buffer);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        node->data = (uint8_t *)qw_arena_alloc(
            doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
        if (node->data == NULL) {
            free(node);
            qw_buffer_free(&buffer);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (buffer.size != 0u) {
            memcpy(node->data, buffer.data, buffer.size);
        }
        node->stream = stream;
        node->size = buffer.size;
        node->is_cff = is_cff;
        node->units_per_em =
            is_cff ? 0u : qw_pdf_glyph_units_per_em(node->data, buffer.size);
        node->next = mutable_doc->font_programs;
        mutable_doc->font_programs = node;
        qw_buffer_free(&buffer);
    }
    memset(out_program, 0, sizeof(*out_program));
    out_program->struct_size = sizeof(*out_program);
    out_program->data = node->data;
    out_program->size = node->size;
    out_program->is_cff = node->is_cff;
    out_program->units_per_em = node->units_per_em;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_font_program_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope, const char *name,
    QwPdfViewFontProgram *out_program) {
    QwPdfObj *font = NULL;
    QwPdfObj *descriptor;
    QwPdfObj *stream = NULL;
    QwStatus status;
    size_t i;
    const char *key;
    int is_cff = 0;

    if (doc == NULL || doc->document == NULL || out_program == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    status = qw_pdf_view_scope_font(doc, scope, name, &font);
    if (status != QW_STATUS_OK) {
        return status;
    }
    descriptor = qw_pdf_resolve(
        doc->document, qw_pdf_dict_get(doc->document, font, "FontDescriptor"));
    if (descriptor == NULL || descriptor->kind != QW_PDF_DICT) {
        QwPdfObj *descendants = qw_pdf_resolve(
            doc->document,
            qw_pdf_dict_get(doc->document, font, "DescendantFonts"));
        if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
            descendants->value.array.count > 0u) {
            QwPdfObj *child = qw_pdf_resolve(
                doc->document, descendants->value.array.items[0]);
            if (child != NULL && child->kind == QW_PDF_DICT) {
                descriptor = qw_pdf_resolve(
                    doc->document,
                    qw_pdf_dict_get(doc->document, child, "FontDescriptor"));
            }
        }
    }
    if (descriptor == NULL || descriptor->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < 3u; ++i) {
        key = i == 0u ? "FontFile2" : (i == 1u ? "FontFile3" : "FontFile");
        stream = qw_pdf_resolve(doc->document,
                                qw_pdf_dict_get(doc->document, descriptor, key));
        if (stream != NULL && stream->kind == QW_PDF_STREAM) {
            is_cff = i == 1u ? 1 : 0;
            break;
        }
        stream = NULL;
    }
    if (stream == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    return qw_pdf_view_font_program_cached(doc, stream, is_cff, out_program);
}

QwStatus qw_pdf_view_font_program(const QwPdfViewDoc *doc, size_t page_index,
                                  const char *font_name,
                                  QwPdfViewFontProgram *out_program) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *fonts;
    QwPdfObj *font = NULL;
    QwPdfObj *descriptor;
    QwPdfObj *stream = NULL;
    QwStatus status;
    size_t i;
    const char *key;
    int is_cff = 0;

    if (doc == NULL || doc->document == NULL || font_name == NULL ||
        out_program == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    status = qw_pdf_view_scope_page(doc, page_index, &scope);
    if (status != QW_STATUS_OK) {
        return status;
    }
    fonts = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, scope->resources,
                                           "Font"));
    if (fonts == NULL || fonts->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < fonts->value.dict.count; ++i) {
        QwPdfObj *candidate = qw_pdf_resolve(
            doc->document, fonts->value.dict.entries[i].value);
        const char *base;
        if (strcmp(fonts->value.dict.entries[i].key, font_name) == 0) {
            font = candidate;
            break;
        }
        base = candidate != NULL && candidate->kind == QW_PDF_DICT
                   ? qw_pdf_obj_name(
                         doc->document,
                         qw_pdf_dict_get(doc->document, candidate, "BaseFont"))
                   : NULL;
        if (base != NULL && strcmp(base, font_name) == 0) {
            font = candidate;
            break;
        }
    }
    if (font == NULL || font->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    descriptor = qw_pdf_resolve(
        doc->document, qw_pdf_dict_get(doc->document, font, "FontDescriptor"));
    if (descriptor == NULL || descriptor->kind != QW_PDF_DICT) {
        QwPdfObj *descendants = qw_pdf_resolve(
            doc->document,
            qw_pdf_dict_get(doc->document, font, "DescendantFonts"));
        if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
            descendants->value.array.count > 0u) {
            QwPdfObj *child = qw_pdf_resolve(
                doc->document, descendants->value.array.items[0]);
            if (child != NULL && child->kind == QW_PDF_DICT) {
                descriptor = qw_pdf_resolve(
                    doc->document,
                    qw_pdf_dict_get(doc->document, child, "FontDescriptor"));
            }
        }
    }
    if (descriptor == NULL || descriptor->kind != QW_PDF_DICT) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < 3u; ++i) {
        key = i == 0u ? "FontFile2" : (i == 1u ? "FontFile3" : "FontFile");
        stream = qw_pdf_resolve(doc->document,
                                qw_pdf_dict_get(doc->document, descriptor, key));
        if (stream != NULL && stream->kind == QW_PDF_STREAM) {
            is_cff = i == 1u ? 1 : 0;
            break;
        }
        stream = NULL;
    }
    if (stream == NULL) {
        qw_pdf_view_scope_free(scope);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    status = qw_pdf_view_font_program_cached(doc, stream, is_cff, out_program);
    qw_pdf_view_scope_free(scope);
    return status;
}
