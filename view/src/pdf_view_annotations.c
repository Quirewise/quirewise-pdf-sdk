/*
 * Annotation snapshots: the historical qw_pdf_view_page_annotations() and the
 * purpose-aware QwPdfViewPageAnnotationInfo view used by U03's screen/print
 * matrix. Kept out of pdf_view.c so the handle unit does not grow.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_view_internal.h"

#include <stdlib.h>
#include <string.h>

static QwPdfObj *qw_pdf_view_annotation_appearance_state(
    QwPdfDocument *document, QwPdfObj *annotation, const char **out_state) {
    QwPdfObj *ap = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, annotation, "AP"));
    QwPdfObj *normal;
    if (out_state != NULL) {
        *out_state = NULL;
    }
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
                    if (out_state != NULL) {
                        *out_state = normal->value.dict.entries[i].key;
                    }
                    return qw_pdf_resolve(
                        document, normal->value.dict.entries[i].value);
                }
            }
        }
        /* No matching /AS: the Off state is the deterministic fallback for a
         * widget state dictionary. Then take the first entry. */
        {
            size_t i;
            for (i = 0u; i < normal->value.dict.count; ++i) {
                if (strcmp(normal->value.dict.entries[i].key, "Off") == 0) {
                    if (out_state != NULL) {
                        *out_state = normal->value.dict.entries[i].key;
                    }
                    return qw_pdf_resolve(
                        document, normal->value.dict.entries[i].value);
                }
            }
        }
        if (normal->value.dict.count > 0u) {
            if (out_state != NULL) {
                *out_state = normal->value.dict.entries[0].key;
            }
            return qw_pdf_resolve(
                document, normal->value.dict.entries[0].value);
        }
    }
    return NULL;
}

QwPdfObj *qw_pdf_view_annotation_appearance(QwPdfDocument *document,
                                                   QwPdfObj *annotation) {
    return qw_pdf_view_annotation_appearance_state(document, annotation, NULL);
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

static const char *qw_pdf_view_annotation_field_type(
    QwPdfDocument *document, QwPdfObj *annotation, int depth) {
    const char *field_type;

    if (annotation == NULL || annotation->kind != QW_PDF_DICT || depth > 8) {
        return NULL;
    }
    field_type = qw_pdf_obj_name(
        document, qw_pdf_dict_get(document, annotation, "FT"));
    if (field_type != NULL) {
        return field_type;
    }
    return qw_pdf_view_annotation_field_type(
        document,
        qw_pdf_resolve(document,
                       qw_pdf_dict_get(document, annotation, "Parent")),
        depth + 1);
}

static int qw_pdf_view_needs_appearances(QwPdfDocument *document) {
    QwPdfObj *acro_form;
    QwPdfObj *flag;

    acro_form = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, document->root, "AcroForm"));
    if (acro_form == NULL || acro_form->kind != QW_PDF_DICT) {
        return 0;
    }
    flag = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, acro_form, "NeedAppearances"));
    return flag != NULL && flag->kind == QW_PDF_BOOL && flag->value.boolean;
}

static void qw_pdf_view_annotation_info_clear_one(
    QwPdfViewAnnotationInfo *item) {
    free((void *)item->subtype);
    free((void *)item->field_type);
    free((void *)item->appearance_state);
    memset(item, 0, sizeof(*item));
}

static void qw_pdf_view_annotation_info_free_items(
    QwPdfViewAnnotationInfo *items, size_t count) {
    size_t i;
    if (items == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        qw_pdf_view_annotation_info_clear_one(&items[i]);
    }
    free(items);
}

static int qw_pdf_view_parse_annotation_info(
    QwPdfViewDoc *doc, QwPdfObj *annotation, size_t raw_index,
    QwPdfPurpose purpose, QwPdfViewAnnotationInfo *item) {
    QwPdfDocument *document = doc->document;
    QwPdfObj *rect;
    QwPdfObj *appearance;
    QwPdfObj *flags_object;
    const char *subtype;
    const char *state = NULL;
    const char *field_type;
    double flags;

    memset(item, 0, sizeof(*item));
    item->annotation_index = raw_index;
    qw_pdf_view_oc_off_for_purpose(
        document,
        qw_pdf_resolve(document, qw_pdf_dict_get(document, annotation, "OC")),
        purpose, &item->oc_visible);
    subtype = qw_pdf_obj_name(
        document, qw_pdf_dict_get(document, annotation, "Subtype"));
    item->is_widget = subtype != NULL && strcmp(subtype, "Widget") == 0;
    item->subtype = qw_pdf_view_strdup(subtype);
    if (subtype != NULL && item->subtype == NULL) {
        return 0;
    }
    rect = qw_pdf_resolve(document,
                          qw_pdf_dict_get(document, annotation, "Rect"));
    if (rect != NULL && rect->kind == QW_PDF_ARRAY &&
        rect->value.array.count == 4u) {
        item->rect.x0 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, rect, 0u), 0.0);
        item->rect.y0 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, rect, 1u), 0.0);
        item->rect.x1 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, rect, 2u), 0.0);
        item->rect.y1 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, rect, 3u), 0.0);
    }
    flags_object = qw_pdf_resolve(document,
                                  qw_pdf_dict_get(document, annotation, "F"));
    flags = flags_object != NULL && flags_object->kind == QW_PDF_INT
                ? (double)flags_object->value.integer
                : qw_pdf_obj_number(document, flags_object, 0.0);
    if (flags < 0.0) {
        flags = 0.0;
    }
    item->flags = (uint32_t)flags;
    item->hidden = (item->flags & 2u) != 0u;
    item->printable = (item->flags & 4u) != 0u;
    item->no_view = (item->flags & 32u) != 0u;
    if (purpose == QW_PDF_PURPOSE_PRINT) {
        item->paint = item->oc_visible && !item->hidden && item->printable;
    } else {
        item->paint = item->oc_visible && !item->hidden && !item->no_view;
    }
    appearance = qw_pdf_view_annotation_appearance_state(document, annotation,
                                                         &state);
    if (appearance != NULL && appearance->kind == QW_PDF_STREAM) {
        QwBuffer buffer;
        QwError error;
        uint8_t *copy;
        QwPdfObj *bbox;
        QwPdfObj *matrix;

        qw_error_clear(&error);
        qw_buffer_init(&buffer);
        if (qw_pdf_stream_decode(document, appearance, &buffer, &error) ==
            QW_STATUS_OK) {
            copy = (uint8_t *)qw_arena_alloc(
                doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
            if (copy == NULL) {
                qw_buffer_free(&buffer);
                qw_pdf_view_annotation_info_clear_one(item);
                return 0;
            }
            if (buffer.size > 0u) {
                memcpy(copy, buffer.data, buffer.size);
            }
            item->has_appearance = 1;
            item->appearance = copy;
            item->appearance_size = buffer.size;
            bbox = qw_pdf_resolve(
                document,
                qw_pdf_stream_dict_get(document, appearance, "BBox"));
            if (bbox != NULL && bbox->kind == QW_PDF_ARRAY &&
                bbox->value.array.count == 4u) {
                item->appearance_bbox.x0 = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, bbox, 0u), 0.0);
                item->appearance_bbox.y0 = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, bbox, 1u), 0.0);
                item->appearance_bbox.x1 = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, bbox, 2u), 0.0);
                item->appearance_bbox.y1 = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, bbox, 3u), 0.0);
            }
            matrix = qw_pdf_resolve(
                document,
                qw_pdf_stream_dict_get(document, appearance, "Matrix"));
            if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
                matrix->value.array.count == 6u) {
                item->has_matrix = 1;
                item->matrix.a = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 0u), 1.0);
                item->matrix.b = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 1u), 0.0);
                item->matrix.c = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 2u), 0.0);
                item->matrix.d = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 3u), 1.0);
                item->matrix.e = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 4u), 0.0);
                item->matrix.f = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, matrix, 5u), 0.0);
            }
        }
        qw_buffer_free(&buffer);
    }
    if (state != NULL) {
        item->appearance_state = qw_pdf_view_strdup(state);
        if (item->appearance_state == NULL) {
            qw_pdf_view_annotation_info_clear_one(item);
            return 0;
        }
    }
    field_type = qw_pdf_view_annotation_field_type(document, annotation, 0);
    if (field_type != NULL) {
        item->field_type = qw_pdf_view_strdup(field_type);
        if (item->field_type == NULL) {
            qw_pdf_view_annotation_info_clear_one(item);
            return 0;
        }
    }
    item->missing_appearance = item->paint && !item->has_appearance;
    return 1;
}

QwStatus qw_pdf_view_page_annotations_for_purpose(
    const QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QwPdfViewPageAnnotationInfo *out_annotations) {
    const QwPdfPage *page;
    QwPdfObj *annots;
    QwPdfViewAnnotationInfo *items = NULL;
    size_t raw_count;
    size_t count = 0u;
    size_t missing = 0u;
    size_t missing_widgets = 0u;
    size_t i;

    if (doc == NULL || out_annotations == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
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
    out_annotations->needs_appearances =
        qw_pdf_view_needs_appearances(doc->document);
    annots = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, page->dict,
                                            "Annots"));
    if (annots == NULL || annots->kind != QW_PDF_ARRAY ||
        annots->value.array.count == 0u) {
        return QW_STATUS_OK;
    }
    raw_count = annots->value.array.count;
    items = (QwPdfViewAnnotationInfo *)calloc(raw_count, sizeof(*items));
    if (items == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < raw_count; ++i) {
        QwPdfObj *annotation = qw_pdf_resolve(
            doc->document, qw_pdf_array_get(doc->document, annots, i));
        if (annotation == NULL || annotation->kind != QW_PDF_DICT) {
            continue;
        }
        if (!qw_pdf_view_parse_annotation_info(
                (QwPdfViewDoc *)doc, annotation, i, purpose, &items[count])) {
            qw_pdf_view_annotation_info_free_items(items, count + 1u);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (items[count].missing_appearance) {
            ++missing;
            if (items[count].is_widget) {
                ++missing_widgets;
            }
        }
        ++count;
    }
    out_annotations->items = items;
    out_annotations->count = count;
    out_annotations->missing_appearance = missing;
    out_annotations->missing_widget_appearance = missing_widgets;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_annotation_info_free(
    QwPdfViewPageAnnotationInfo *annotations) {
    if (annotations == NULL) {
        return;
    }
    qw_pdf_view_annotation_info_free_items(annotations->items,
                                           annotations->count);
    memset(annotations, 0, sizeof(*annotations));
}
