/*
 * PDF view fonts: font resource snapshots, widths, Type 0/Type 3 and simple
 * font mapping, glyph names/Unicode/advances and the memoised font program.
 *
 * The program cache nodes are owned by the document handle and released with
 * it; the program bytes themselves live in the document arena.
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static void qw_pdf_view_fonts_free_items(QwPdfViewFont *items, size_t count) {
    size_t i;

    if (items == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        free((void *)items[i].name);
        free((void *)items[i].subtype);
    }
    free(items);
}

static int qw_pdf_view_font_glyph_count(QwPdfDocument *document,
                                        QwPdfObj *font) {
    QwPdfObj *descendants =
        qw_pdf_resolve(document, qw_pdf_dict_get(document, font,
                                                 "DescendantFonts"));
    if (descendants != NULL && descendants->kind == QW_PDF_ARRAY &&
        descendants->value.array.count > 0u) {
        QwPdfObj *descendant =
            qw_pdf_resolve(document, qw_pdf_array_get(document, descendants, 0u));
        QwPdfObj *widths =
            qw_pdf_resolve(document, qw_pdf_dict_get(document, descendant,
                                                     "W"));
        long long total = 0;
        size_t i;
        if (widths != NULL && widths->kind == QW_PDF_ARRAY) {
            for (i = 0u; i < widths->value.array.count; ++i) {
                QwPdfObj *entry = qw_pdf_resolve(
                    document, qw_pdf_array_get(document, widths, i));
                if (entry == NULL) {
                    continue;
                }
                if (entry->kind == QW_PDF_ARRAY) {
                    total += (long long)entry->value.array.count;
                } else if (entry->kind == QW_PDF_INT && i + 1u < widths->value.array.count) {
                    QwPdfObj *next = qw_pdf_resolve(
                        document, qw_pdf_array_get(document, widths, i + 1u));
                    if (next != NULL && next->kind == QW_PDF_INT) {
                        long long first = entry->value.integer;
                        long long last = next->value.integer;
                        if (last >= first) {
                            total += last - first + 1;
                        }
                        ++i;
                    }
                }
            }
        }
        if (total > 0) {
            return total > 65536 ? 65536 : (int)total;
        }
        return 0;
    }
    {
        long long first = qw_pdf_obj_int(
            document, qw_pdf_dict_get(document, font, "FirstChar"), -1);
        long long last = qw_pdf_obj_int(
            document, qw_pdf_dict_get(document, font, "LastChar"), -1);
        if (first >= 0 && last >= first) {
            return (int)(last - first + 1);
        }
    }
    return 0;
}

QwStatus qw_pdf_view_page_fonts(QwPdfViewDoc *doc, size_t index,
                                QwPdfViewPageFonts *out_fonts) {
    const QwPdfPage *page;
    QwPdfObj *resources;
    QwPdfObj *fonts;
    QwPdfViewFont *items = NULL;
    size_t count = 0u;
    size_t charged = 0u;
    size_t i;

    if (doc == NULL || out_fonts == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_fonts, 0, sizeof(*out_fonts));
    out_fonts->struct_size = sizeof(*out_fonts);
    resources = qw_pdf_resolve(doc->document, page->resources);
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    fonts = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, resources, "Font"));
    if (fonts == NULL || fonts->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    if (fonts->value.dict.count > 0u) {
        items = (QwPdfViewFont *)calloc(fonts->value.dict.count,
                                        sizeof(QwPdfViewFont));
        if (items == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    for (i = 0u; i < fonts->value.dict.count; ++i) {
        QwPdfDictEntry *entry = &fonts->value.dict.entries[i];
        QwPdfObj *font = qw_pdf_resolve(doc->document, entry->value);
        QwPdfObj *subtype_object;
        QwPdfObj *descriptor;
        const char *base_name;
        const char *subtype_name;
        QwPdfViewFont *info;
        int embedded = 0;
        double ascent = 0.0;
        double descent = 0.0;
        size_t item_cost = sizeof(QwPdfViewFont);

        if (font == NULL || font->kind != QW_PDF_DICT) {
            continue;
        }
        base_name = qw_pdf_obj_name(
            doc->document, qw_pdf_dict_get(doc->document, font, "BaseFont"));
        subtype_object = qw_pdf_dict_get(doc->document, font, "Subtype");
        subtype_name = qw_pdf_obj_name(doc->document, subtype_object);
        descriptor = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, font,
                                           "FontDescriptor"));
        if (descriptor != NULL && descriptor->kind == QW_PDF_DICT) {
            embedded = qw_pdf_dict_get(doc->document, descriptor,
                                       "FontFile") != NULL ||
                       qw_pdf_dict_get(doc->document, descriptor,
                                       "FontFile2") != NULL ||
                       qw_pdf_dict_get(doc->document, descriptor,
                                       "FontFile3") != NULL;
            ascent = qw_pdf_obj_number(
                         doc->document,
                         qw_pdf_dict_get(doc->document, descriptor, "Ascent"),
                         0.0) /
                     1000.0;
            descent = qw_pdf_obj_number(
                          doc->document,
                          qw_pdf_dict_get(doc->document, descriptor,
                                          "Descent"),
                          0.0) /
                      1000.0;
        }
        if (base_name != NULL) item_cost += strlen(base_name) + 1u;
        if (subtype_name != NULL) item_cost += strlen(subtype_name) + 1u;
        if (!qw_pdf_view_budget_ok(doc, charged + item_cost)) {
            qw_pdf_view_fonts_free_items(items, count);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        info = &items[count];
        info->name = qw_pdf_view_strdup(base_name);
        info->subtype = qw_pdf_view_strdup(subtype_name);
        info->embedded = embedded;
        info->glyph_count = qw_pdf_view_font_glyph_count(doc->document, font);
        info->ascent = ascent;
        info->descent = descent;
        if (descriptor != NULL && descriptor->kind == QW_PDF_DICT) {
            QwPdfObj *bbox =
                qw_pdf_resolve(doc->document, qw_pdf_dict_get(
                                                   doc->document, descriptor,
                                                   "FontBBox"));
            if (bbox != NULL && bbox->kind == QW_PDF_ARRAY &&
                bbox->value.array.count == 4u) {
                info->bbox.x0 =
                    qw_pdf_obj_number(doc->document,
                                      qw_pdf_array_get(doc->document, bbox, 0u),
                                      0.0);
                info->bbox.y0 =
                    qw_pdf_obj_number(doc->document,
                                      qw_pdf_array_get(doc->document, bbox, 1u),
                                      0.0);
                info->bbox.x1 =
                    qw_pdf_obj_number(doc->document,
                                      qw_pdf_array_get(doc->document, bbox, 2u),
                                      0.0);
                info->bbox.y1 =
                    qw_pdf_obj_number(doc->document,
                                      qw_pdf_array_get(doc->document, bbox, 3u),
                                      0.0);
            }
        }
        if ((base_name != NULL && info->name == NULL) ||
            (subtype_name != NULL && info->subtype == NULL)) {
            qw_pdf_view_fonts_free_items(items, count);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        charged += item_cost;
        ++count;
    }
    out_fonts->items = items;
    out_fonts->count = count;
    out_fonts->reserved = charged;
    out_fonts->owner = doc;
    qw_pdf_view_budget_charge(doc, charged);
    return QW_STATUS_OK;
}

void qw_pdf_view_page_fonts_free(QwPdfViewPageFonts *fonts) {
    if (fonts == NULL) {
        return;
    }
    qw_pdf_view_fonts_free_items(fonts->items, fonts->count);
    qw_pdf_view_budget_release(fonts->owner, fonts->reserved);
    memset(fonts, 0, sizeof(*fonts));
}

static QwPdfObj *qw_pdf_view_scope_resources(QwPdfDocument *document,
                                             const QwPdfPage *page,
                                             const char *form_name) {
    QwPdfObj *resources = qw_pdf_resolve(document, page->resources);

    if (form_name != NULL && form_name[0] != '\0' && resources != NULL &&
        resources->kind == QW_PDF_DICT) {
        QwPdfObj *xobjects = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, resources, "XObject"));
        size_t i;
        if (xobjects != NULL && xobjects->kind == QW_PDF_DICT) {
            for (i = 0u; i < xobjects->value.dict.count; ++i) {
                if (strcmp(xobjects->value.dict.entries[i].key, form_name) ==
                    0) {
                    QwPdfObj *stream = qw_pdf_resolve(
                        document, xobjects->value.dict.entries[i].value);
                    QwPdfObj *form_resources;
                    if (stream == NULL || stream->kind != QW_PDF_STREAM) {
                        break;
                    }
                    form_resources = qw_pdf_resolve(
                        document, qw_pdf_stream_dict_get(document, stream,
                                                         "Resources"));
                    if (form_resources != NULL &&
                        form_resources->kind == QW_PDF_DICT) {
                        return form_resources;
                    }
                    break;
                }
            }
        }
    }
    return resources;
}

static QwPdfObj *qw_pdf_view_font_in_resources(QwPdfDocument *document,
                                               QwPdfObj *resources,
                                               const char *font_name) {
    QwPdfObj *fonts;
    size_t i;

    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return NULL;
    }
    fonts = qw_pdf_resolve(document, qw_pdf_dict_get(document, resources,
                                                    "Font"));
    if (fonts == NULL || fonts->kind != QW_PDF_DICT || font_name == NULL) {
        return NULL;
    }
    for (i = 0u; i < fonts->value.dict.count; ++i) {
        if (strcmp(fonts->value.dict.entries[i].key, font_name) == 0) {
            return qw_pdf_resolve(document, fonts->value.dict.entries[i].value);
        }
    }
    return NULL;
}

static double qw_pdf_view_type0_width(QwPdfDocument *document, QwPdfObj *font,
                                      unsigned code) {
    QwPdfObj *descendants = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, font, "DescendantFonts"));
    QwPdfObj *descendant;
    QwPdfObj *widths;
    double default_width = 1000.0;
    size_t i;

    if (descendants == NULL || descendants->kind != QW_PDF_ARRAY ||
        descendants->value.array.count == 0u) {
        return 500.0;
    }
    descendant = qw_pdf_resolve(
        document, qw_pdf_array_get(document, descendants, 0u));
    if (descendant == NULL) {
        return 500.0;
    }
    default_width = qw_pdf_obj_number(
        document, qw_pdf_dict_get(document, descendant, "DW"), 1000.0);
    widths = qw_pdf_resolve(document, qw_pdf_dict_get(document, descendant,
                                                     "W"));
    if (widths == NULL || widths->kind != QW_PDF_ARRAY) {
        return default_width;
    }
    for (i = 0u; i < widths->value.array.count; ++i) {
        long long first = qw_pdf_obj_int(
            document, qw_pdf_array_get(document, widths, i), -1);
        QwPdfObj *next;
        if (first < 0) {
            continue;
        }
        next = qw_pdf_resolve(document,
                              qw_pdf_array_get(document, widths, i + 1u));
        if (next == NULL) {
            continue;
        }
        if (next->kind == QW_PDF_ARRAY) {
            size_t count = next->value.array.count;
            if ((unsigned long long)code >= (unsigned long long)first &&
                (unsigned long long)code < (unsigned long long)first + count) {
                return qw_pdf_obj_number(
                    document,
                    qw_pdf_array_get(document, next,
                                     (size_t)(code - (unsigned)first)),
                    default_width);
            }
        } else if (next->kind == QW_PDF_INT) {
            long long last = next->value.integer;
            if ((long long)code >= first && (long long)code <= last) {
                return qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, widths, i + 2u),
                    default_width);
            }
            i += 1u;
        }
    }
    return default_width;
}

static double qw_pdf_view_simple_width(QwPdfDocument *document,
                                       QwPdfObj *font, unsigned code) {
    QwPdfObj *widths = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, font, "Widths"));
    long long first = qw_pdf_obj_int(
        document, qw_pdf_dict_get(document, font, "FirstChar"), 0);
    QwPdfObj *descriptor = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, font, "FontDescriptor"));
    double missing = 500.0;

    if (descriptor != NULL && descriptor->kind == QW_PDF_DICT) {
        missing = qw_pdf_obj_number(
            document, qw_pdf_dict_get(document, descriptor, "MissingWidth"),
            500.0);
    }
    if (widths != NULL && widths->kind == QW_PDF_ARRAY && first >= 0) {
        size_t index = (size_t)code - (size_t)first;
        if (index < widths->value.array.count) {
            return qw_pdf_obj_number(
                document, qw_pdf_array_get(document, widths, index), missing);
        }
    }
    return missing;
}

QwStatus qw_pdf_view_text_width(const QwPdfViewDoc *doc, size_t index,
                                const char *font_name, double font_size,
                                const uint8_t *bytes, size_t length,
                                double *out_width) {
    const QwPdfPage *page;
    QwPdfObj *font;
    const char *subtype;
    int type0;
    double total = 0.0;
    size_t i;

    if (doc == NULL || doc->document == NULL || bytes == NULL ||
        out_width == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    {
        QwPdfObj *resources =
            qw_pdf_view_scope_resources(doc->document, page, NULL);
        font = qw_pdf_view_font_in_resources(doc->document, resources,
                                             font_name);
    }
    if (font == NULL || font->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    subtype = qw_pdf_obj_name(
        doc->document, qw_pdf_dict_get(doc->document, font, "Subtype"));
    type0 = subtype != NULL && strcmp(subtype, "Type0") == 0;
    if (type0) {
        for (i = 0u; i + 1u < length; i += 2u) {
            unsigned code = ((unsigned)bytes[i] << 8) | (unsigned)bytes[i + 1u];
            total += qw_pdf_view_type0_width(doc->document, font, code);
        }
    } else {
        for (i = 0u; i < length; ++i) {
            total += qw_pdf_view_simple_width(doc->document, font, bytes[i]);
        }
    }
    if (font_size > 0.0) {
        total = total / 1000.0 * font_size;
    }
    *out_width = total;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_width_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, double font_size, const uint8_t *bytes,
    size_t length, double *out_width) {
    QwPdfObj *font;
    const char *subtype;
    int type0;
    double total = 0.0;
    size_t i;

    if (doc == NULL || doc->document == NULL || bytes == NULL ||
        out_width == NULL || scope == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    font = qw_pdf_view_font_in_resources(doc->document, scope->resources,
                                         font_name);
    if (font == NULL || font->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    subtype = qw_pdf_obj_name(
        doc->document, qw_pdf_dict_get(doc->document, font, "Subtype"));
    type0 = subtype != NULL && strcmp(subtype, "Type0") == 0;
    if (type0) {
        for (i = 0u; i + 1u < length; i += 2u) {
            unsigned code = ((unsigned)bytes[i] << 8) | (unsigned)bytes[i + 1u];
            total += qw_pdf_view_type0_width(doc->document, font, code);
        }
    } else {
        for (i = 0u; i < length; ++i) {
            total += qw_pdf_view_simple_width(doc->document, font, bytes[i]);
        }
    }
    if (font_size > 0.0) {
        total = total / 1000.0 * font_size;
    }
    *out_width = total;
    return QW_STATUS_OK;
}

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

QwStatus qw_pdf_view_font_is_type3_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, int *out_is_type3) {
    QwPdfObj *font;
    const char *subtype;
    if (doc == NULL || doc->document == NULL || scope == NULL ||
        font_name == NULL || out_is_type3 == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) return QW_STATUS_ERR_SECURITY;
    if (scope->doc != doc) return QW_STATUS_ERR_INVALID_ARGUMENT;
    font = qw_pdf_view_font_in_resources(doc->document, scope->resources,
                                         font_name);
    if (font == NULL || font->kind != QW_PDF_DICT)
        return QW_STATUS_ERR_UNSUPPORTED;
    subtype = qw_pdf_obj_name(doc->document,
                              qw_pdf_dict_get(doc->document, font, "Subtype"));
    *out_is_type3 = subtype != NULL && strcmp(subtype, "Type3") == 0;
    return QW_STATUS_OK;
}

static QwStatus qw_pdf_view_type3_glyph_for_font(
    const QwPdfViewDoc *doc, QwPdfObj *font, uint32_t code,
    QwPdfViewType3Glyph *out_glyph) {
    QwPdfObj *char_procs;
    QwPdfObj *stream = NULL;
    QwBuffer buffer;
    QwError error;
    QwStatus status;
    char name[64];
    size_t i;
    int have_name = 0;

    if (qw_pdf_font_code_glyph_name(doc->document, font, code, name,
                                    sizeof(name)) == QW_STATUS_OK) {
        have_name = 1;
    }
    if (!have_name) return QW_STATUS_ERR_UNSUPPORTED;
    char_procs = qw_pdf_resolve(
        doc->document, qw_pdf_dict_get(doc->document, font, "CharProcs"));
    if (char_procs == NULL || char_procs->kind != QW_PDF_DICT)
        return QW_STATUS_ERR_UNSUPPORTED;
    for (i = 0u; i < char_procs->value.dict.count; ++i) {
        if (strcmp(char_procs->value.dict.entries[i].key, name) == 0) {
            stream = qw_pdf_resolve(doc->document,
                                    char_procs->value.dict.entries[i].value);
            break;
        }
    }
    if (stream == NULL || stream->kind != QW_PDF_STREAM)
        return QW_STATUS_ERR_UNSUPPORTED;
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    status = qw_pdf_stream_decode(doc->document, stream, &buffer, &error);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return status;
    }
    {
        uint8_t *copy = (uint8_t *)qw_arena_alloc(
            doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
        if (copy == NULL) {
            qw_buffer_free(&buffer);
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
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_type3_glyph(const QwPdfViewDoc *doc, size_t page_index,
                                 const char *font_name, uint32_t code,
                                 QwPdfViewType3Glyph *out_glyph) {
    QwPdfViewScope *scope = NULL;
    QwPdfObj *font = NULL;
    QwStatus status;
    if (out_glyph == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_font_lookup(doc, page_index, font_name, &scope, &font);
    if (status != QW_STATUS_OK) return status;
    status = qw_pdf_view_type3_glyph_for_font(doc, font, code, out_glyph);
    qw_pdf_view_scope_free(scope);
    return status;
}

QwStatus qw_pdf_view_type3_glyph_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, uint32_t code, QwPdfViewType3Glyph *out_glyph) {
    QwPdfObj *font;
    if (doc == NULL || doc->document == NULL || scope == NULL ||
        font_name == NULL || out_glyph == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) return QW_STATUS_ERR_SECURITY;
    if (scope->doc != doc) return QW_STATUS_ERR_INVALID_ARGUMENT;
    font = qw_pdf_view_font_in_resources(doc->document, scope->resources,
                                         font_name);
    if (font == NULL || font->kind != QW_PDF_DICT)
        return QW_STATUS_ERR_UNSUPPORTED;
    return qw_pdf_view_type3_glyph_for_font(doc, font, code, out_glyph);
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
        } else {
            qw_pdf_view_simple_gid(doc->document, font, out_program, code,
                                   &gid);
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

QwStatus qw_pdf_view_font_advance_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *font_name, uint32_t code, uint16_t *out_advance) {
    QwPdfObj *font;
    QwPdfObj *widths;
    double first_char;
    if (doc == NULL || doc->document == NULL || scope == NULL ||
        font_name == NULL || out_advance == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) return QW_STATUS_ERR_SECURITY;
    if (scope->doc != doc) return QW_STATUS_ERR_INVALID_ARGUMENT;
    font = qw_pdf_view_font_in_resources(doc->document, scope->resources,
                                         font_name);
    if (font == NULL || font->kind != QW_PDF_DICT)
        return QW_STATUS_ERR_UNSUPPORTED;
    widths = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, font, "Widths"));
    first_char = qw_pdf_obj_number(
        doc->document, qw_pdf_dict_get(doc->document, font, "FirstChar"),
        -1.0);
    if (widths == NULL || widths->kind != QW_PDF_ARRAY || first_char < 0.0)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (code >= (uint32_t)first_char &&
        code - (uint32_t)first_char < widths->value.array.count) {
        QwPdfObj *width = qw_pdf_resolve(
            doc->document,
            widths->value.array.items[code - (uint32_t)first_char]);
        *out_advance = (uint16_t)qw_pdf_obj_number(doc->document, width, 0.0);
        return QW_STATUS_OK;
    }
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
