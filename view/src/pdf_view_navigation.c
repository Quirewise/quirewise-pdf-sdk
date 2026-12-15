/*
 * PDF view navigation: outline trees, page links, page labels and catalog
 * viewer preferences.
 *
 * Destinations are resolved against the open document's page tree; returned
 * strings and arrays are malloc-owned by the snapshot.
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static int qw_pdf_view_page_index_of(QwPdfDocument *document,
                                     QwPdfObj *page_object) {
    long long number;
    size_t i;

    if (page_object == NULL) {
        return -1;
    }
    page_object = qw_pdf_resolve(document, page_object);
    if (page_object == NULL) {
        return -1;
    }
    number = page_object->object_number;
    if (number <= 0) {
        return -1;
    }
    for (i = 0u; i < document->page_count; ++i) {
        QwPdfObj *page = document->pages[i].dict;
        if (page != NULL && page->object_number == number) {
            return (int)i;
        }
    }
    return -1;
}

/* Resolves a destination: explicit array or named via the name tree. */
static QwPdfObj *qw_pdf_view_named_destination(QwPdfDocument *document,
                                               const char *name) {
    QwPdfObj *root = document->root;
    QwPdfObj *names;
    QwPdfObj *dests;
    size_t i;

    if (root == NULL || name == NULL) {
        return NULL;
    }
    names = qw_pdf_resolve(document,
                           qw_pdf_dict_get(document, root, "Names"));
    if (names != NULL && names->kind == QW_PDF_DICT) {
        dests = qw_pdf_resolve(document,
                               qw_pdf_dict_get(document, names, "Dests"));
        if (dests != NULL && dests->kind == QW_PDF_DICT) {
            QwPdfObj *pairs = qw_pdf_resolve(
                document, qw_pdf_dict_get(document, dests, "Names"));
            if (pairs != NULL && pairs->kind == QW_PDF_ARRAY) {
                dests = pairs;
            } else {
                for (i = 0u; i < dests->value.dict.count; ++i) {
                    if (strcmp(dests->value.dict.entries[i].key, name) == 0) {
                        return qw_pdf_resolve(
                            document, dests->value.dict.entries[i].value);
                    }
                }
            }
        }
        if (dests != NULL && dests->kind == QW_PDF_ARRAY) {
            size_t pair;
            for (pair = 0u; pair + 1u < dests->value.array.count; pair += 2u) {
                QwPdfObj *key = qw_pdf_resolve(
                    document, qw_pdf_array_get(document, dests, pair));
                const char *key_text = qw_pdf_string_text(document, key);
                if (key_text != NULL && strcmp(key_text, name) == 0) {
                    return qw_pdf_resolve(
                        document, qw_pdf_array_get(document, dests,
                                                   pair + 1u));
                }
            }
        }
    }
    dests = qw_pdf_resolve(document,
                           qw_pdf_dict_get(document, root, "Dests"));
    if (dests != NULL && dests->kind == QW_PDF_DICT) {
        for (i = 0u; i < dests->value.dict.count; ++i) {
            if (strcmp(dests->value.dict.entries[i].key, name) == 0) {
                return qw_pdf_resolve(document,
                                      dests->value.dict.entries[i].value);
            }
        }
    }
    return NULL;
}

static void qw_pdf_view_resolve_dest(QwPdfDocument *document, QwPdfObj *dest,
                                     int *has_destination, size_t *page_index,
                                     int *has_xy, double *x, double *y) {
    QwPdfObj *array;
    QwPdfObj *first;
    QwPdfObj *second;
    int index;

    *has_destination = 0;
    *has_xy = 0;
    if (dest == NULL) {
        return;
    }
    dest = qw_pdf_resolve(document, dest);
    if (dest == NULL) {
        return;
    }
    if (dest->kind == QW_PDF_STRING || dest->kind == QW_PDF_NAME) {
        dest = qw_pdf_view_named_destination(document,
                                             qw_pdf_string_text(document, dest));
        dest = qw_pdf_resolve(document, dest);
    }
    if (dest == NULL || dest->kind != QW_PDF_ARRAY ||
        dest->value.array.count == 0u) {
        return;
    }
    array = dest;
    first = qw_pdf_resolve(document,
                           qw_pdf_array_get(document, array, 0u));
    index = qw_pdf_view_page_index_of(document, first);
    if (index < 0) {
        return;
    }
    *has_destination = 1;
    *page_index = (size_t)index;
    second = qw_pdf_resolve(document,
                            qw_pdf_array_get(document, array, 1u));
    if (second != NULL && second->kind == QW_PDF_NAME) {
        const char *style = qw_pdf_obj_name(document, second);
        if (style != NULL && strcmp(style, "XYZ") == 0 &&
            array->value.array.count >= 4u) {
            *x = qw_pdf_obj_number(document,
                                   qw_pdf_array_get(document, array, 2u), 0.0);
            *y = qw_pdf_obj_number(document,
                                   qw_pdf_array_get(document, array, 3u), 0.0);
            *has_xy = 1;
        }
    }
}

static QwStatus qw_pdf_view_outline_level(QwPdfDocument *document,
                                          QwPdfObj *first, int depth,
                                          QwPdfViewOutlineItem **out_items,
                                          size_t *out_count);

static QwStatus qw_pdf_view_outline_one(QwPdfDocument *document,
                                        QwPdfObj *item, int depth,
                                        QwPdfViewOutlineItem *out) {
    QwPdfObj *title;
    QwPdfObj *dest;
    QwPdfObj *action;
    const char *text;

    memset(out, 0, sizeof(*out));
    title = qw_pdf_dict_get(document, item, "Title");
    text = qw_pdf_string_text(document, title);
    out->title = qw_pdf_view_strdup(text != NULL ? text : "");
    if (out->title == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    dest = qw_pdf_dict_get(document, item, "Dest");
    if (dest == NULL) {
        action = qw_pdf_resolve(document,
                                qw_pdf_dict_get(document, item, "A"));
        if (action != NULL && action->kind == QW_PDF_DICT) {
            dest = qw_pdf_dict_get(document, action, "D");
        }
    }
    qw_pdf_view_resolve_dest(document, dest, &out->has_destination,
                             &out->page_index, &out->has_xy, &out->x,
                             &out->y);
    out->open = qw_pdf_obj_int(document,
                               qw_pdf_dict_get(document, item, "Count"), 0) >= 0;
    {
        QwPdfObj *child = qw_pdf_resolve(document,
                                         qw_pdf_dict_get(document, item,
                                                         "First"));
        if (child != NULL && depth < 8) {
            if (qw_pdf_view_outline_level(document, child, depth + 1,
                                          &out->children,
                                          &out->child_count) != QW_STATUS_OK) {
                free(out->title);
                out->title = NULL;
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    return QW_STATUS_OK;
}

static QwStatus qw_pdf_view_outline_level(QwPdfDocument *document,
                                          QwPdfObj *first, int depth,
                                          QwPdfViewOutlineItem **out_items,
                                          size_t *out_count) {
    QwPdfObj *item = first;
    QwPdfViewOutlineItem *items = NULL;
    size_t count = 0u;
    size_t capacity = 0u;

    while (item != NULL && count < 512u) {
        QwPdfViewOutlineItem entry;
        item = qw_pdf_resolve(document, item);
        if (item == NULL || item->kind != QW_PDF_DICT) {
            break;
        }
        if (qw_pdf_view_outline_one(document, item, depth, &entry) !=
            QW_STATUS_OK) {
            qw_pdf_view_outline_free(items, count);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (count == capacity) {
            size_t next = capacity == 0u ? 8u : capacity * 2u;
            QwPdfViewOutlineItem *grown = (QwPdfViewOutlineItem *)realloc(
                items, next * sizeof(QwPdfViewOutlineItem));
            if (grown == NULL) {
                free(entry.title);
                qw_pdf_view_outline_free(items, count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            items = grown;
            capacity = next;
        }
        items[count++] = entry;
        item = qw_pdf_dict_get(document, item, "Next");
    }
    *out_items = items;
    *out_count = count;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_outline(const QwPdfViewDoc *doc,
                             QwPdfViewOutlineItem **out_items,
                             size_t *out_count) {
    QwPdfObj *root;
    QwPdfObj *outlines;
    QwPdfObj *first;

    if (doc == NULL || doc->document == NULL || out_items == NULL ||
        out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_items = NULL;
    *out_count = 0u;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    root = qw_pdf_resolve(doc->document, doc->document->root);
    if (root == NULL) {
        return QW_STATUS_OK;
    }
    outlines = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, root,
                                              "Outlines"));
    if (outlines == NULL || outlines->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    first = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, outlines, "First"));
    if (first == NULL) {
        return QW_STATUS_OK;
    }
    return qw_pdf_view_outline_level(doc->document, first, 0, out_items,
                                     out_count);
}

void qw_pdf_view_outline_free(QwPdfViewOutlineItem *items, size_t count) {
    size_t i;
    if (items == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        free(items[i].title);
        qw_pdf_view_outline_free(items[i].children, items[i].child_count);
    }
    free(items);
}

QwStatus qw_pdf_view_page_links(const QwPdfViewDoc *doc, size_t index,
                                QwPdfViewPageLinks *out_links) {
    const QwPdfPage *page;
    QwPdfObj *annots;
    QwPdfViewLink *items = NULL;
    size_t count = 0u;
    size_t capacity = 0u;
    size_t i;

    if (doc == NULL || doc->document == NULL || out_links == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_links, 0, sizeof(*out_links));
    out_links->struct_size = sizeof(*out_links);
    annots = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, page->dict,
                                            "Annots"));
    if (annots == NULL || annots->kind != QW_PDF_ARRAY) {
        return QW_STATUS_OK;
    }
    for (i = 0u; i < annots->value.array.count; ++i) {
        QwPdfObj *annotation = qw_pdf_resolve(
            doc->document, qw_pdf_array_get(doc->document, annots, i));
        QwPdfObj *rect;
        const char *subtype;
        QwPdfViewLink link;
        QwPdfObj *dest;
        QwPdfObj *action;
        QwPdfObj *uri;

        if (annotation == NULL || annotation->kind != QW_PDF_DICT) {
            continue;
        }
        subtype = qw_pdf_obj_name(
            doc->document, qw_pdf_dict_get(doc->document, annotation,
                                           "Subtype"));
        if (subtype == NULL || strcmp(subtype, "Link") != 0) {
            continue;
        }
        memset(&link, 0, sizeof(link));
        rect = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, annotation,
                                              "Rect"));
        if (rect != NULL && rect->kind == QW_PDF_ARRAY &&
            rect->value.array.count == 4u) {
            link.rect.x0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 0u), 0.0);
            link.rect.y0 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 1u), 0.0);
            link.rect.x1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 2u), 0.0);
            link.rect.y1 = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, rect, 3u), 0.0);
        }
        dest = qw_pdf_dict_get(doc->document, annotation, "Dest");
        action = qw_pdf_resolve(doc->document,
                                qw_pdf_dict_get(doc->document, annotation,
                                                "A"));
        if (action != NULL && action->kind == QW_PDF_DICT) {
            uri = qw_pdf_dict_get(doc->document, action, "URI");
            if (uri != NULL) {
                const char *text = qw_pdf_string_text(doc->document, uri);
                link.kind = 2;
                link.uri = qw_pdf_view_strdup(text != NULL ? text : "");
                if (link.uri == NULL) {
                    qw_pdf_view_page_links_free(out_links);
                    free(items);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
            } else if (dest == NULL) {
                dest = qw_pdf_dict_get(doc->document, action, "D");
            }
        }
        if (link.kind == 0) {
            int has_dest = 0;
            qw_pdf_view_resolve_dest(doc->document, dest, &has_dest,
                                     &link.page_index, &link.has_xy, &link.x,
                                     &link.y);
            if (has_dest) {
                link.kind = 1;
            }
        }
        if (count == capacity) {
            size_t next = capacity == 0u ? 4u : capacity * 2u;
            QwPdfViewLink *grown = (QwPdfViewLink *)realloc(
                items, next * sizeof(QwPdfViewLink));
            if (grown == NULL) {
                free(link.uri);
                qw_pdf_view_page_links_free(out_links);
                free(items);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            items = grown;
            capacity = next;
        }
        items[count++] = link;
    }
    out_links->items = items;
    out_links->count = count;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_links_free(QwPdfViewPageLinks *links) {
    size_t i;
    if (links == NULL) {
        return;
    }
    for (i = 0u; i < links->count; ++i) {
        free(links->items[i].uri);
    }
    free(links->items);
    memset(links, 0, sizeof(*links));
}

QwStatus qw_pdf_view_page_labels(const QwPdfViewDoc *doc,
                                 QwPdfViewPageLabel **out_items,
                                 size_t *out_count) {
    QwPdfObj *root;
    QwPdfObj *labels;
    QwPdfObj *nums;
    QwPdfViewPageLabel *items = NULL;
    size_t count = 0u;
    size_t i;

    if (doc == NULL || doc->document == NULL || out_items == NULL ||
        out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_items = NULL;
    *out_count = 0u;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    root = qw_pdf_resolve(doc->document, doc->document->root);
    if (root == NULL) {
        return QW_STATUS_OK;
    }
    labels = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, root,
                                            "PageLabels"));
    if (labels == NULL || labels->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    nums = qw_pdf_resolve(doc->document,
                          qw_pdf_dict_get(doc->document, labels, "Nums"));
    if (nums == NULL || nums->kind != QW_PDF_ARRAY) {
        return QW_STATUS_OK;
    }
    if (nums->value.array.count == 0u) {
        return QW_STATUS_OK;
    }
    items = (QwPdfViewPageLabel *)calloc(nums->value.array.count / 2u + 1u,
                                         sizeof(QwPdfViewPageLabel));
    if (items == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i + 1u < nums->value.array.count; i += 2u) {
        long long start = qw_pdf_obj_int(
            doc->document, qw_pdf_array_get(doc->document, nums, i), -1);
        QwPdfObj *definition = qw_pdf_resolve(
            doc->document, qw_pdf_array_get(doc->document, nums, i + 1u));
        QwPdfObj *style;
        QwPdfObj *prefix;
        const char *text;

        if (start < 0 || definition == NULL ||
            definition->kind != QW_PDF_DICT) {
            continue;
        }
        items[count].start_page = (size_t)start;
        style = qw_pdf_dict_get(doc->document, definition, "S");
        items[count].style = 0;
        if (style != NULL) {
            const char *name = qw_pdf_obj_name(doc->document, style);
            if (name != NULL) {
                if (strcmp(name, "R") == 0) items[count].style = 1;
                else if (strcmp(name, "r") == 0) items[count].style = 2;
                else if (strcmp(name, "A") == 0) items[count].style = 3;
                else if (strcmp(name, "a") == 0) items[count].style = 4;
            }
        }
        items[count].start_number = (int)qw_pdf_obj_int(
            doc->document, qw_pdf_dict_get(doc->document, definition, "St"),
            1);
        prefix = qw_pdf_dict_get(doc->document, definition, "P");
        text = qw_pdf_string_text(doc->document, prefix);
        items[count].prefix = qw_pdf_view_strdup(text != NULL ? text : "");
        if (items[count].prefix == NULL) {
            qw_pdf_view_page_labels_free(items, count);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        ++count;
    }
    if (count == 0u) {
        /* /Nums may contain only invalid entries. Do not hand back an empty
         * allocated array: a caller that checks count == 0 and skips the free
         * would otherwise leak it. */
        qw_pdf_view_page_labels_free(items, count);
        items = NULL;
    }
    *out_items = items;
    *out_count = count;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_labels_free(QwPdfViewPageLabel *items, size_t count) {
    size_t i;
    if (items == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        free(items[i].prefix);
    }
    free(items);
}

QwStatus qw_pdf_view_preferences(const QwPdfViewDoc *doc,
                                 QwPdfViewPreferences *out_prefs) {
    QwPdfObj *root;
    QwPdfObj *prefs;

    if (doc == NULL || doc->document == NULL || out_prefs == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    memset(out_prefs, 0, sizeof(*out_prefs));
    root = qw_pdf_resolve(doc->document, doc->document->root);
    if (root == NULL) {
        return QW_STATUS_OK;
    }
    prefs = qw_pdf_resolve(doc->document,
                           qw_pdf_dict_get(doc->document, root,
                                           "ViewerPreferences"));
    if (prefs == NULL || prefs->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    {
        QwPdfObj *value = qw_pdf_dict_get(doc->document, prefs, "HideToolbar");
        out_prefs->hide_toolbar = value != NULL && value->kind == QW_PDF_BOOL &&
                                  value->value.boolean != 0;
        value = qw_pdf_dict_get(doc->document, prefs, "HideMenubar");
        out_prefs->hide_menubar = value != NULL && value->kind == QW_PDF_BOOL &&
                                  value->value.boolean != 0;
        value = qw_pdf_dict_get(doc->document, prefs, "HideWindowUI");
        out_prefs->hide_window_ui = value != NULL &&
                                    value->kind == QW_PDF_BOOL &&
                                    value->value.boolean != 0;
        value = qw_pdf_dict_get(doc->document, prefs, "FitWindow");
        out_prefs->fit_window = value != NULL && value->kind == QW_PDF_BOOL &&
                                value->value.boolean != 0;
        value = qw_pdf_dict_get(doc->document, prefs, "DisplayDocTitle");
        out_prefs->display_doc_title = value != NULL &&
                                       value->kind == QW_PDF_BOOL &&
                                       value->value.boolean != 0;
        value = qw_pdf_dict_get(doc->document, prefs, "Direction");
        {
            const char *name = qw_pdf_obj_name(doc->document, value);
            out_prefs->direction =
                name != NULL && strcmp(name, "R2L") == 0 ? 1 : 0;
        }
        value = qw_pdf_dict_get(doc->document, prefs, "PrintScaling");
        {
            const char *name = qw_pdf_obj_name(doc->document, value);
            out_prefs->print_scaling_none =
                name != NULL && strcmp(name, "None") == 0;
        }
    }
    return QW_STATUS_OK;
}
