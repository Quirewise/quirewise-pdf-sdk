#include "view_private.h"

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

QwStatus qw_pdf_view_page_content(const QwPdfViewDoc *doc, size_t index,
                                  const uint8_t **out_bytes,
                                  size_t *out_size) {
    const QwPdfPage *page;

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
    if (out_bytes != NULL) {
        *out_bytes = page->content.data;
    }
    if (out_size != NULL) {
        *out_size = page->content.size;
    }
    return QW_STATUS_OK;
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

static int qw_pdf_view_form_count(QwPdfDocument *document, QwPdfObj *xobjects) {
    size_t i;
    int count = 0;
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        QwPdfObj *stream = qw_pdf_resolve(document,
                                          xobjects->value.dict.entries[i].value);
        const char *subtype;
        if (stream == NULL || stream->kind != QW_PDF_STREAM) {
            continue;
        }
        subtype = qw_pdf_obj_name(
            document, qw_pdf_stream_dict_get(document, stream, "Subtype"));
        if (subtype != NULL && strcmp(subtype, "Form") == 0) {
            ++count;
        }
    }
    return count;
}

QwStatus qw_pdf_view_page_forms(const QwPdfViewDoc *doc, size_t index,
                                QwPdfViewPageForms *out_forms) {
    const QwPdfPage *page;
    QwPdfObj *resources;
    QwPdfObj *xobjects;
    QwPdfViewForm *items = NULL;
    size_t count = 0u;
    size_t i;

    if (doc == NULL || out_forms == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_forms, 0, sizeof(*out_forms));
    out_forms->struct_size = sizeof(*out_forms);
    resources = qw_pdf_resolve(doc->document, page->resources);
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    xobjects = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, resources,
                                              "XObject"));
    if (xobjects == NULL || xobjects->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    {
        int total = qw_pdf_view_form_count(doc->document, xobjects);
        if (total <= 0) {
            return QW_STATUS_OK;
        }
        items = (QwPdfViewForm *)calloc((size_t)total, sizeof(QwPdfViewForm));
        if (items == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        QwPdfDictEntry *entry = &xobjects->value.dict.entries[i];
        QwPdfObj *stream = qw_pdf_resolve(doc->document, entry->value);
        const char *subtype;
        QwPdfObj *matrix;
        QwPdfObj *bbox;
        QwBuffer buffer;
        QwError error;
        uint8_t *copy;

        if (stream == NULL || stream->kind != QW_PDF_STREAM) {
            continue;
        }
        subtype = qw_pdf_obj_name(
            doc->document, qw_pdf_stream_dict_get(doc->document, stream,
                                                  "Subtype"));
        if (subtype == NULL || strcmp(subtype, "Form") != 0) {
            continue;
        }
        qw_error_clear(&error);
        qw_buffer_init(&buffer);
        if (qw_pdf_stream_decode(doc->document, stream, &buffer, &error) !=
            QW_STATUS_OK) {
            qw_buffer_free(&buffer);
            continue;
        }
        copy = (uint8_t *)qw_arena_alloc(doc->arena,
                                         buffer.size == 0u ? 1u : buffer.size,
                                         1);
        if (copy == NULL) {
            qw_buffer_free(&buffer);
            qw_pdf_view_page_forms_free(out_forms);
            free(items);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (buffer.size > 0u) {
            memcpy(copy, buffer.data, buffer.size);
        }
        items[count].name = qw_pdf_view_strdup(entry->key);
        qw_pdf_view_oc_off(
            doc->document,
            qw_pdf_resolve(doc->document,
                           qw_pdf_stream_dict_get(doc->document, stream,
                                                  "OC")),
            &items[count].visible);
        items[count].content = copy;
        items[count].content_size = buffer.size;
        qw_buffer_free(&buffer);
        items[count].matrix = (QwPdfViewMatrix){1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
        matrix = qw_pdf_resolve(
            doc->document, qw_pdf_stream_dict_get(doc->document, stream,
                                                  "Matrix"));
        if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
            matrix->value.array.count == 6u) {
            items[count].has_matrix = 1;
            items[count].matrix.a = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 0u), 1.0);
            items[count].matrix.b = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 1u), 0.0);
            items[count].matrix.c = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 2u), 0.0);
            items[count].matrix.d = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 3u), 1.0);
            items[count].matrix.e = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 4u), 0.0);
            items[count].matrix.f = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, matrix, 5u), 0.0);
        }
        {
            QwPdfObj *group = qw_pdf_resolve(
                doc->document,
                qw_pdf_stream_dict_get(doc->document, stream, "Group"));
            if (group != NULL && group->kind == QW_PDF_DICT) {
                const char *group_subtype = qw_pdf_obj_name(
                    doc->document,
                    qw_pdf_dict_get(doc->document, group, "S"));
                if (group_subtype != NULL &&
                    strcmp(group_subtype, "Transparency") == 0) {
                    items[count].has_group = 1;
                    {
                        QwPdfObj *flag = qw_pdf_resolve(
                            doc->document,
                            qw_pdf_dict_get(doc->document, group, "I"));
                        items[count].group_isolated =
                            flag != NULL && flag->kind == QW_PDF_BOOL &&
                                    flag->value.boolean
                                ? 1
                                : 0;
                        flag = qw_pdf_resolve(
                            doc->document,
                            qw_pdf_dict_get(doc->document, group, "K"));
                        items[count].group_knockout =
                            flag != NULL && flag->kind == QW_PDF_BOOL &&
                                    flag->value.boolean
                                ? 1
                                : 0;
                    }
                }
            }
        }
        bbox = qw_pdf_resolve(doc->document,
                              qw_pdf_stream_dict_get(doc->document, stream,
                                                     "BBox"));
        if (bbox != NULL && bbox->kind == QW_PDF_ARRAY &&
            bbox->value.array.count == 4u) {
            items[count].bbox.x0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, bbox, 0u), 0.0);
            items[count].bbox.y0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, bbox, 1u), 0.0);
            items[count].bbox.x1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, bbox, 2u), 0.0);
            items[count].bbox.y1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, bbox, 3u), 0.0);
        }
        if (items[count].name == NULL) {
            qw_pdf_view_page_forms_free(out_forms);
            free(items);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        ++count;
    }
    out_forms->items = items;
    out_forms->count = count;
    out_forms->owner = (QwPdfViewDoc *)doc;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_forms_free(QwPdfViewPageForms *forms) {
    size_t i;

    if (forms == NULL) {
        return;
    }
    for (i = 0u; i < forms->count; ++i) {
        free((void *)forms->items[i].name);
    }
    free(forms->items);
    memset(forms, 0, sizeof(*forms));
}

QwStatus qw_pdf_view_scope_alloc(QwPdfViewDoc *doc,
                                        const QwPdfViewScope *parent,
                                        QwPdfObj *resources,
                                        QwPdfViewScope **out_scope) {
    QwPdfViewScope *scope;

    if (doc == NULL || out_scope == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_scope = NULL;
    if (parent != NULL && parent->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (parent != NULL && parent->depth >= 32u) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    scope = (QwPdfViewScope *)calloc(1u, sizeof(*scope));
    if (scope == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    scope->doc = doc;
    scope->resources = resources;
    scope->parent = parent;
    scope->depth = parent != NULL ? parent->depth + 1u : 0u;
    *out_scope = scope;
    return QW_STATUS_OK;
}

QwPdfObj *qw_pdf_view_scope_dict(QwPdfDocument *document,
                                        const QwPdfPage *page,
                                        const QwPdfViewScope *scope) {
    (void)document;
    (void)page;
    return scope != NULL ? scope->resources : NULL;
}

QwStatus qw_pdf_view_scope_page(const QwPdfViewDoc *doc, size_t index,
                                QwPdfViewScope **out_scope) {
    const QwPdfPage *page;

    if (doc == NULL || doc->document == NULL || out_scope == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_view_scope_alloc(
        (QwPdfViewDoc *)doc, NULL,
        qw_pdf_resolve(doc->document, page->resources), out_scope);
}

QwStatus qw_pdf_view_scope_form(const QwPdfViewDoc *doc, size_t index,
                                const QwPdfViewScope *parent,
                                const char *form_name,
                                QwPdfViewScope **out_scope) {
    const QwPdfPage *page;
    QwPdfObj *resources;
    QwPdfObj *xobjects;
    size_t i;

    if (doc == NULL || doc->document == NULL || out_scope == NULL ||
        form_name == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = qw_pdf_view_scope_dict(doc->document, page, parent);
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    xobjects = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, resources,
                                              "XObject"));
    if (xobjects == NULL || xobjects->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        QwPdfObj *stream;
        const char *subtype;
        QwPdfObj *form_resources;
        if (strcmp(xobjects->value.dict.entries[i].key, form_name) != 0) {
            continue;
        }
        stream = qw_pdf_resolve(doc->document,
                                xobjects->value.dict.entries[i].value);
        if (stream == NULL || stream->kind != QW_PDF_STREAM) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        subtype = qw_pdf_obj_name(
            doc->document, qw_pdf_stream_dict_get(doc->document, stream,
                                                  "Subtype"));
        if (subtype == NULL || strcmp(subtype, "Form") != 0) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        form_resources = qw_pdf_resolve(
            doc->document, qw_pdf_stream_dict_get(doc->document, stream,
                                                  "Resources"));
        if (form_resources == NULL || form_resources->kind != QW_PDF_DICT) {
            form_resources = resources;
        }
        return qw_pdf_view_scope_alloc((QwPdfViewDoc *)doc, parent,
                                       form_resources, out_scope);
    }
    return QW_STATUS_ERR_UNSUPPORTED;
}

QwStatus qw_pdf_view_scope_annotation(const QwPdfViewDoc *doc, size_t index,
                                      const QwPdfViewScope *parent,
                                      size_t annotation_index,
                                      QwPdfViewScope **out_scope) {
    const QwPdfPage *page;
    QwPdfObj *annots;
    QwPdfObj *annotation;
    QwPdfObj *appearance;
    QwPdfObj *resources;
    QwPdfObj *parent_resources;

    if (doc == NULL || doc->document == NULL || out_scope == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    annots = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, page->dict,
                                            "Annots"));
    if (annots == NULL || annots->kind != QW_PDF_ARRAY ||
        annotation_index >= annots->value.array.count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    annotation = qw_pdf_resolve(
        doc->document,
        qw_pdf_array_get(doc->document, annots, annotation_index));
    if (annotation == NULL || annotation->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    appearance = qw_pdf_view_annotation_appearance(doc->document, annotation);
    if (appearance == NULL || appearance->kind != QW_PDF_STREAM) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    parent_resources =
        qw_pdf_view_scope_dict(doc->document, page, parent);
    resources = qw_pdf_resolve(
        doc->document, qw_pdf_stream_dict_get(doc->document, appearance,
                                              "Resources"));
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        resources = parent_resources;
    }
    return qw_pdf_view_scope_alloc((QwPdfViewDoc *)doc, parent, resources,
                                   out_scope);
}

void qw_pdf_view_scope_free(QwPdfViewScope *scope) {
    free(scope);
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
