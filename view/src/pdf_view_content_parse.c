/*
 * Content-stream parsing helpers for the page content-flag scanner:
 * matrices, the small PDF content lexer, inline-image skipping and the page
 * /Contents filter check.  Kept in a separate unit from the semantic scan so
 * each translation unit stays small; neither file renders or extracts text.
 */

#include "pdf_view_content_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>


/* ------------------------------------------------------------------ */
/* Matrix helpers                                                      */

QwContentMatrix qw_content_identity(void) {
    QwContentMatrix matrix = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
    return matrix;
}

/* Returns the matrix that applies `first`, then `second`. */
QwContentMatrix qw_content_multiply(const QwContentMatrix *first,
                                           const QwContentMatrix *second) {
    QwContentMatrix result;
    result.a = first->a * second->a + first->b * second->c;
    result.b = first->a * second->b + first->b * second->d;
    result.c = first->c * second->a + first->d * second->c;
    result.d = first->c * second->b + first->d * second->d;
    result.e = first->e * second->a + first->f * second->c + second->e;
    result.f = first->e * second->b + first->f * second->d + second->f;
    return result;
}

/* Pre-multiplies a translation, so e/f move by the matrix's own axes. */
void qw_content_translate_pre(QwContentMatrix *matrix, double tx,
                                     double ty) {
    matrix->e += tx * matrix->a + ty * matrix->c;
    matrix->f += tx * matrix->b + ty * matrix->d;
}

void qw_content_apply(const QwContentMatrix *matrix, double x, double y,
                             double *out_x, double *out_y) {
    *out_x = matrix->a * x + matrix->c * y + matrix->e;
    *out_y = matrix->b * x + matrix->d * y + matrix->f;
}

int qw_content_finite(double value) {
    return isfinite(value) ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* Lexer helpers                                                       */

static int qw_content_is_ws(uint8_t c) {
    return c == 0u || c == 9u || c == 10u || c == 12u || c == 13u || c == 32u;
}

static int qw_content_is_delim(uint8_t c) {
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' ||
           c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

void qw_content_skip_ws(QwContentLexer *lexer) {
    while (lexer->pos < lexer->size) {
        uint8_t c = lexer->data[lexer->pos];
        if (qw_content_is_ws(c)) {
            lexer->pos++;
            continue;
        }
        if (c == '%') {
            while (lexer->pos < lexer->size &&
                   lexer->data[lexer->pos] != '\n' &&
                   lexer->data[lexer->pos] != '\r') {
                lexer->pos++;
            }
            continue;
        }
        break;
    }
}

static int qw_content_hex_value(uint8_t c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'F') return (int)(c - 'A') + 10;
    return -1;
}

size_t qw_content_read_word(QwContentLexer *lexer, char *out,
                                   size_t capacity) {
    size_t length = 0u;
    while (lexer->pos < lexer->size &&
           !qw_content_is_ws(lexer->data[lexer->pos]) &&
           !qw_content_is_delim(lexer->data[lexer->pos])) {
        if (length + 1u < capacity) {
            out[length++] = (char)lexer->data[lexer->pos];
        }
        lexer->pos++;
    }
    if (capacity > 0u) {
        out[length] = '\0';
    }
    return length;
}

/* Reads a name after '/', decoding #xx.  Returns 0 on overflow. */
int qw_content_read_name(QwContentLexer *lexer, char *out,
                                size_t capacity, size_t *out_length) {
    size_t length = 0u;
    int overflow = 0;
    lexer->pos++; /* '/' */
    while (lexer->pos < lexer->size &&
           !qw_content_is_ws(lexer->data[lexer->pos]) &&
           !qw_content_is_delim(lexer->data[lexer->pos])) {
        uint8_t c = lexer->data[lexer->pos++];
        if (c == '#' && lexer->pos + 1u < lexer->size) {
            int high = qw_content_hex_value(lexer->data[lexer->pos]);
            int low = qw_content_hex_value(lexer->data[lexer->pos + 1u]);
            if (high >= 0 && low >= 0) {
                c = (uint8_t)((high << 4) | low);
                lexer->pos += 2u;
            }
        }
        if (length + 1u < capacity) {
            out[length++] = (char)c;
        } else {
            overflow = 1;
        }
    }
    out[length] = '\0';
    if (out_length != NULL) {
        *out_length = length;
    }
    return overflow ? 0 : 1;
}

/* Counts decoded bytes of a literal string.  Returns 0 on a broken string. */
int qw_content_read_literal(QwContentLexer *lexer, size_t *out_bytes) {
    size_t bytes = 0u;
    size_t depth = 1u;
    lexer->pos++; /* '(' */
    while (lexer->pos < lexer->size) {
        uint8_t c = lexer->data[lexer->pos++];
        if (c == '\\') {
            uint8_t next;
            if (lexer->pos >= lexer->size) {
                return 0;
            }
            next = lexer->data[lexer->pos++];
            if (next == '\r') {
                if (lexer->pos < lexer->size &&
                    lexer->data[lexer->pos] == '\n') {
                    lexer->pos++;
                }
                continue;
            }
            if (next == '\n') {
                continue;
            }
            if (next >= '0' && next <= '7') {
                int digits = 1;
                while (digits < 3 && lexer->pos < lexer->size &&
                       lexer->data[lexer->pos] >= '0' &&
                       lexer->data[lexer->pos] <= '7') {
                    lexer->pos++;
                    digits++;
                }
                bytes++;
                continue;
            }
            bytes++;
            continue;
        }
        if (c == '(') {
            depth++;
            bytes++;
            continue;
        }
        if (c == ')') {
            depth--;
            if (depth == 0u) {
                if (out_bytes != NULL) {
                    *out_bytes = bytes;
                }
                return 1;
            }
            bytes++;
            continue;
        }
        bytes++;
    }
    return 0;
}

/* Counts decoded bytes of a hex string.  Returns 0 on a broken string. */
int qw_content_read_hex(QwContentLexer *lexer, size_t *out_bytes) {
    size_t bytes = 0u;
    int have_nibble = 0;
    lexer->pos++; /* '<' */
    while (lexer->pos < lexer->size) {
        uint8_t c = lexer->data[lexer->pos++];
        if (c == '>') {
            if (have_nibble) {
                bytes++;
            }
            if (out_bytes != NULL) {
                *out_bytes = bytes;
            }
            return 1;
        }
        if (qw_content_is_ws(c)) {
            continue;
        }
        if (qw_content_hex_value(c) < 0) {
            return 0;
        }
        if (have_nibble) {
            bytes++;
            have_nibble = 0;
        } else {
            have_nibble = 1;
        }
    }
    return 0;
}

int qw_content_skip_array(QwContentLexer *lexer, size_t *out_bytes,
                                 int *out_has_string);

int qw_content_skip_dict(QwContentLexer *lexer) {
    int depth = 0;
    lexer->pos += 2u; /* "<<" */
    depth = 1;
    while (lexer->pos < lexer->size && depth > 0) {
        uint8_t c;
        qw_content_skip_ws(lexer);
        if (lexer->pos >= lexer->size) {
            return 0;
        }
        c = lexer->data[lexer->pos];
        if (c == '<' && lexer->pos + 1u < lexer->size &&
            lexer->data[lexer->pos + 1u] == '<') {
            lexer->pos += 2u;
            depth++;
            continue;
        }
        if (c == '>' && lexer->pos + 1u < lexer->size &&
            lexer->data[lexer->pos + 1u] == '>') {
            lexer->pos += 2u;
            depth--;
            continue;
        }
        if (c == '/') {
            char name[QW_CONTENT_NAME_CAP];
            size_t length = 0u;
            (void)qw_content_read_name(lexer, name, sizeof(name), &length);
            continue;
        }
        if (c == '(') {
            if (!qw_content_read_literal(lexer, NULL)) {
                return 0;
            }
            continue;
        }
        if (c == '<') {
            if (!qw_content_read_hex(lexer, NULL)) {
                return 0;
            }
            continue;
        }
        if (c == '[') {
            if (!qw_content_skip_array(lexer, NULL, NULL)) {
                return 0;
            }
            continue;
        }
        {
            char word[QW_CONTENT_NAME_CAP];
            size_t before = lexer->pos;
            (void)qw_content_read_word(lexer, word, sizeof(word));
            if (lexer->pos == before) {
                lexer->pos++;
            }
        }
    }
    return depth == 0 ? 1 : 0;
}

int qw_content_skip_array(QwContentLexer *lexer, size_t *out_bytes,
                                 int *out_has_string) {
    size_t bytes = 0u;
    int has_string = 0;
    lexer->pos++; /* '[' */
    while (lexer->pos < lexer->size) {
        uint8_t c;
        qw_content_skip_ws(lexer);
        if (lexer->pos >= lexer->size) {
            return 0;
        }
        c = lexer->data[lexer->pos];
        if (c == ']') {
            lexer->pos++;
            if (out_bytes != NULL) {
                *out_bytes = bytes;
            }
            if (out_has_string != NULL) {
                *out_has_string = has_string;
            }
            return 1;
        }
        if (c == '/') {
            char name[QW_CONTENT_NAME_CAP];
            size_t length = 0u;
            (void)qw_content_read_name(lexer, name, sizeof(name), &length);
            continue;
        }
        if (c == '(') {
            size_t item = 0u;
            if (!qw_content_read_literal(lexer, &item)) {
                return 0;
            }
            if (item > 0u) {
                bytes += item;
                has_string = 1;
            }
            continue;
        }
        if (c == '<') {
            if (lexer->pos + 1u < lexer->size &&
                lexer->data[lexer->pos + 1u] == '<') {
                if (!qw_content_skip_dict(lexer)) {
                    return 0;
                }
            } else {
                size_t item = 0u;
                if (!qw_content_read_hex(lexer, &item)) {
                    return 0;
                }
                if (item > 0u) {
                    bytes += item;
                    has_string = 1;
                }
            }
            continue;
        }
        if (c == '[') {
            size_t item = 0u;
            int item_has_string = 0;
            if (!qw_content_skip_array(lexer, &item, &item_has_string)) {
                return 0;
            }
            if (item_has_string && item > 0u) {
                bytes += item;
                has_string = 1;
            }
            continue;
        }
        {
            char word[QW_CONTENT_NAME_CAP];
            size_t before = lexer->pos;
            (void)qw_content_read_word(lexer, word, sizeof(word));
            if (lexer->pos == before) {
                lexer->pos++;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Resource and optional-content helpers                               */

QwPdfObj *qw_content_resource_dict(QwPdfDocument *document,
                                          QwPdfObj *resources,
                                          const char *category) {
    QwPdfObj *dict;
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return NULL;
    }
    dict = qw_pdf_resolve(document,
                          qw_pdf_dict_get(document, resources, category));
    if (dict == NULL || dict->kind != QW_PDF_DICT) {
        return NULL;
    }
    return dict;
}

QwPdfObj *qw_content_resource_named(QwPdfDocument *document,
                                           QwPdfObj *resources,
                                           const char *category,
                                           const char *name) {
    QwPdfObj *dict = qw_content_resource_dict(document, resources, category);
    size_t i;
    if (dict == NULL || name == NULL) {
        return NULL;
    }
    for (i = 0u; i < dict->value.dict.count; ++i) {
        if (strcmp(dict->value.dict.entries[i].key, name) == 0) {
            return qw_pdf_resolve(document, dict->value.dict.entries[i].value);
        }
    }
    return NULL;
}

static int qw_content_in_array(QwPdfDocument *document, QwPdfObj *array,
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

static int qw_content_in_default_off(QwPdfDocument *document,
                                     QwPdfObj *target) {
    QwPdfObj *properties = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, document->root, "OCProperties"));
    QwPdfObj *defaults = NULL;
    if (properties == NULL || properties->kind != QW_PDF_DICT) {
        return 0;
    }
    defaults = qw_pdf_resolve(document,
                              qw_pdf_dict_get(document, properties, "D"));
    if (defaults == NULL || defaults->kind != QW_PDF_DICT) {
        return 0;
    }
    return qw_content_in_array(
        document, qw_pdf_resolve(document,
                                 qw_pdf_dict_get(document, defaults, "OFF")),
        target);
}

/* Mirrors the renderer's optional-content visibility rule. */
int qw_content_oc_visible(QwPdfDocument *document, QwPdfObj *oc) {
    oc = qw_pdf_resolve(document, oc);
    if (oc == NULL) {
        return 1;
    }
    if (oc->kind == QW_PDF_DICT) {
        QwPdfObj *members = qw_pdf_resolve(
            document, qw_pdf_dict_get(document, oc, "OCGs"));
        if (members != NULL && members->kind == QW_PDF_ARRAY) {
            size_t i;
            for (i = 0u; i < members->value.array.count; ++i) {
                QwPdfObj *member = qw_pdf_resolve(
                    document, qw_pdf_array_get(document, members, i));
                if (!qw_content_in_default_off(document, member)) {
                    return 1;
                }
            }
            return 0;
        }
    }
    if (qw_content_in_default_off(document, oc)) {
        return 0;
    }
    {
        QwPdfObj *properties = qw_pdf_resolve(
            document,
            qw_pdf_dict_get(document, document->root, "OCProperties"));
        QwPdfObj *defaults =
            properties != NULL && properties->kind == QW_PDF_DICT
                ? qw_pdf_resolve(document,
                                 qw_pdf_dict_get(document, properties, "D"))
                : NULL;
        if (defaults != NULL && defaults->kind == QW_PDF_DICT &&
            qw_content_in_array(
                document,
                qw_pdf_resolve(document,
                               qw_pdf_dict_get(document, defaults, "ON")),
                oc)) {
            return 1;
        }
    }
    return 1;
}

int qw_content_oc_named_visible(QwPdfDocument *document,
                                       QwPdfObj *resources,
                                       const char *name) {
    QwPdfObj *properties;
    size_t i;
    if (resources == NULL || resources->kind != QW_PDF_DICT || name == NULL) {
        return 1;
    }
    properties = qw_content_resource_dict(document, resources, "Properties");
    if (properties == NULL) {
        return 1;
    }
    for (i = 0u; i < properties->value.dict.count; ++i) {
        if (strcmp(properties->value.dict.entries[i].key, name) == 0) {
            return qw_content_oc_visible(
                document,
                qw_pdf_resolve(document, properties->value.dict.entries[i].value));
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Transparency helpers                                                */

static int qw_content_blend_transparent(QwPdfDocument *document,
                                        QwPdfObj *state, int *unknown) {
    QwPdfObj *blend = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, state, "BM"));
    if (blend == NULL) {
        return 0;
    }
    if (blend->kind == QW_PDF_NAME) {
        return strcmp(blend->value.name, "Normal") != 0;
    }
    if (blend->kind == QW_PDF_ARRAY) {
        size_t i;
        for (i = 0u; i < blend->value.array.count; ++i) {
            QwPdfObj *item = qw_pdf_resolve(
                document, qw_pdf_array_get(document, blend, i));
            if (item == NULL || item->kind != QW_PDF_NAME) {
                *unknown = 1;
                return 0;
            }
            if (strcmp(item->value.name, "Normal") != 0) {
                return 1;
            }
        }
        return 0;
    }
    *unknown = 1;
    return 0;
}

int qw_content_extgstate_transparent(QwPdfDocument *document,
                                            QwPdfObj *state,
                                            double *out_fill_alpha,
                                            double *out_stroke_alpha,
                                            int *unknown) {
    double fill = qw_pdf_obj_number(
        document, qw_pdf_dict_get(document, state, "ca"), 1.0);
    double stroke = qw_pdf_obj_number(
        document, qw_pdf_dict_get(document, state, "CA"), 1.0);
    QwPdfObj *smask = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, state, "SMask"));
    int transparent = 0;

    if (fill < 0.0) fill = 0.0;
    if (fill > 1.0) fill = 1.0;
    if (stroke < 0.0) stroke = 0.0;
    if (stroke > 1.0) stroke = 1.0;
    if (fill < 1.0 || stroke < 1.0) {
        transparent = 1;
    }
    if (qw_content_blend_transparent(document, state, unknown)) {
        transparent = 1;
    }
    if (smask != NULL) {
        if (smask->kind == QW_PDF_NAME && strcmp(smask->value.name, "None") == 0) {
            /* no soft mask */
        } else {
            transparent = 1;
        }
    }
    if (out_fill_alpha != NULL) {
        *out_fill_alpha = fill;
    }
    if (out_stroke_alpha != NULL) {
        *out_stroke_alpha = stroke;
    }
    return transparent;
}

int qw_content_image_transparent(QwPdfDocument *document,
                                        QwPdfObj *stream) {
    QwPdfObj *smask = qw_pdf_resolve(
        document, qw_pdf_stream_dict_get(document, stream, "SMask"));
    QwPdfObj *mask = qw_pdf_resolve(
        document, qw_pdf_stream_dict_get(document, stream, "Mask"));
    QwPdfObj *smask_in_data = qw_pdf_resolve(
        document, qw_pdf_stream_dict_get(document, stream, "SMaskInData"));
    QwPdfObj *image_mask = qw_pdf_resolve(
        document, qw_pdf_stream_dict_get(document, stream, "ImageMask"));

    if (smask != NULL) {
        return 1;
    }
    if (mask != NULL) {
        return 1;
    }
    if (smask_in_data != NULL && smask_in_data->kind != QW_PDF_NULL) {
        if (smask_in_data->kind == QW_PDF_BOOL) {
            return smask_in_data->value.boolean != 0;
        }
        return qw_pdf_obj_int(document, smask_in_data, 0) != 0;
    }
    if (image_mask != NULL) {
        if (image_mask->kind == QW_PDF_BOOL) {
            return image_mask->value.boolean != 0;
        }
        return qw_pdf_obj_int(document, image_mask, 0) != 0;
    }
    return 0;
}

int qw_content_group_transparent(QwPdfDocument *document,
                                        QwPdfObj *group) {
    QwPdfObj *subtype;
    group = qw_pdf_resolve(document, group);
    if (group == NULL || group->kind != QW_PDF_DICT) {
        return 0;
    }
    subtype = qw_pdf_resolve(document, qw_pdf_dict_get(document, group, "S"));
    return subtype != NULL && subtype->kind == QW_PDF_NAME &&
           strcmp(subtype->value.name, "Transparency") == 0;
}

/* ------------------------------------------------------------------ */
/* Content stream filter support (page /Contents completeness)         */

static int qw_content_filter_name_supported(const char *name) {
    if (name == NULL) {
        return 0;
    }
    return strcmp(name, "FlateDecode") == 0 || strcmp(name, "Fl") == 0 ||
           strcmp(name, "ASCIIHexDecode") == 0 || strcmp(name, "AHx") == 0 ||
           strcmp(name, "ASCII85Decode") == 0 || strcmp(name, "A85") == 0 ||
           strcmp(name, "LZWDecode") == 0 || strcmp(name, "LZW") == 0 ||
           strcmp(name, "RunLengthDecode") == 0 || strcmp(name, "RL") == 0;
}

static int qw_content_stream_filters_supported(QwPdfDocument *document,
                                               QwPdfObj *stream) {
    QwPdfObj *filter = qw_pdf_resolve(
        document, qw_pdf_stream_dict_get(document, stream, "Filter"));
    if (filter == NULL || filter->kind == QW_PDF_NULL) {
        return 1;
    }
    if (filter->kind == QW_PDF_NAME) {
        return qw_content_filter_name_supported(filter->value.name);
    }
    if (filter->kind == QW_PDF_ARRAY) {
        size_t i;
        for (i = 0u; i < filter->value.array.count; ++i) {
            QwPdfObj *item = qw_pdf_resolve(
                document, qw_pdf_array_get(document, filter, i));
            if (item == NULL || item->kind != QW_PDF_NAME ||
                !qw_content_filter_name_supported(item->value.name)) {
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

/*
 * A page content stream whose filter is unsupported is silently dropped while
 * opening (the parser keeps the page but loses its content).  Check the
 * /Contents object itself so that lost content becomes unknown rather than
 * "no text".
 */
int qw_content_page_streams_supported(QwPdfDocument *document,
                                             const QwPdfPage *page) {
    QwPdfObj *contents = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, page->dict, "Contents"));
    if (contents == NULL || contents->kind == QW_PDF_NULL) {
        return 1;
    }
    if (contents->kind == QW_PDF_STREAM) {
        return qw_content_stream_filters_supported(document, contents);
    }
    if (contents->kind == QW_PDF_ARRAY) {
        size_t i;
        for (i = 0u; i < contents->value.array.count; ++i) {
            QwPdfObj *item = qw_pdf_resolve(
                document, qw_pdf_array_get(document, contents, i));
            if (item == NULL || item->kind == QW_PDF_NULL) {
                continue;
            }
            if (item->kind != QW_PDF_STREAM ||
                !qw_content_stream_filters_supported(document, item)) {
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Inline images                                                       */

static int qw_content_inline_components(const char *cs) {
    if (cs == NULL) return 0;
    if (strcmp(cs, "G") == 0 || strcmp(cs, "DeviceGray") == 0 ||
        strcmp(cs, "CalGray") == 0) {
        return 1;
    }
    if (strcmp(cs, "RGB") == 0 || strcmp(cs, "DeviceRGB") == 0 ||
        strcmp(cs, "CalRGB") == 0) {
        return 3;
    }
    if (strcmp(cs, "CMYK") == 0 || strcmp(cs, "DeviceCMYK") == 0) {
        return 4;
    }
    return 0;
}

/*
 * Skips BI ... ID <data> EI without decoding the payload and reports whether
 * the inline image carries an image mask.  Returns 1 on success, 0 when the
 * structure could not be followed.
 */
int qw_content_skip_inline_image(QwContentLexer *lexer,
                                        QwContentScan *scan) {
    size_t cursor = lexer->pos;
    double width = 0.0;
    double height = 0.0;
    double bpc = 8.0;
    char cs[32] = {0};
    char filter[16] = {0};
    int has_filter = 0;
    int has_mask = 0;
    int has_im = 0;
    int has_smask_in_data = 0;
    size_t data_start = 0u;
    size_t end = 0u;

    while (cursor < lexer->size) {
        while (cursor < lexer->size && qw_content_is_ws(lexer->data[cursor])) {
            cursor++;
        }
        if (cursor + 1u < lexer->size && lexer->data[cursor] == 'I' &&
            lexer->data[cursor + 1u] == 'D' &&
            (cursor + 2u >= lexer->size ||
             qw_content_is_ws(lexer->data[cursor + 2u]) ||
             qw_content_is_delim(lexer->data[cursor + 2u]))) {
            data_start = cursor + 2u;
            if (data_start < lexer->size &&
                (lexer->data[data_start] == 32u ||
                 lexer->data[data_start] == 10u ||
                 lexer->data[data_start] == 13u)) {
                data_start++;
            }
            break;
        }
        if (lexer->data[cursor] != '/') {
            cursor++;
            continue;
        }
        {
            QwContentLexer sub;
            char key[64];
            size_t key_len = 0u;
            char value[64];
            size_t value_len = 0u;
            sub.data = lexer->data;
            sub.size = lexer->size;
            sub.pos = cursor;
            sub.error = 0;
            (void)qw_content_read_name(&sub, key, sizeof(key), &key_len);
            cursor = sub.pos;
            while (cursor < lexer->size && qw_content_is_ws(lexer->data[cursor])) {
                cursor++;
            }
            if (cursor >= lexer->size) {
                break;
            }
            if (lexer->data[cursor] == '/') {
                sub.pos = cursor;
                (void)qw_content_read_name(&sub, value, sizeof(value), &value_len);
                cursor = sub.pos;
                if (strcmp(key, "CS") == 0) {
                    memcpy(cs, value, sizeof(cs) - 1u);
                } else if (strcmp(key, "F") == 0) {
                    memcpy(filter, value, sizeof(filter) - 1u);
                    has_filter = 1;
                } else if (strcmp(key, "Mask") == 0) {
                    has_mask = 1;
                }
            } else if (lexer->data[cursor] == '[') {
                sub.pos = cursor;
                (void)qw_content_skip_array(&sub, NULL, NULL);
                cursor = sub.pos;
                if (strcmp(key, "Mask") == 0) {
                    has_mask = 1;
                } else if (strcmp(key, "F") == 0) {
                    /* Filter array: not an inline filter shape we skip by
                     * size; fall back to scanning for EI. */
                    filter[0] = '\0';
                    has_filter = 1;
                }
            } else if (lexer->data[cursor] == '<') {
                sub.pos = cursor;
                if (cursor + 1u < lexer->size &&
                    lexer->data[cursor + 1u] == '<') {
                    (void)qw_content_skip_dict(&sub);
                } else {
                    (void)qw_content_read_hex(&sub, NULL);
                }
                cursor = sub.pos;
                if (strcmp(key, "Mask") == 0) {
                    has_mask = 1;
                } else if (strcmp(key, "F") == 0) {
                    filter[0] = '\0';
                    has_filter = 1;
                }
            } else {
                sub.pos = cursor;
                (void)qw_content_read_word(&sub, value, sizeof(value));
                cursor = sub.pos;
                if (strcmp(key, "W") == 0 || strcmp(key, "H") == 0 ||
                    strcmp(key, "BPC") == 0) {
                    char *stop = NULL;
                    double number = strtod(value, &stop);
                    if (stop != value && *stop == '\0') {
                        if (strcmp(key, "W") == 0) width = number;
                        if (strcmp(key, "H") == 0) height = number;
                        if (strcmp(key, "BPC") == 0) bpc = number;
                    }
                } else if (strcmp(key, "IM") == 0) {
                    if (strcmp(value, "true") == 0) {
                        has_im = 1;
                    }
                } else if (strcmp(key, "Mask") == 0) {
                    has_mask = 1;
                } else if (strcmp(key, "SMaskInData") == 0) {
                    char *stop = NULL;
                    double number = strtod(value, &stop);
                    if (stop != value && value[0] != '\0' && number != 0.0) {
                        has_smask_in_data = 1;
                    }
                }
            }
        }
    }

    if (data_start == 0u || data_start >= lexer->size) {
        return 0;
    }
    if (has_im || has_mask || has_smask_in_data) {
        scan->found_transparency = 1;
    }
    if (has_filter && strcmp(filter, "DCTDecode") != 0 &&
        strcmp(filter, "DCT") != 0) {
        /* Not an inline filter the renderer supports; skip to EI. */
        size_t pos = data_start;
        while (pos + 1u < lexer->size &&
               !(lexer->data[pos] == 'E' && lexer->data[pos + 1u] == 'I' &&
                 qw_content_is_ws(lexer->data[pos - 1u]))) {
            pos++;
        }
        if (pos + 1u >= lexer->size) {
            return 0;
        }
        end = pos + 2u;
    } else {
        int components = qw_content_inline_components(cs);
        double expected =
            (double)components * width * height * bpc / 8.0;
        if (!has_filter && components > 0 && expected > 0.0 &&
            (size_t)expected <= lexer->size - data_start) {
            size_t pos = data_start + (size_t)expected;
            while (pos < lexer->size &&
                   qw_content_is_ws(lexer->data[pos])) {
                if (lexer->data[pos] == 'E' && pos + 1u < lexer->size &&
                    lexer->data[pos + 1u] == 'I') {
                    break;
                }
                pos++;
            }
            if (pos + 1u < lexer->size && lexer->data[pos] == 'E' &&
                lexer->data[pos + 1u] == 'I') {
                end = pos + 2u;
            }
        }
        if (end == 0u) {
            size_t pos = data_start;
            while (pos + 1u < lexer->size &&
                   !(lexer->data[pos] == 'E' && lexer->data[pos + 1u] == 'I' &&
                     qw_content_is_ws(lexer->data[pos - 1u]))) {
                pos++;
            }
            if (pos + 1u >= lexer->size) {
                return 0;
            }
            end = pos + 2u;
        }
    }
    if (end <= data_start || end > lexer->size) {
        return 0;
    }
    lexer->pos = end;
    return 1;
}
