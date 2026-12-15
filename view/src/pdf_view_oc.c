/*
 * Optional-content visibility. The historical helpers evaluate only the
 * default configuration's /ON and /OFF arrays; the purpose-aware entry points
 * additionally apply /AS event dictionaries and /Usage view/print states.
 * Kept out of pdf_view.c so the handle unit does not grow.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_view_internal.h"

#include <stddef.h>
#include <string.h>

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


static QwPdfObj *qw_pdf_view_oc_config(QwPdfDocument *document) {
    QwPdfObj *oc_properties;
    QwPdfObj *config;

    oc_properties = qw_pdf_resolve(
        document,
        qw_pdf_dict_get(document, document->root, "OCProperties"));
    if (oc_properties == NULL || oc_properties->kind != QW_PDF_DICT) {
        return NULL;
    }
    config = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, oc_properties, "D"));
    return config != NULL && config->kind == QW_PDF_DICT ? config : NULL;
}

static int qw_pdf_view_ocg_usage_state(QwPdfDocument *document, QwPdfObj *ocg,
                                       const char *usage_key,
                                       const char *state_key,
                                       int *out_state) {
    QwPdfObj *usage;
    QwPdfObj *entry;
    const char *state;

    usage = qw_pdf_resolve(document, qw_pdf_dict_get(document, ocg, "Usage"));
    if (usage == NULL || usage->kind != QW_PDF_DICT) {
        return 0;
    }
    entry = qw_pdf_resolve(document,
                           qw_pdf_dict_get(document, usage, usage_key));
    if (entry == NULL || entry->kind != QW_PDF_DICT) {
        return 0;
    }
    state = qw_pdf_obj_name(document,
                            qw_pdf_dict_get(document, entry, state_key));
    if (state == NULL) {
        return 0;
    }
    if (strcmp(state, "OFF") == 0) {
        *out_state = 0;
        return 1;
    }
    if (strcmp(state, "ON") == 0) {
        *out_state = 1;
        return 1;
    }
    return 0;
}

/*
 * State of one OCG for the requested purpose. The default configuration's
 * ON/OFF arrays and /BaseState establish the baseline. Usage application
 * dictionaries in /AS whose /Event matches the purpose then override the
 * state with the group's /Usage /View /ViewState or /Usage /Print /PrintState.
 */
static int qw_pdf_view_ocg_state(QwPdfDocument *document, QwPdfObj *ocg,
                                 QwPdfPurpose purpose, QwPdfObj *config) {
    int state = 1;
    const char *event;
    const char *usage_key;
    const char *state_key;
    QwPdfObj *as;
    size_t i;

    if (config != NULL) {
        QwPdfObj *on = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, config, "ON"));
        QwPdfObj *off = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, config, "OFF"));
        const char *base = qw_pdf_obj_name(
            document, qw_pdf_dict_get(document, config, "BaseState"));
        if (base != NULL && strcmp(base, "OFF") == 0) {
            state = 0;
        }
        if (qw_pdf_view_obj_in_array(document, off, ocg)) {
            state = 0;
        } else if (qw_pdf_view_obj_in_array(document, on, ocg)) {
            state = 1;
        }
    }
    if (config == NULL) {
        return state;
    }
    if (purpose == QW_PDF_PURPOSE_PRINT) {
        event = "Print";
        usage_key = "Print";
        state_key = "PrintState";
    } else {
        event = "View";
        usage_key = "View";
        state_key = "ViewState";
    }
    as = qw_pdf_resolve(document, qw_pdf_dict_get(document, config, "AS"));
    if (as == NULL || as->kind != QW_PDF_ARRAY) {
        return state;
    }
    for (i = 0u; i < as->value.array.count; ++i) {
        QwPdfObj *entry = qw_pdf_resolve(
            document, qw_pdf_array_get(document, as, i));
        const char *entry_event;
        QwPdfObj *listed;
        int applies = 0;
        int usage_state = state;

        if (entry == NULL || entry->kind != QW_PDF_DICT) {
            continue;
        }
        entry_event = qw_pdf_obj_name(
            document, qw_pdf_dict_get(document, entry, "Event"));
        if (entry_event == NULL || strcmp(entry_event, event) != 0) {
            continue;
        }
        listed = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, entry, "OCGs"));
        if (listed == NULL) {
            /* No /OCGs: the usage application dictionary affects every OCG. */
            applies = 1;
        } else if (listed->kind == QW_PDF_ARRAY) {
            applies = qw_pdf_view_obj_in_array(document, listed, ocg);
        }
        if (!applies) {
            continue;
        }
        if (qw_pdf_view_ocg_usage_state(document, ocg, usage_key, state_key,
                                        &usage_state)) {
            state = usage_state;
        }
    }
    return state;
}

static int qw_pdf_view_oc_visible_obj(QwPdfDocument *document, QwPdfObj *oc,
                                      QwPdfPurpose purpose, int depth,
                                      int *out_visible);
static int qw_pdf_view_oc_eval_expression(QwPdfDocument *document,
                                          QwPdfObj *expression,
                                          QwPdfPurpose purpose, int depth,
                                          int *out_visible);

static int qw_pdf_view_oc_visible_obj(QwPdfDocument *document, QwPdfObj *oc,
                                      QwPdfPurpose purpose, int depth,
                                      int *out_visible) {
    const char *type;
    QwPdfObj *ve;
    QwPdfObj *members;

    if (out_visible == NULL) {
        return 0;
    }
    *out_visible = 1;
    oc = qw_pdf_resolve(document, oc);
    if (oc == NULL || oc->kind != QW_PDF_DICT || depth > 16) {
        return 1;
    }
    type = qw_pdf_obj_name(document, qw_pdf_dict_get(document, oc, "Type"));
    ve = qw_pdf_resolve(document, qw_pdf_dict_get(document, oc, "VE"));
    members = qw_pdf_resolve(document, qw_pdf_dict_get(document, oc, "OCGs"));
    if ((type != NULL && strcmp(type, "OCMD") == 0) || ve != NULL ||
        (members != NULL && members->kind == QW_PDF_ARRAY)) {
        /* Optional content membership dictionary. */
        if (ve != NULL) {
            return qw_pdf_view_oc_eval_expression(document, ve, purpose,
                                                  depth + 1, out_visible);
        }
        if (members != NULL && members->kind == QW_PDF_ARRAY) {
            const char *policy = qw_pdf_obj_name(
                document, qw_pdf_dict_get(document, oc, "P"));
            int any_on = 0;
            int all_on = 1;
            int any_off = 0;
            int all_off = 1;
            size_t i;
            size_t count = 0u;
            for (i = 0u; i < members->value.array.count; ++i) {
                QwPdfObj *member = qw_pdf_resolve(
                    document, qw_pdf_array_get(document, members, i));
                int value = 1;
                if (member == NULL) {
                    continue;
                }
                (void)qw_pdf_view_oc_visible_obj(document, member, purpose,
                                                 depth + 1, &value);
                ++count;
                if (value) {
                    any_on = 1;
                    all_off = 0;
                } else {
                    any_off = 1;
                    all_on = 0;
                }
            }
            if (count == 0u) {
                *out_visible = 1;
            } else if (policy != NULL && strcmp(policy, "AllOn") == 0) {
                *out_visible = all_on;
            } else if (policy != NULL && strcmp(policy, "AnyOff") == 0) {
                *out_visible = any_off;
            } else if (policy != NULL && strcmp(policy, "AllOff") == 0) {
                *out_visible = all_off;
            } else {
                /* AnyOn is the default policy. */
                *out_visible = any_on;
            }
            return 1;
        }
        *out_visible = 1;
        return 1;
    }
    *out_visible = qw_pdf_view_ocg_state(document, oc, purpose,
                                         qw_pdf_view_oc_config(document));
    return 1;
}

static int qw_pdf_view_oc_eval_expression(QwPdfDocument *document,
                                          QwPdfObj *expression,
                                          QwPdfPurpose purpose, int depth,
                                          int *out_visible) {
    const char *op;
    QwPdfObj *first;
    size_t i;

    if (out_visible == NULL) {
        return 0;
    }
    *out_visible = 1;
    expression = qw_pdf_resolve(document, expression);
    if (expression == NULL || depth > 16) {
        return 1;
    }
    if (expression->kind == QW_PDF_ARRAY) {
        if (expression->value.array.count == 0u) {
            return 1;
        }
        first = qw_pdf_resolve(
            document, qw_pdf_array_get(document, expression, 0u));
        op = qw_pdf_obj_name(document, first);
        if (op != NULL && strcmp(op, "Not") == 0) {
            int value = 1;
            if (expression->value.array.count != 2u) {
                return 1;
            }
            (void)qw_pdf_view_oc_eval_expression(
                document, qw_pdf_array_get(document, expression, 1u), purpose,
                depth + 1, &value);
            *out_visible = !value;
            return 1;
        }
        if (op != NULL && (strcmp(op, "And") == 0 || strcmp(op, "Or") == 0)) {
            int result = strcmp(op, "And") == 0 ? 1 : 0;
            if (expression->value.array.count < 2u) {
                return 1;
            }
            for (i = 1u; i < expression->value.array.count; ++i) {
                int value = 1;
                (void)qw_pdf_view_oc_eval_expression(
                    document, qw_pdf_array_get(document, expression, i),
                    purpose, depth + 1, &value);
                if (strcmp(op, "And") == 0) {
                    if (!value) {
                        result = 0;
                        break;
                    }
                } else if (value) {
                    result = 1;
                    break;
                }
            }
            *out_visible = result;
            return 1;
        }
        if (expression->value.array.count == 1u) {
            return qw_pdf_view_oc_eval_expression(
                document, qw_pdf_array_get(document, expression, 0u), purpose,
                depth + 1, out_visible);
        }
        return 1;
    }
    if (expression->kind == QW_PDF_DICT) {
        return qw_pdf_view_oc_visible_obj(document, expression, purpose,
                                          depth + 1, out_visible);
    }
    return 1;
}

int qw_pdf_view_oc_off_for_purpose(QwPdfDocument *document,
                                          QwPdfObj *oc, QwPdfPurpose purpose,
                                          int *out_visible) {
    return qw_pdf_view_oc_visible_obj(document, oc, purpose, 0, out_visible);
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

QwStatus qw_pdf_view_oc_visible_in_scope_for_purpose(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *property_name, QwPdfPurpose purpose, int *out_visible) {
    QwPdfObj *properties;
    QwPdfObj *oc = NULL;
    size_t i;

    if (doc == NULL || doc->document == NULL || scope == NULL ||
        property_name == NULL || out_visible == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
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
    return qw_pdf_view_oc_visible_obj(doc->document, oc, purpose, 0,
                                      out_visible)
               ? QW_STATUS_OK
               : QW_STATUS_ERR_INVALID_ARGUMENT;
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
