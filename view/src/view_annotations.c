#include "view_private.h"

QwPdfObj *qw_pdf_view_annotation_appearance(QwPdfDocument *document,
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
            return qw_pdf_resolve(
                document, normal->value.dict.entries[0].value);
        }
    }
    return NULL;
}

QwStatus qw_pdf_view_page_annotations(const QwPdfViewDoc *doc, size_t index,
                                      QwPdfViewPageAnnotations *out_annotations) {
    const QwPdfPage *page;
    QwPdfObj *annots;
    QwPdfViewAnnotation *items = NULL;
    size_t count = 0u;
    size_t i;

    if (doc == NULL || out_annotations == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_annotations, 0, sizeof(*out_annotations));
    out_annotations->struct_size = sizeof(*out_annotations);
    annots = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, page->dict,
                                            "Annots"));
    if (annots == NULL || annots->kind != QW_PDF_ARRAY ||
        annots->value.array.count == 0u) {
        return QW_STATUS_OK;
    }
    items = (QwPdfViewAnnotation *)calloc(annots->value.array.count,
                                          sizeof(QwPdfViewAnnotation));
    if (items == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < annots->value.array.count; ++i) {
        QwPdfObj *annotation = qw_pdf_resolve(
            doc->document, qw_pdf_array_get(doc->document, annots, i));
        QwPdfObj *rect;
        QwPdfObj *appearance;
        QwPdfViewAnnotation *item = &items[count];

        if (annotation == NULL || annotation->kind != QW_PDF_DICT) {
            continue;
        }
        memset(item, 0, sizeof(*item));
        qw_pdf_view_oc_off(
            doc->document,
            qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, annotation, "OC")),
            &item->visible);
        item->subtype = qw_pdf_view_strdup(qw_pdf_obj_name(
            doc->document, qw_pdf_dict_get(doc->document, annotation,
                                           "Subtype")));
        rect = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, annotation,
                                              "Rect"));
        if (rect != NULL && rect->kind == QW_PDF_ARRAY &&
            rect->value.array.count == 4u) {
            item->rect.x0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 0u), 0.0);
            item->rect.y0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 1u), 0.0);
            item->rect.x1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 2u), 0.0);
            item->rect.y1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 3u), 0.0);
        }
        appearance = qw_pdf_view_annotation_appearance(doc->document,
                                                       annotation);
        if (appearance != NULL && appearance->kind == QW_PDF_STREAM) {
            QwBuffer buffer;
            QwError error;
            uint8_t *copy;
            QwPdfObj *bbox;
            QwPdfObj *matrix;

            qw_error_clear(&error);
            qw_buffer_init(&buffer);
            if (qw_pdf_stream_decode(doc->document, appearance, &buffer,
                                     &error) == QW_STATUS_OK) {
                copy = (uint8_t *)qw_arena_alloc(
                    doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
                if (copy == NULL) {
                    qw_buffer_free(&buffer);
                    qw_pdf_view_page_annotations_free(out_annotations);
                    free(items);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                if (buffer.size > 0u) {
                    memcpy(copy, buffer.data, buffer.size);
                }
                item->has_appearance = 1;
                item->appearance = copy;
                item->appearance_size = buffer.size;
                bbox = qw_pdf_resolve(
                    doc->document, qw_pdf_stream_dict_get(
                                       doc->document, appearance, "BBox"));
                if (bbox != NULL && bbox->kind == QW_PDF_ARRAY &&
                    bbox->value.array.count == 4u) {
                    item->appearance_bbox.x0 = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, bbox, 0u), 0.0);
                    item->appearance_bbox.y0 = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, bbox, 1u), 0.0);
                    item->appearance_bbox.x1 = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, bbox, 2u), 0.0);
                    item->appearance_bbox.y1 = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, bbox, 3u), 0.0);
                }
                matrix = qw_pdf_resolve(
                    doc->document, qw_pdf_stream_dict_get(
                                       doc->document, appearance, "Matrix"));
                if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
                    matrix->value.array.count == 6u) {
                    item->has_matrix = 1;
                    item->matrix.a = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 0u), 1.0);
                    item->matrix.b = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 1u), 0.0);
                    item->matrix.c = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 2u), 0.0);
                    item->matrix.d = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 3u), 1.0);
                    item->matrix.e = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 4u), 0.0);
                    item->matrix.f = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, 5u), 0.0);
                }
            }
            qw_buffer_free(&buffer);
        }
        ++count;
    }
    out_annotations->items = items;
    out_annotations->count = count;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_annotations_free(
    QwPdfViewPageAnnotations *annotations) {
    size_t i;

    if (annotations == NULL) {
        return;
    }
    for (i = 0u; i < annotations->count; ++i) {
        free((void *)annotations->items[i].subtype);
    }
    free(annotations->items);
    memset(annotations, 0, sizeof(*annotations));
}

QwStatus qw_pdf_view_soft_mask_in_scope(const QwPdfViewDoc *doc,
                                         const QwPdfViewScope *scope,
                                         const char *extgstate_name,
                                         QwPdfViewSoftMask *out_mask) {
    QwPdfObj *states;
    QwPdfObj *state = NULL;
    QwPdfObj *mask;
    QwPdfObj *stream;
    QwPdfObj *form_resources;
    QwBuffer buffer;
    QwError error;
    QwStatus status;
    size_t i;
    const char *subtype;
    states = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, scope->resources,
                                            "ExtGState"));
    if (states == NULL || states->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < states->value.dict.count; ++i) {
        if (strcmp(states->value.dict.entries[i].key, extgstate_name) == 0) {
            state = qw_pdf_resolve(doc->document,
                                   states->value.dict.entries[i].value);
            break;
        }
    }
    if (state == NULL || state->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    mask = qw_pdf_resolve(doc->document,
                          qw_pdf_dict_get(doc->document, state, "SMask"));
    if (mask == NULL || mask->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    stream = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, mask, "G"));
    if (stream == NULL || stream->kind != QW_PDF_STREAM) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    status = qw_pdf_stream_decode(doc->document, stream, &buffer, &error);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return status;
    }
    form_resources = qw_pdf_resolve(
        doc->document,
        qw_pdf_dict_get(doc->document, stream, "Resources"));
    {
        QwPdfViewScope *child = NULL;
        if (qw_pdf_view_scope_alloc((QwPdfViewDoc *)doc, scope->parent,
                                    form_resources != NULL
                                                           ? form_resources
                                                           : scope->resources,
                                    &child) != QW_STATUS_OK) {
            qw_buffer_free(&buffer);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        scope = child;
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
        memset(out_mask, 0, sizeof(*out_mask));
        out_mask->struct_size = sizeof(*out_mask);
        out_mask->content = copy;
        out_mask->size = buffer.size;
        out_mask->luminosity = 1;
        subtype = qw_pdf_obj_name(doc->document,
                                  qw_pdf_dict_get(doc->document, mask, "S"));
        if (subtype != NULL && strcmp(subtype, "Alpha") == 0) {
            out_mask->luminosity = 0;
        }
        {
            QwPdfObj *matrix = qw_pdf_resolve(
                doc->document,
                qw_pdf_dict_get(doc->document, stream, "Matrix"));
            if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
                matrix->value.array.count >= 6u) {
                size_t m;
                for (m = 0u; m < 6u; ++m) {
                    out_mask->matrix[m] = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, m), m == 0u || m == 3u ? 1.0 : 0.0);
                }
                out_mask->has_matrix = 1;
            }
        }
        out_mask->scope = (QwPdfViewScope *)scope;
    }
    qw_buffer_free(&buffer);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_soft_mask(const QwPdfViewDoc *doc, size_t page_index,
                               const char *extgstate_name,
                               QwPdfViewSoftMask *out_mask) {
    QwPdfViewScope *scope = NULL;
    QwStatus status;
    if (doc == NULL || doc->document == NULL || extgstate_name == NULL ||
        out_mask == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    status = qw_pdf_view_scope_page(doc, page_index, &scope);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_pdf_view_soft_mask_in_scope(doc, scope, extgstate_name,
                                            out_mask);
    qw_pdf_view_scope_free(scope);
    return status;
}
static int qw_pdf_view_obj_in_array(QwPdfDocument *document, QwPdfObj *array,
                                    QwPdfObj *target) {
    size_t i;
    if (array == NULL || array->kind != QW_PDF_ARRAY || target == NULL) {
        return 0;
    }
    for (i = 0u; i < array->value.array.count; ++i) {
        QwPdfObj *item = qw_pdf_resolve(
            document, qw_pdf_array_get(document, array, i));
        if (item == target) {
            return 1;
        }
    }
    return 0;
}

int qw_pdf_view_oc_off(QwPdfDocument *document, QwPdfObj *oc,
                              int *out_visible) {
    QwPdfObj *oc_properties;
    QwPdfObj *options;
    if (oc == NULL) {
        *out_visible = 1;
        return 1;
    }
    oc_properties = qw_pdf_resolve(
        document,
        qw_pdf_dict_get(document, document->root, "OCProperties"));
    options = oc_properties != NULL && oc_properties->kind == QW_PDF_DICT
                  ? qw_pdf_resolve(
                        document,
                        qw_pdf_dict_get(document, oc_properties, "D"))
                  : NULL;
    *out_visible = 1;
    if (options != NULL && options->kind == QW_PDF_DICT) {
        if (qw_pdf_view_obj_in_array(
                document,
                qw_pdf_resolve(document,
                               qw_pdf_dict_get(document, options, "OFF")),
                oc)) {
            *out_visible = 0;
        } else if (qw_pdf_view_obj_in_array(
                       document,
                       qw_pdf_resolve(document,
                                      qw_pdf_dict_get(document, options, "ON")),
                       oc)) {
            *out_visible = 1;
        }
    }
    return 1;
}

QwStatus qw_pdf_view_oc_visible_in_scope(const QwPdfViewDoc *doc,
                                         const QwPdfViewScope *scope,
                                         const char *property_name,
                                         int *out_visible) {
    QwPdfObj *properties;
    QwPdfObj *oc = NULL;
    QwPdfObj *oc_properties;
    QwPdfObj *default_config;
    size_t i;

    if (doc == NULL || scope == NULL || property_name == NULL ||
        out_visible == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_visible = 1;
    properties = qw_pdf_resolve(
        doc->document,
        qw_pdf_dict_get(doc->document, scope->resources, "Properties"));
    if (properties == NULL || properties->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    for (i = 0u; i < properties->value.dict.count; ++i) {
        if (strcmp(properties->value.dict.entries[i].key, property_name) == 0) {
            oc = qw_pdf_resolve(doc->document,
                                properties->value.dict.entries[i].value);
            break;
        }
    }
    if (oc == NULL) {
        return QW_STATUS_OK;
    }
    if (oc->kind == QW_PDF_DICT) {
        QwPdfObj *members = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, oc, "OCGs"));
        if (members != NULL && members->kind == QW_PDF_ARRAY) {
            /* OC MD: visible if any member is visible (default /Any). */
            int any_visible = 0;
            size_t m;
            for (m = 0u; m < members->value.array.count; ++m) {
                QwPdfObj *member = qw_pdf_resolve(
                    doc->document, qw_pdf_array_get(doc->document, members, m));
                int hidden = 0;
                oc_properties = qw_pdf_resolve(
                    doc->document,
                    qw_pdf_dict_get(doc->document, doc->document->root,
                                    "OCProperties"));
                default_config =
                    oc_properties != NULL
                        ? qw_pdf_resolve(
                              doc->document,
                              qw_pdf_dict_get(doc->document, oc_properties, "D"))
                        : NULL;
                if (default_config != NULL &&
                    default_config->kind == QW_PDF_DICT &&
                    qw_pdf_view_obj_in_array(
                        doc->document,
                        qw_pdf_resolve(doc->document,
                                       qw_pdf_dict_get(doc->document,
                                                       default_config, "OFF")),
                        member)) {
                    hidden = 1;
                }
                if (!hidden) {
                    any_visible = 1;
                }
            }
            *out_visible = any_visible;
            return QW_STATUS_OK;
        }
    }
    oc_properties = qw_pdf_resolve(
        doc->document,
        qw_pdf_dict_get(doc->document, doc->document->root, "OCProperties"));
    default_config = oc_properties != NULL && oc_properties->kind == QW_PDF_DICT
                         ? qw_pdf_resolve(
                               doc->document,
                               qw_pdf_dict_get(doc->document, oc_properties, "D"))
                         : NULL;
    if (default_config != NULL && default_config->kind == QW_PDF_DICT) {
        if (qw_pdf_view_obj_in_array(
                doc->document,
                qw_pdf_resolve(doc->document,
                               qw_pdf_dict_get(doc->document, default_config,
                                               "OFF")),
                oc)) {
            *out_visible = 0;
        } else if (qw_pdf_view_obj_in_array(
                       doc->document,
                       qw_pdf_resolve(doc->document,
                                      qw_pdf_dict_get(doc->document,
                                                      default_config, "ON")),
                       oc)) {
            *out_visible = 1;
        }
    }
    return QW_STATUS_OK;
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
