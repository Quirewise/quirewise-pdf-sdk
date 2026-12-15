/*
 * Document metadata read from the opened snapshot (/Info dictionary).
 *
 * Kept outside pdf_view.c so the existing handle unit does not grow.  Strings
 * are decoded by the PDF parser's metadata decoder (qw_pdf_string_text), the
 * same helper qw_pdf_copy_metadata uses; this unit only classifies the fields
 * and enforces the size/UTF-8 bounds documented in pdf_view.h.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include "pdf_view_internal.h"

#include <string.h>

/* Strict UTF-8 validation (no overlong forms, no surrogates, no NUL). */
static int qw_pdf_view_utf8_valid(const unsigned char *data, size_t size) {
    size_t index = 0u;

    while (index < size) {
        unsigned char byte = data[index];
        size_t need;
        uint32_t code;
        size_t step;

        if (byte == 0u) {
            return 0;
        }
        if (byte < 0x80u) {
            index += 1u;
            continue;
        }
        if ((byte & 0xE0u) == 0xC0u) {
            need = 1u;
            code = byte & 0x1Fu;
        } else if ((byte & 0xF0u) == 0xE0u) {
            need = 2u;
            code = byte & 0x0Fu;
        } else if ((byte & 0xF8u) == 0xF0u) {
            need = 3u;
            code = byte & 0x07u;
        } else {
            return 0;
        }
        if (need >= size - index) {
            return 0;
        }
        for (step = 1u; step <= need; ++step) {
            unsigned char cont = data[index + step];
            if ((cont & 0xC0u) != 0x80u) {
                return 0;
            }
            code = (code << 6) | (cont & 0x3Fu);
        }
        if ((need == 1u && code < 0x80u) ||
            (need == 2u && code < 0x800u) ||
            (need == 3u && code < 0x10000u) || code > 0x10FFFFu ||
            (code >= 0xD800u && code <= 0xDFFFu)) {
            return 0;
        }
        index += need + 1u;
    }
    return 1;
}

/*
 * Looks up a raw dictionary entry without following indirect references, so a
 * present key with a broken reference can be told apart from a missing key.
 */
static int qw_pdf_view_dict_find(QwPdfDocument *document, QwPdfObj *dict,
                                 const char *key, QwPdfObj **out_value) {
    size_t index;

    if (out_value != NULL) {
        *out_value = NULL;
    }
    dict = qw_pdf_resolve(document, dict);
    if (dict == NULL || key == NULL) {
        return 0;
    }
    if (dict->kind == QW_PDF_STREAM) {
        for (index = 0u; index < dict->stream_dict.count; ++index) {
            if (strcmp(dict->stream_dict.entries[index].key, key) == 0) {
                if (out_value != NULL) {
                    *out_value = dict->stream_dict.entries[index].value;
                }
                return 1;
            }
        }
        return 0;
    }
    if (dict->kind != QW_PDF_DICT) {
        return 0;
    }
    for (index = 0u; index < dict->value.dict.count; ++index) {
        if (strcmp(dict->value.dict.entries[index].key, key) == 0) {
            if (out_value != NULL) {
                *out_value = dict->value.dict.entries[index].value;
            }
            return 1;
        }
    }
    return 0;
}

/*
 * Raw-value sanity checks that run before the shared decoder:
 *   - raw PDF string data must not exceed QW_PDF_VIEW_METADATA_MAX_FIELD_BYTES;
 *   - a UTF-16BE BOM payload must not contain U+0000 (a C string would hide
 *     the rest of the value);
 *   - a UTF-8 BOM payload must be valid UTF-8;
 *   - PDFDocEncoding bytes must not contain 0x00 (maps to U+0000).
 * Invalid UTF-16 surrogate pairs are handled by the decoder as U+FFFD.
 */
static int qw_pdf_view_metadata_raw_ok(const QwPdfString *string) {
    size_t index;

    if (string->size == 0u) {
        return 1;
    }
    if (string->data == NULL ||
        string->size > QW_PDF_VIEW_METADATA_MAX_FIELD_BYTES) {
        return 0;
    }
    if (string->size >= 2u && string->data[0] == 0xFEu &&
        string->data[1] == 0xFFu) {
        for (index = 2u; index + 1u < string->size; index += 2u) {
            if (string->data[index] == 0u &&
                string->data[index + 1u] == 0u) {
                return 0;
            }
        }
        return 1;
    }
    if (string->size >= 3u && string->data[0] == 0xEFu &&
        string->data[1] == 0xBBu && string->data[2] == 0xBFu) {
        return qw_pdf_view_utf8_valid(string->data + 3u,
                                      string->size - 3u);
    }
    return memchr(string->data, 0, string->size) == NULL;
}

static void qw_pdf_view_metadata_field(QwPdfDocument *document,
                                       QwPdfObj *info, const char *key,
                                       QwPdfViewMetadataState *out_state,
                                       const char **out_text) {
    QwPdfObj *raw = NULL;
    QwPdfObj *value;
    const char *text;
    size_t length;

    *out_state = QW_PDF_VIEW_METADATA_ABSENT;
    *out_text = NULL;
    if (!qw_pdf_view_dict_find(document, info, key, &raw) || raw == NULL) {
        return;
    }
    value = qw_pdf_resolve(document, raw);
    if (value == NULL) {
        *out_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    if (value->kind == QW_PDF_NULL) {
        return; /* PDF null is equivalent to an absent entry */
    }
    if (value->kind == QW_PDF_NAME) {
        length = value->value.name != NULL ? strlen(value->value.name) : 0u;
        if (length > QW_PDF_VIEW_METADATA_MAX_FIELD_BYTES ||
            (length > 0u &&
             !qw_pdf_view_utf8_valid((const unsigned char *)value->value.name,
                                     length))) {
            *out_state = QW_PDF_VIEW_METADATA_INVALID;
            return;
        }
        *out_state = length == 0u ? QW_PDF_VIEW_METADATA_EMPTY
                                  : QW_PDF_VIEW_METADATA_PRESENT;
        *out_text = value->value.name;
        return;
    }
    if (value->kind != QW_PDF_STRING) {
        *out_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    if (!qw_pdf_view_metadata_raw_ok(&value->value.string)) {
        *out_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    text = qw_pdf_string_text(document, value);
    if (text == NULL) {
        *out_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    length = strlen(text);
    /* PDFDocEncoding can expand one byte to three UTF-8 bytes. */
    if (length > 3u * (size_t)QW_PDF_VIEW_METADATA_MAX_FIELD_BYTES ||
        !qw_pdf_view_utf8_valid((const unsigned char *)text, length)) {
        *out_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    *out_state = length == 0u ? QW_PDF_VIEW_METADATA_EMPTY
                              : QW_PDF_VIEW_METADATA_PRESENT;
    *out_text = text;
}

static QwPdfViewMetadataInfoState qw_pdf_view_metadata_info(
    QwPdfDocument *document, QwPdfObj **out_info) {
    QwPdfObj *trailer;
    QwPdfObj *raw = NULL;
    QwPdfObj *info;

    *out_info = NULL;
    trailer = qw_pdf_resolve(document, document->trailer);
    if (trailer == NULL ||
        (trailer->kind != QW_PDF_DICT && trailer->kind != QW_PDF_STREAM)) {
        return QW_PDF_VIEW_METADATA_INFO_ABSENT;
    }
    if (!qw_pdf_view_dict_find(document, trailer, "Info", &raw) ||
        raw == NULL) {
        return QW_PDF_VIEW_METADATA_INFO_ABSENT;
    }
    info = qw_pdf_resolve(document, raw);
    if (info == NULL) {
        return QW_PDF_VIEW_METADATA_INFO_INVALID;
    }
    if (info->kind == QW_PDF_NULL) {
        return QW_PDF_VIEW_METADATA_INFO_ABSENT;
    }
    if (info->kind != QW_PDF_DICT) {
        return QW_PDF_VIEW_METADATA_INFO_INVALID;
    }
    *out_info = info;
    return QW_PDF_VIEW_METADATA_INFO_PRESENT;
}

void qw_pdf_view_metadata_load(QwPdfViewDoc *doc) {
    QwPdfViewMetadata *metadata;
    QwPdfObj *info = NULL;
    QwPdfViewMetadataInfoState info_state;

    if (doc == NULL) {
        return;
    }
    metadata = &doc->metadata;
    memset(metadata, 0, sizeof(*metadata));
    metadata->struct_size = sizeof(*metadata);
    metadata->info_state = QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE;
    metadata->title_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->author_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->subject_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->keywords_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->creator_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->producer_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->created_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    metadata->modified_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    if (doc->document == NULL || doc->lock != QW_PDF_VIEW_UNLOCKED) {
        /* Locked encrypted documents keep ciphertext strings unused. */
        return;
    }
    info_state = qw_pdf_view_metadata_info(doc->document, &info);
    metadata->info_state = info_state;
    if (info_state == QW_PDF_VIEW_METADATA_INFO_ABSENT) {
        metadata->title_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->author_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->subject_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->keywords_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->creator_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->producer_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->created_state = QW_PDF_VIEW_METADATA_ABSENT;
        metadata->modified_state = QW_PDF_VIEW_METADATA_ABSENT;
        return;
    }
    if (info_state == QW_PDF_VIEW_METADATA_INFO_INVALID) {
        metadata->title_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->author_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->subject_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->keywords_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->creator_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->producer_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->created_state = QW_PDF_VIEW_METADATA_INVALID;
        metadata->modified_state = QW_PDF_VIEW_METADATA_INVALID;
        return;
    }
    qw_pdf_view_metadata_field(doc->document, info, "Title",
                               &metadata->title_state, &metadata->title);
    qw_pdf_view_metadata_field(doc->document, info, "Author",
                               &metadata->author_state, &metadata->author);
    qw_pdf_view_metadata_field(doc->document, info, "Subject",
                               &metadata->subject_state, &metadata->subject);
    qw_pdf_view_metadata_field(doc->document, info, "Keywords",
                               &metadata->keywords_state, &metadata->keywords);
    qw_pdf_view_metadata_field(doc->document, info, "Creator",
                               &metadata->creator_state, &metadata->creator);
    qw_pdf_view_metadata_field(doc->document, info, "Producer",
                               &metadata->producer_state, &metadata->producer);
    qw_pdf_view_metadata_field(doc->document, info, "CreationDate",
                               &metadata->created_state, &metadata->created);
    qw_pdf_view_metadata_field(doc->document, info, "ModDate",
                               &metadata->modified_state, &metadata->modified);
}

QwStatus qw_pdf_view_metadata(const QwPdfViewDoc *doc,
                              QwPdfViewMetadata *out_metadata) {
    if (out_metadata == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_metadata, 0, sizeof(*out_metadata));
    out_metadata->struct_size = sizeof(*out_metadata);
    out_metadata->info_state = QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE;
    out_metadata->title_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->author_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->subject_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->keywords_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->creator_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->producer_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->created_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    out_metadata->modified_state = QW_PDF_VIEW_METADATA_UNAVAILABLE;
    if (doc == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_metadata = doc->metadata;
    out_metadata->struct_size = sizeof(*out_metadata);
    return QW_STATUS_OK;
}
