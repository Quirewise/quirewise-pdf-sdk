/*
 * PDF view page content: decoded page bytes, Form XObjects, character quads,
 * resource scopes and ExtGState resources. Annotations and optional content
 * live in pdf_view_annotations.c / pdf_view_oc.c.
 *
 * Snapshots are charged to the owning handle and released by their matching
 * free function; scopes stay valid until qw_pdf_view_scope_free().
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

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

static QwStatus qw_pdf_view_page_forms_purpose(const QwPdfViewDoc *doc,
                                               size_t index,
                                               QwPdfPurpose purpose,
                                               int legacy_oc,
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
        if (legacy_oc) {
            qw_pdf_view_oc_off(
                doc->document,
                qw_pdf_resolve(doc->document,
                               qw_pdf_stream_dict_get(doc->document, stream,
                                                      "OC")),
                &items[count].visible);
        } else {
            qw_pdf_view_oc_off_for_purpose(
                doc->document,
                qw_pdf_resolve(doc->document,
                               qw_pdf_stream_dict_get(doc->document, stream,
                                                      "OC")),
                purpose, &items[count].visible);
        }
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

QwStatus qw_pdf_view_page_forms(const QwPdfViewDoc *doc, size_t index,
                                QwPdfViewPageForms *out_forms) {
    return qw_pdf_view_page_forms_purpose(doc, index, QW_PDF_PURPOSE_VIEW,
                                          1, out_forms);
}

QwStatus qw_pdf_view_page_forms_for_purpose(const QwPdfViewDoc *doc,
                                            size_t index, QwPdfPurpose purpose,
                                            QwPdfViewPageForms *out_forms) {
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_view_page_forms_purpose(doc, index, purpose, 0, out_forms);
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

QwStatus qw_pdf_view_page_char_quads(const QwPdfViewDoc *doc,
                                     size_t page_index,
                                     QwPdfViewCharQuad **out_quads,
                                     size_t *out_count) {
    QwPdfViewPageText text;
    QwPdfViewCharQuad *quads = NULL;
    size_t count = 0u;
    size_t capacity = 0u;
    size_t i;
    QwStatus status;

    if (doc == NULL || out_quads == NULL || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_quads = NULL;
    *out_count = 0u;
    memset(&text, 0, sizeof(text));
    status = qw_pdf_view_page_text((QwPdfViewDoc *)doc, page_index, &text);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0u; i < text.run_count; ++i) {
        const QwPdfViewRun *run = &text.runs[i];
        const uint8_t *bytes = (const uint8_t *)run->text;
        size_t length = run->text != NULL ? strlen(run->text) : 0u;
        double pen_x;
        double pen_y;
        size_t pos = 0u;
        if (run->text == NULL || run->is_image || run->font_name == NULL ||
            run->font_size <= 0.0) {
            continue;
        }
        pen_x = run->origin_x != 0.0 || run->origin_y != 0.0
                    ? run->origin_x
                    : run->bbox.x0;
        pen_y = run->origin_y;
        while (pos < length) {
            size_t next = pos + 1u;
            double advance = 0.0;
            uint32_t code = 0u;
            if ((bytes[pos] & 0x80u) == 0u) {
                code = bytes[pos];
                next = pos + 1u;
            } else if ((bytes[pos] & 0xE0u) == 0xC0u && pos + 1u < length) {
                code = ((uint32_t)(bytes[pos] & 0x1Fu) << 6) |
                       (bytes[pos + 1u] & 0x3Fu);
                next = pos + 2u;
            } else if ((bytes[pos] & 0xF0u) == 0xE0u && pos + 2u < length) {
                code = ((uint32_t)(bytes[pos] & 0x0Fu) << 12) |
                       ((uint32_t)(bytes[pos + 1u] & 0x3Fu) << 6) |
                       (bytes[pos + 2u] & 0x3Fu);
                next = pos + 3u;
            } else {
                code = bytes[pos];
                next = pos + 1u;
            }
            if (qw_pdf_view_text_width(doc, page_index, run->font_name,
                                       run->font_size, bytes + pos,
                                       next - pos, &advance) != QW_STATUS_OK ||
                advance <= 0.0) {
                advance = run->bbox.x1 - run->bbox.x0;
            }
            if (capacity == count) {
                size_t grown = capacity == 0u ? 32u : capacity * 2u;
                QwPdfViewCharQuad *next_quads =
                    (QwPdfViewCharQuad *)realloc(quads,
                                                 grown * sizeof(*quads));
                if (next_quads == NULL) {
                    free(quads);
                    qw_pdf_view_page_text_free(&text);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                quads = next_quads;
                capacity = grown;
            }
            {
                double dir_x = run->tm_a;
                double dir_y = run->tm_b;
                double up_x = run->tm_c;
                double up_y = run->tm_d;
                double dir_len = sqrt(dir_x * dir_x + dir_y * dir_y);
                double up_len = sqrt(up_x * up_x + up_y * up_y);
                double height = run->font_size * 0.8;

                if (dir_len <= 0.0) {
                    dir_x = 1.0;
                    dir_y = 0.0;
                    dir_len = 1.0;
                }
                if (up_len <= 0.0) {
                    up_x = 0.0;
                    up_y = 1.0;
                    up_len = 1.0;
                }
                dir_x /= dir_len;
                dir_y /= dir_len;
                up_x /= up_len;
                up_y /= up_len;
                quads[count].corners[0].x = pen_x;
                quads[count].corners[0].y = pen_y;
                quads[count].corners[1].x = pen_x + dir_x * advance;
                quads[count].corners[1].y = pen_y + dir_y * advance;
                quads[count].corners[2].x =
                    quads[count].corners[1].x + up_x * height;
                quads[count].corners[2].y =
                    quads[count].corners[1].y + up_y * height;
                quads[count].corners[3].x =
                    quads[count].corners[0].x + up_x * height;
                quads[count].corners[3].y =
                    quads[count].corners[0].y + up_y * height;
            }
            {
                int c;
                quads[count].bbox.x0 = quads[count].corners[0].x;
                quads[count].bbox.x1 = quads[count].corners[0].x;
                quads[count].bbox.y0 = quads[count].corners[0].y;
                quads[count].bbox.y1 = quads[count].corners[0].y;
                for (c = 0; c < 4; ++c) {
                    if (quads[count].corners[c].x < quads[count].bbox.x0)
                        quads[count].bbox.x0 = quads[count].corners[c].x;
                    if (quads[count].corners[c].x > quads[count].bbox.x1)
                        quads[count].bbox.x1 = quads[count].corners[c].x;
                    if (quads[count].corners[c].y < quads[count].bbox.y0)
                        quads[count].bbox.y0 = quads[count].corners[c].y;
                    if (quads[count].corners[c].y > quads[count].bbox.y1)
                        quads[count].bbox.y1 = quads[count].corners[c].y;
                }
            }
            quads[count].line_id = run->line_id;
            quads[count].code = code;
            {
                double step_x = run->tm_a;
                double step_y = run->tm_b;
                double step_len = sqrt(step_x * step_x + step_y * step_y);
                if (step_len <= 0.0) {
                    step_x = 1.0;
                    step_y = 0.0;
                    step_len = 1.0;
                }
                pen_x += step_x / step_len * advance;
                pen_y += step_y / step_len * advance;
            }
            ++count;
            pos = next;
        }
    }
    if (count == 0u) {
        /* Fallback: visually placed text-layer runs carry no source codes. */
        for (i = 0u; i < text.run_count; ++i) {
            if (text.runs[i].text != NULL) {
                continue;
            }
            if (capacity == count) {
                size_t grown = capacity == 0u ? 8u : capacity * 2u;
                QwPdfViewCharQuad *next_quads =
                    (QwPdfViewCharQuad *)realloc(quads,
                                                 grown * sizeof(*quads));
                if (next_quads == NULL) {
                    free(quads);
                    qw_pdf_view_page_text_free(&text);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                quads = next_quads;
                capacity = grown;
            }
            quads[count].bbox = text.runs[i].bbox;
            quads[count].line_id = text.runs[i].line_id;
            quads[count].code = 0u;
            ++count;
        }
    }
    *out_quads = quads;
    *out_count = count;
    qw_pdf_view_page_text_free(&text);
    return QW_STATUS_OK;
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

QwStatus qw_pdf_view_extgstate_in_scope(const QwPdfViewDoc *doc,
                                        const QwPdfViewScope *scope,
                                        const char *name,
                                        QwPdfViewExtGState *out_state) {
    QwPdfObj *resources;
    QwPdfObj *states;
    QwPdfObj *state = NULL;
    size_t i;

    if (doc == NULL || doc->document == NULL || scope == NULL ||
        name == NULL || out_state == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = scope->resources;
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    states = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, resources,
                                            "ExtGState"));
    if (states == NULL || states->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < states->value.dict.count; ++i) {
        if (strcmp(states->value.dict.entries[i].key, name) == 0) {
            state = qw_pdf_resolve(doc->document,
                                   states->value.dict.entries[i].value);
            break;
        }
    }
    if (state == NULL || state->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(out_state, 0, sizeof(*out_state));
    out_state->struct_size = sizeof(*out_state);
    out_state->fill_alpha = qw_pdf_obj_number(
        doc->document, qw_pdf_dict_get(doc->document, state, "ca"), 1.0);
    out_state->stroke_alpha = qw_pdf_obj_number(
        doc->document, qw_pdf_dict_get(doc->document, state, "CA"), 1.0);
    if (out_state->fill_alpha < 0.0) out_state->fill_alpha = 0.0;
    if (out_state->fill_alpha > 1.0) out_state->fill_alpha = 1.0;
    if (out_state->stroke_alpha < 0.0) out_state->stroke_alpha = 0.0;
    if (out_state->stroke_alpha > 1.0) out_state->stroke_alpha = 1.0;
    {
        const char *blend = qw_pdf_obj_name(
            doc->document, qw_pdf_dict_get(doc->document, state, "BM"));
        if (blend == NULL) {
            blend = "Normal";
        }
        {
            size_t length = strlen(blend);
            if (length >= sizeof(out_state->blend_mode)) {
                length = sizeof(out_state->blend_mode) - 1u;
            }
            memcpy(out_state->blend_mode, blend, length);
            out_state->blend_mode[length] = '\0';
        }
    }
    out_state->has_soft_mask =
        qw_pdf_dict_get(doc->document, state, "SMask") != NULL;
    return QW_STATUS_OK;
}
