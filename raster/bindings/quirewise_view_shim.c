/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 LumaLeaf. See ../../native/NOTICE and ../../native/LICENSES/MIT.txt.
 */
/*
 * Quirewise PDF shared library: document, font policy, geometry, page
 * analysis, raster and cancellation (qwv ABI 3).
 *
 * The Quirewise components are linked as static libraries; this wrapper is the
 * only dynamic surface. It exports exactly the qwv_* symbols declared in
 * native/include/quirewise/qwv.h. Text interaction lives in qwv_text.c.
 *
 * Every structure carrying a layout gate is validated before any payload field
 * is read or written; see the header contract. ABI 2 layouts are rejected.
 */

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define QWV_SHARED_EXPORTS 1
#include "quirewise/qwv.h"

#include "quirewise/core/repair.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

/* Raster-internal lifecycle hook (defined in raster/src/pdf_glyph_cache.c).
 * The qwv wrapper links the raster component statically, so closing,
 * unlocking or changing the font policy of a handle can release this
 * thread's glyph cache before the handle stops being a valid document. */
void qw_glyph_cache_release(void);

#if UINTPTR_MAX == UINT64_MAX
_Static_assert(sizeof(void *) == 8, "64-bit target required");
_Static_assert(sizeof(QwvRect) == 32, "QwvRect x64 size");
_Static_assert(sizeof(QwvQuad) == 64, "QwvQuad x64 size");
_Static_assert(sizeof(QwvFontOptions) == 56, "QwvFontOptions x64 size");
_Static_assert(sizeof(QwvOpenOptions) == 40, "QwvOpenOptions x64 size");
_Static_assert(sizeof(QwvSecurityInfo) == 32, "QwvSecurityInfo x64 size");
_Static_assert(sizeof(QwvMetadataInfo) == 120, "QwvMetadataInfo x64 size");
_Static_assert(sizeof(QwvPageInfo) == 120, "QwvPageInfo x64 size");
_Static_assert(sizeof(QwvViewPreferences) == 48, "QwvViewPreferences x64 size");
_Static_assert(sizeof(QwvPageLabelRange) == 24, "QwvPageLabelRange x64 size");
_Static_assert(sizeof(QwvPageContentFlags) == 40,
               "QwvPageContentFlags x64 size");
_Static_assert(sizeof(QwvOutlineEntry) == 48, "QwvOutlineEntry x64 size");
_Static_assert(sizeof(QwvPageAnalysis) == 192, "QwvPageAnalysis x64 size");
_Static_assert(sizeof(QwvTextInfo) == 192, "QwvTextInfo x64 size");
_Static_assert(sizeof(QwvTextLine) == 232, "QwvTextLine x64 size");
_Static_assert(sizeof(QwvTextCluster) == 192, "QwvTextCluster x64 size");
_Static_assert(sizeof(QwvImageInfo) == 272, "QwvImageInfo x64 size");
_Static_assert(sizeof(QwvDiagnostic) == 32, "QwvDiagnostic x64 size");
_Static_assert(sizeof(QwvFontDiagnostic) == 40, "QwvFontDiagnostic x64 size");
_Static_assert(sizeof(QwvTextSearchResult) == 40,
               "QwvTextSearchResult x64 size");
_Static_assert(sizeof(QwvTextHit) == 48, "QwvTextHit x64 size");
_Static_assert(sizeof(QwvTextMapping) == 136, "QwvTextMapping x64 size");
_Static_assert(sizeof(QwvRasterRequest) == 88, "QwvRasterRequest x64 size");
_Static_assert(sizeof(QwvRasterReport) == 96, "QwvRasterReport x64 size");

_Static_assert(offsetof(QwvFontOptions, flags) == 16, "font flags offset");
_Static_assert(offsetof(QwvFontOptions, user_dirs) == 32, "font dirs offset");
_Static_assert(offsetof(QwvOpenOptions, password) == 16,
               "open password offset");
_Static_assert(offsetof(QwvOpenOptions, fonts) == 32, "open fonts offset");
_Static_assert(offsetof(QwvSecurityInfo, encryption) == 16,
               "security encryption offset");
_Static_assert(offsetof(QwvMetadataInfo, title) == 56, "metadata title offset");
_Static_assert(offsetof(QwvPageInfo, media_x0) == 24, "page media offset");
_Static_assert(offsetof(QwvPageInfo, width) == 96, "page width offset");
_Static_assert(offsetof(QwvPageInfo, user_unit) == 112, "page user_unit offset");
_Static_assert(offsetof(QwvPageAnalysis, page_class) == 32,
               "analysis page_class offset");
_Static_assert(offsetof(QwvPageAnalysis, page_image_coverage) == 176,
               "analysis coverage offset");
_Static_assert(offsetof(QwvRasterRequest, purpose) == 16,
               "raster purpose offset");
_Static_assert(offsetof(QwvRasterRequest, operation_id) == 80,
               "raster operation_id offset");
_Static_assert(offsetof(QwvRasterReport, pixels) == 24,
               "raster report pixels offset");
_Static_assert(offsetof(QwvRasterReport, needs_appearances) == 88,
               "raster report needs_appearances offset");
_Static_assert(offsetof(QwvTextCluster, quad) == 128,
               "text cluster quad offset");
_Static_assert(offsetof(QwvTextLine, paint_last) == 224,
               "text line paint_last offset");
_Static_assert(offsetof(QwvImageInfo, fill_alpha) == 256,
               "image fill_alpha offset");
_Static_assert(offsetof(QwvTextMapping, width) == 128,
               "mapping width offset");
#endif

static char *qwv_strdup(const char *text) {
    size_t length;
    char *copy;
    if (text == NULL)
        return NULL;
    length = strlen(text) + 1u;
    copy = (char *)malloc(length);
    if (copy != NULL)
        memcpy(copy, text, length);
    return copy;
}

/* Validate the shared gate before reading any payload field. */
static int qwv_gate(const void *ptr, size_t size, uint32_t reserved,
                    int *out_status) {
    const size_t *size_field = (const size_t *)ptr;
    const uint32_t *abi_field;
    const uint32_t *reserved_field;
    if (ptr == NULL) {
        *out_status = QWV_STATUS_ERR_INVALID_ARGUMENT;
        return 0;
    }
    if (*size_field != size) {
        *out_status = QWV_STATUS_ERR_STRUCT_SIZE;
        return 0;
    }
    abi_field = (const uint32_t *)((const unsigned char *)ptr + sizeof(size_t));
    if (*abi_field != QWV_ABI_VERSION) {
        *out_status = QWV_STATUS_ERR_ABI_MISMATCH;
        return 0;
    }
    reserved_field = abi_field + 1;
    if (*reserved_field != reserved) {
        *out_status = QWV_STATUS_ERR_INVALID_ARGUMENT;
        return 0;
    }
    return 1;
}

static void qwv_set_gate(void *ptr, size_t size) {
    unsigned char *bytes = (unsigned char *)ptr;
    size_t struct_size = size;
    uint32_t abi = QWV_ABI_VERSION;
    uint32_t reserved = 0u;
    memcpy(bytes, &struct_size, sizeof(struct_size));
    memcpy(bytes + sizeof(size_t), &abi, sizeof(abi));
    memcpy(bytes + sizeof(size_t) + sizeof(uint32_t), &reserved,
           sizeof(reserved));
}

int qwv_abi_version(void) {
    return QWV_ABI_VERSION;
}

const char *qwv_version_string(void) {
    return QWV_VERSION_STRING;
}

int qwv_abi_check(unsigned expected_abi) {
    return expected_abi == QWV_ABI_VERSION ? QWV_STATUS_OK
                                           : QWV_STATUS_ERR_ABI_MISMATCH;
}

const char *qwv_status_name(int status) {
    switch (status) {
    case QWV_STATUS_OK: return "ok";
    case QWV_STATUS_ERR_INVALID_ARGUMENT: return "invalid_argument";
    case QWV_STATUS_ERR_OUT_OF_MEMORY: return "out_of_memory";
    case QWV_STATUS_ERR_IO: return "io";
    case QWV_STATUS_ERR_FORMAT: return "format";
    case QWV_STATUS_ERR_UNSUPPORTED: return "unsupported";
    case QWV_STATUS_ERR_DECODE: return "decode";
    case QWV_STATUS_ERR_EMPTY: return "empty";
    case QWV_STATUS_ERR_EXTERNAL_DECODER_REQUIRED:
        return "external_decoder_required";
    case QWV_STATUS_ERR_RESOURCE_LIMIT: return "resource_limit";
    case QWV_STATUS_ERR_CANCELLED: return "cancelled";
    case QWV_STATUS_ERR_SECURITY: return "security";
    case QWV_STATUS_ERR_INTERNAL: return "internal";
    case QWV_STATUS_ERR_ABI_MISMATCH: return "abi_mismatch";
    case QWV_STATUS_ERR_STRUCT_SIZE: return "struct_size";
    default: return "unknown";
    }
}

unsigned qwv_capabilities(void) {
    return QWV_CAP_RASTER_VIEW | QWV_CAP_RASTER_PRINT | QWV_CAP_RASTER_REGION |
           QWV_CAP_RASTER_TRUNCATE | QWV_CAP_CANCEL_IN_PROGRESS |
           QWV_CAP_CANCEL_PRE_START | QWV_CAP_CANCEL_IDEMPOTENT |
           QWV_CAP_CANCEL_STATE_QUERY | QWV_CAP_FONT_CONFIG |
           QWV_CAP_FONT_DIAGNOSTICS | QWV_CAP_TEXT_SNAPSHOT |
           QWV_CAP_TEXT_INTERACTION | QWV_CAP_READING_ORDER |
           QWV_CAP_PAGE_ANALYSIS;
}

/* ------------------------------------------------------------------ */
/* Font policy mapping                                                 */

static int qwv_font_options_to_view(const QwvFontOptions *options,
                                    QwPdfViewFontOptions *out_options,
                                    int *out_status) {
    int gate;
    if (!qwv_gate(options, sizeof(*options), 0u, &gate)) {
        *out_status = gate;
        return 0;
    }
    if ((options->flags & ~QWV_FONT_FLAGS_KNOWN) != 0u ||
        options->reserved2 != 0u ||
        (options->user_dir_count != 0u && options->user_dirs == NULL) ||
        (options->system_dir_count != 0u && options->system_dirs == NULL)) {
        *out_status = QWV_STATUS_ERR_INVALID_ARGUMENT;
        return 0;
    }
    memset(out_options, 0, sizeof(*out_options));
    out_options->struct_size = sizeof(*out_options);
    out_options->flags = options->flags;
    out_options->user_dir_count = options->user_dir_count;
    out_options->user_dirs = options->user_dirs;
    out_options->system_dir_count = options->system_dir_count;
    out_options->system_dirs = options->system_dirs;
    *out_status = QWV_STATUS_OK;
    return 1;
}

void qwv_font_options_init(QwvFontOptions *options) {
    if (options == NULL)
        return;
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->abi_version = QWV_ABI_VERSION;
    options->flags = QWV_FONT_DEFAULT;
}

void qwv_open_options_init(QwvOpenOptions *options) {
    if (options == NULL)
        return;
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->abi_version = QWV_ABI_VERSION;
    options->repair_level = 0;
}

int qwv_open_document(const char *utf8_path, const QwvOpenOptions *options,
                      void **out_doc) {
    QwPdfViewOptions view_options;
    QwPdfViewFontOptions view_fonts;
    QwPdfViewDoc *view_doc = NULL;
    QwStatus status;
    int gate;

    if (out_doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_doc = NULL;
    if (utf8_path == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    qw_pdf_view_options_init(&view_options);
    if (options != NULL) {
        if (!qwv_gate(options, sizeof(*options), 0u, &gate))
            return gate;
        if (options->flags != 0u || options->repair_level < 0 ||
            options->repair_level > 3)
            return QWV_STATUS_ERR_INVALID_ARGUMENT;
        view_options.password = options->password;
        view_options.repair_level = options->repair_level;
        if (options->fonts != NULL) {
            if (!qwv_font_options_to_view(options->fonts, &view_fonts, &gate))
                return gate;
        }
    }
    status = qw_pdf_view_open_file(utf8_path, &view_options, &view_doc, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    if (options != NULL && options->fonts != NULL) {
        status = qw_pdf_view_set_font_options(view_doc, &view_fonts, NULL);
        if (status != QW_STATUS_OK) {
            qw_pdf_view_close(view_doc);
            return (int)status;
        }
    }
    *out_doc = view_doc;
    return QWV_STATUS_OK;
}

void qwv_close(void *doc) {
    if (doc != NULL) {
        qw_glyph_cache_release();
        qw_pdf_view_close((QwPdfViewDoc *)doc);
    }
}

size_t qwv_document_bytes(const void *doc) {
    return qw_pdf_view_document_bytes((const QwPdfViewDoc *)doc);
}

size_t qwv_repair_count(const void *doc) {
    return qw_pdf_view_repair_count((const QwPdfViewDoc *)doc);
}

int qwv_unlock(void *doc, const char *password) {
    QwStatus status;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_unlock((QwPdfViewDoc *)doc, password, NULL);
    if (status == QW_STATUS_OK)
        qw_glyph_cache_release();
    return (int)status;
}

int qwv_lock_state(const void *doc) {
    if (doc == NULL)
        return -1;
    return (int)qw_pdf_view_lock_state((const QwPdfViewDoc *)doc);
}

int qwv_set_font_options(void *doc, const QwvFontOptions *options) {
    QwPdfViewFontOptions view_options;
    int gate;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    if (options == NULL) {
        qw_pdf_view_font_options_init(&view_options);
    } else if (!qwv_font_options_to_view(options, &view_options, &gate)) {
        return gate;
    }
    {
        QwStatus status = qw_pdf_view_set_font_options((QwPdfViewDoc *)doc,
                                                       &view_options, NULL);
        if (status == QW_STATUS_OK)
            qw_glyph_cache_release();
        return (int)status;
    }
}

int qwv_font_options(const void *doc, QwvFontOptions *out_options) {
    QwPdfViewFontOptions view_options;
    int gate;
    if (!qwv_gate(out_options, sizeof(*out_options), 0u, &gate))
        return gate;
    memset(out_options, 0, sizeof(*out_options));
    out_options->struct_size = sizeof(*out_options);
    out_options->abi_version = QWV_ABI_VERSION;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    qw_pdf_view_font_options_init(&view_options);
    if (qw_pdf_view_font_options((const QwPdfViewDoc *)doc, &view_options,
                                 NULL) != QW_STATUS_OK)
        return QWV_STATUS_ERR_INTERNAL;
    out_options->flags = view_options.flags;
    out_options->user_dir_count = view_options.user_dir_count;
    out_options->user_dirs = view_options.user_dirs;
    out_options->system_dir_count = view_options.system_dir_count;
    out_options->system_dirs = view_options.system_dirs;
    return QWV_STATUS_OK;
}

int qwv_refresh_fonts(void *doc) {
    QwStatus status;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_refresh_fonts((QwPdfViewDoc *)doc, NULL);
    if (status == QW_STATUS_OK)
        qw_glyph_cache_release();
    return (int)status;
}

int qwv_font_diagnostics(void *doc, size_t page_index,
                         QwvFontDiagnostic **out_items, size_t *out_count) {
    QwPdfViewFontDiagnostic *view_items = NULL;
    size_t view_count = 0u;
    QwvFontDiagnostic *items = NULL;
    size_t i;
    QwStatus status;

    if (out_items == NULL || out_count == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_items = NULL;
    *out_count = 0u;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_page_font_diagnostics(
        (const QwPdfViewDoc *)doc, page_index, &view_items, &view_count, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    if (view_count != 0u) {
        items = (QwvFontDiagnostic *)calloc(view_count, sizeof(*items));
        if (items == NULL) {
            qw_pdf_view_font_diagnostics_free(view_items, view_count);
            return QWV_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < view_count; ++i) {
            items[i].severity = view_items[i].severity;
            items[i].stage = view_items[i].stage;
            items[i].codepoint = view_items[i].codepoint;
            items[i].code = qwv_strdup(view_items[i].code);
            items[i].message = qwv_strdup(view_items[i].message);
            items[i].path = qwv_strdup(view_items[i].path);
            if (items[i].code == NULL || items[i].message == NULL ||
                (view_items[i].path != NULL && items[i].path == NULL)) {
                qwv_font_diagnostics_free(items, view_count);
                qw_pdf_view_font_diagnostics_free(view_items, view_count);
                return QWV_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    qw_pdf_view_font_diagnostics_free(view_items, view_count);
    *out_items = items;
    *out_count = view_count;
    return QWV_STATUS_OK;
}

void qwv_font_diagnostics_free(QwvFontDiagnostic *items, size_t count) {
    size_t i;
    if (items == NULL)
        return;
    for (i = 0u; i < count; ++i) {
        free(items[i].code);
        free(items[i].message);
        free(items[i].path);
    }
    free(items);
}

/* ------------------------------------------------------------------ */
/* Security and metadata                                               */

int qwv_security_info(void *doc, QwvSecurityInfo *out_info) {
    QwPdfViewSecurityInfo info;
    QwStatus status;
    int gate;
    if (!qwv_gate(out_info, sizeof(*out_info), 0u, &gate))
        return gate;
    memset(out_info, 0, sizeof(*out_info));
    qwv_set_gate(out_info, sizeof(*out_info));
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_view_security_info((const QwPdfViewDoc *)doc, &info);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_info->encryption = (QwvEncryption)info.encryption;
    out_info->lock_state = (QwvLockState)info.lock_state;
    out_info->print_permission = (QwvPrintPermission)info.print_permission;
    out_info->session = (QwvSession)info.session;
    return QWV_STATUS_OK;
}

static void qwv_metadata_defaults(QwvMetadataInfo *info) {
    info->info_state = QWV_METADATA_INFO_UNAVAILABLE;
    info->title_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->author_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->subject_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->keywords_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->creator_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->producer_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->created_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->modified_state = QWV_METADATA_FIELD_UNAVAILABLE;
    info->title = NULL;
    info->author = NULL;
    info->subject = NULL;
    info->keywords = NULL;
    info->creator = NULL;
    info->producer = NULL;
    info->created = NULL;
    info->modified = NULL;
}

void qwv_metadata_free(QwvMetadataInfo *info) {
    int gate;
    if (!qwv_gate(info, sizeof(*info), 0u, &gate))
        return;
    free(info->title);
    free(info->author);
    free(info->subject);
    free(info->keywords);
    free(info->creator);
    free(info->producer);
    free(info->created);
    free(info->modified);
    info->title = NULL;
    info->author = NULL;
    info->subject = NULL;
    info->keywords = NULL;
    info->creator = NULL;
    info->producer = NULL;
    info->created = NULL;
    info->modified = NULL;
}

int qwv_metadata_info(void *doc, QwvMetadataInfo *out_info) {
    QwPdfViewMetadata metadata;
    QwStatus status;
    int gate;
    int failed = 0;

    if (!qwv_gate(out_info, sizeof(*out_info), 0u, &gate))
        return gate;
    memset(out_info, 0, sizeof(*out_info));
    qwv_set_gate(out_info, sizeof(*out_info));
    qwv_metadata_defaults(out_info);
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&metadata, 0, sizeof(metadata));
    metadata.struct_size = sizeof(metadata);
    status = qw_pdf_view_metadata((const QwPdfViewDoc *)doc, &metadata);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_info->info_state = (QwvMetadataInfoState)metadata.info_state;
    out_info->title_state = (QwvMetadataFieldState)metadata.title_state;
    out_info->author_state = (QwvMetadataFieldState)metadata.author_state;
    out_info->subject_state = (QwvMetadataFieldState)metadata.subject_state;
    out_info->keywords_state = (QwvMetadataFieldState)metadata.keywords_state;
    out_info->creator_state = (QwvMetadataFieldState)metadata.creator_state;
    out_info->producer_state = (QwvMetadataFieldState)metadata.producer_state;
    out_info->created_state = (QwvMetadataFieldState)metadata.created_state;
    out_info->modified_state = (QwvMetadataFieldState)metadata.modified_state;
    out_info->title = qwv_strdup(metadata.title);
    out_info->author = qwv_strdup(metadata.author);
    out_info->subject = qwv_strdup(metadata.subject);
    out_info->keywords = qwv_strdup(metadata.keywords);
    out_info->creator = qwv_strdup(metadata.creator);
    out_info->producer = qwv_strdup(metadata.producer);
    out_info->created = qwv_strdup(metadata.created);
    out_info->modified = qwv_strdup(metadata.modified);
    if ((metadata.title != NULL && out_info->title == NULL) ||
        (metadata.author != NULL && out_info->author == NULL) ||
        (metadata.subject != NULL && out_info->subject == NULL) ||
        (metadata.keywords != NULL && out_info->keywords == NULL) ||
        (metadata.creator != NULL && out_info->creator == NULL) ||
        (metadata.producer != NULL && out_info->producer == NULL) ||
        (metadata.created != NULL && out_info->created == NULL) ||
        (metadata.modified != NULL && out_info->modified == NULL))
        failed = 1;
    if (failed) {
        qwv_metadata_free(out_info);
        qwv_metadata_defaults(out_info);
        return QWV_STATUS_ERR_OUT_OF_MEMORY;
    }
    return QWV_STATUS_OK;
}

/* ------------------------------------------------------------------ */
/* Page geometry, preferences, labels, outline, content flags, analysis */

int qwv_page_count(void *doc, size_t *out_count) {
    if (doc == NULL || out_count == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_count = qw_pdf_view_page_count((const QwPdfViewDoc *)doc);
    return QWV_STATUS_OK;
}

int qwv_page_geometry(const void *doc, size_t index, QwvPageInfo *out_info) {
    QwPdfViewPageInfo info;
    QwStatus status;
    int gate;
    if (!qwv_gate(out_info, sizeof(*out_info), 0u, &gate))
        return gate;
    memset(out_info, 0, sizeof(*out_info));
    qwv_set_gate(out_info, sizeof(*out_info));
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_view_page_info((const QwPdfViewDoc *)doc, index, &info);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_info->index = info.index;
    out_info->media_x0 = info.media_box.x0;
    out_info->media_y0 = info.media_box.y0;
    out_info->media_x1 = info.media_box.x1;
    out_info->media_y1 = info.media_box.y1;
    out_info->crop_x0 = info.crop_box.x0;
    out_info->crop_y0 = info.crop_box.y0;
    out_info->crop_x1 = info.crop_box.x1;
    out_info->crop_y1 = info.crop_box.y1;
    out_info->has_crop_box = info.has_crop_box;
    out_info->rotation = info.rotation;
    out_info->width = info.width;
    out_info->height = info.height;
    out_info->user_unit = info.user_unit;
    return QWV_STATUS_OK;
}

int qwv_view_preferences(void *doc, QwvViewPreferences *out_prefs) {
    QwPdfViewPreferences prefs;
    QwStatus status;
    int gate;
    if (!qwv_gate(out_prefs, sizeof(*out_prefs), 0u, &gate))
        return gate;
    memset(out_prefs, 0, sizeof(*out_prefs));
    qwv_set_gate(out_prefs, sizeof(*out_prefs));
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&prefs, 0, sizeof(prefs));
    status = qw_pdf_view_preferences((const QwPdfViewDoc *)doc, &prefs);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_prefs->hide_toolbar = prefs.hide_toolbar;
    out_prefs->hide_menubar = prefs.hide_menubar;
    out_prefs->hide_window_ui = prefs.hide_window_ui;
    out_prefs->fit_window = prefs.fit_window;
    out_prefs->display_doc_title = prefs.display_doc_title;
    out_prefs->direction = prefs.direction;
    out_prefs->print_scaling_none = prefs.print_scaling_none;
    return QWV_STATUS_OK;
}

void qwv_page_labels_free(QwvPageLabelRange *ranges, size_t count) {
    size_t i;
    if (ranges == NULL)
        return;
    for (i = 0u; i < count; ++i)
        free(ranges[i].prefix);
    free(ranges);
}

int qwv_page_labels(void *doc, QwvPageLabelRange **out_ranges,
                    size_t *out_count) {
    QwPdfViewPageLabel *items = NULL;
    QwvPageLabelRange *ranges = NULL;
    size_t count = 0u;
    size_t i;
    QwStatus status;

    if (out_ranges == NULL || out_count == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_ranges = NULL;
    *out_count = 0u;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_page_labels((const QwPdfViewDoc *)doc, &items, &count);
    if (status != QW_STATUS_OK)
        return (int)status;
    if (count == 0u) {
        qw_pdf_view_page_labels_free(items, count);
        return QWV_STATUS_OK;
    }
    ranges = (QwvPageLabelRange *)calloc(count, sizeof(*ranges));
    if (ranges == NULL) {
        qw_pdf_view_page_labels_free(items, count);
        return QWV_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (i = 0u; i < count; ++i) {
        ranges[i].start_page = items[i].start_page;
        ranges[i].style = items[i].style;
        ranges[i].start_number = items[i].start_number;
        ranges[i].prefix =
            qwv_strdup(items[i].prefix != NULL ? items[i].prefix : "");
        if (ranges[i].prefix == NULL) {
            qwv_page_labels_free(ranges, count);
            qw_pdf_view_page_labels_free(items, count);
            return QWV_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    qw_pdf_view_page_labels_free(items, count);
    *out_ranges = ranges;
    *out_count = count;
    return QWV_STATUS_OK;
}

static size_t qwv_outline_count(const QwPdfViewOutlineItem *items,
                                size_t count) {
    size_t total = count;
    size_t i;
    for (i = 0u; i < count; i++)
        total += qwv_outline_count(items[i].children, items[i].child_count);
    return total;
}

static size_t qwv_outline_fill(const QwPdfViewOutlineItem *items, size_t count,
                               int depth, QwvOutlineEntry *out, size_t pos) {
    size_t i;
    for (i = 0u; i < count; i++) {
        out[pos].title = qwv_strdup(items[i].title);
        out[pos].page_index = items[i].page_index;
        out[pos].depth = depth;
        out[pos].has_destination = items[i].has_destination;
        out[pos].has_xy = items[i].has_xy;
        out[pos].x = items[i].x;
        out[pos].y = items[i].y;
        pos++;
        if (items[i].child_count > 0u)
            pos = qwv_outline_fill(items[i].children, items[i].child_count,
                                   depth + 1, out, pos);
    }
    return pos;
}

int qwv_outline(void *doc, QwvOutlineEntry **out_entries,
                size_t *out_count) {
    QwPdfViewOutlineItem *items = NULL;
    QwvOutlineEntry *entries;
    size_t count = 0u;
    size_t total;
    QwStatus status;

    if (doc == NULL || out_entries == NULL || out_count == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_entries = NULL;
    *out_count = 0u;
    status = qw_pdf_view_outline((const QwPdfViewDoc *)doc, &items, &count);
    if (status != QW_STATUS_OK)
        return (int)status;
    if (count == 0u) {
        qw_pdf_view_outline_free(items, count);
        return QWV_STATUS_OK;
    }
    total = qwv_outline_count(items, count);
    entries = (QwvOutlineEntry *)calloc(total, sizeof(*entries));
    if (entries == NULL) {
        qw_pdf_view_outline_free(items, count);
        return QWV_STATUS_ERR_OUT_OF_MEMORY;
    }
    qwv_outline_fill(items, count, 0, entries, 0);
    qw_pdf_view_outline_free(items, count);
    *out_entries = entries;
    *out_count = total;
    return QWV_STATUS_OK;
}

void qwv_outline_free(QwvOutlineEntry *entries, size_t count) {
    size_t i;
    if (entries == NULL)
        return;
    for (i = 0u; i < count; i++)
        free(entries[i].title);
    free(entries);
}

int qwv_page_content_flags(void *doc, size_t index,
                           QwvPageContentFlags *out_flags) {
    QwPdfViewPageContentFlags view;
    QwStatus status;
    int gate;
    if (!qwv_gate(out_flags, sizeof(*out_flags), 0u, &gate))
        return gate;
    memset(out_flags, 0, sizeof(*out_flags));
    qwv_set_gate(out_flags, sizeof(*out_flags));
    out_flags->has_text = -1;
    out_flags->has_visible_text = -1;
    out_flags->has_searchable_text = -1;
    out_flags->has_transparency = -1;
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&view, 0, sizeof(view));
    view.struct_size = sizeof(view);
    status = qw_pdf_view_page_content_flags((const QwPdfViewDoc *)doc, index,
                                            &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_flags->has_text = view.has_text;
    out_flags->has_visible_text = view.has_visible_text;
    out_flags->has_searchable_text = view.has_searchable_text;
    out_flags->has_transparency = view.has_transparency;
    out_flags->unknown_reason = view.unknown_reason;
    return QWV_STATUS_OK;
}

int qwv_page_analysis(void *doc, size_t index,
                      QwvPageAnalysis *out_analysis) {
    QwPdfPageAnalysisInfo info;
    QwStatus status;
    int gate;
    if (!qwv_gate(out_analysis, sizeof(*out_analysis), 0u, &gate))
        return gate;
    memset(out_analysis, 0, sizeof(*out_analysis));
    qwv_set_gate(out_analysis, sizeof(*out_analysis));
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_view_page_analysis((const QwPdfViewDoc *)doc, index,
                                       &info, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_analysis->page_index = info.page_index;
    out_analysis->page_count = info.page_count;
    out_analysis->page_class = (QwvPageClass)info.page_class;
    out_analysis->confidence = (QwvPageConfidence)info.confidence;
    out_analysis->flags = info.flags;
    out_analysis->flags2 = info.flags2;
    out_analysis->cluster_count = info.cluster_count;
    out_analysis->visible_cluster_count = info.visible_cluster_count;
    out_analysis->hidden_cluster_count = info.hidden_cluster_count;
    out_analysis->unknown_cluster_count = info.unknown_cluster_count;
    out_analysis->blank_cluster_count = info.blank_cluster_count;
    out_analysis->unmapped_cluster_count = info.unmapped_cluster_count;
    out_analysis->glyphless_cluster_count = info.glyphless_cluster_count;
    out_analysis->type3_cluster_count = info.type3_cluster_count;
    out_analysis->tr_hidden_cluster_count = info.tr_hidden_cluster_count;
    out_analysis->color_hidden_cluster_count =
        info.color_hidden_cluster_count;
    out_analysis->alpha_hidden_cluster_count =
        info.alpha_hidden_cluster_count;
    out_analysis->geometry_hidden_cluster_count =
        info.geometry_hidden_cluster_count;
    out_analysis->layer_hidden_cluster_count =
        info.layer_hidden_cluster_count;
    out_analysis->covered_hidden_cluster_count =
        info.covered_hidden_cluster_count;
    out_analysis->tiny_or_zero_cluster_count =
        info.tiny_or_zero_cluster_count;
    out_analysis->visible_overlap_cluster_count =
        info.visible_overlap_cluster_count;
    out_analysis->hidden_duplicate_cluster_count =
        info.hidden_duplicate_cluster_count;
    out_analysis->duplicate_group_count = info.duplicate_group_count;
    out_analysis->actual_text_span_count = info.actual_text_span_count;
    out_analysis->marked_content_count = info.marked_content_count;
    out_analysis->mcid_count = info.mcid_count;
    out_analysis->struct_element_count = info.struct_element_count;
    out_analysis->conflict_count = info.conflict_count;
    out_analysis->image_count = info.image_count;
    out_analysis->page_covering_image_count =
        info.page_covering_image_count;
    out_analysis->visible_text_bytes = info.visible_text_bytes;
    out_analysis->hidden_text_bytes = info.hidden_text_bytes;
    out_analysis->ocr_text_bytes = info.ocr_text_bytes;
    out_analysis->unknown_text_bytes = info.unknown_text_bytes;
    out_analysis->searchable_text_bytes = info.searchable_text_bytes;
    out_analysis->all_text_bytes = info.all_text_bytes;
    out_analysis->page_image_coverage = info.page_image_coverage;
    out_analysis->diagnostic_count = info.diagnostic_count;
    return QWV_STATUS_OK;
}

/* ------------------------------------------------------------------ */
/* Raster and cancellation                                             */

static int qwv_display_rect_to_viewport(const QwPdfViewPageInfo *info,
                                        double x, double y, double width,
                                        double height,
                                        QwPdfRasterOptions *options) {
    const QwPdfViewBox *box = &info->crop_box;
    double uu = info->user_unit > 0.0 ? info->user_unit : 1.0;
    double page_w = info->width;
    double page_h = info->height;
    double x0, x1, y0, y1, sx0, sx1, sy0, sy1, ux0, uy0, ux1, uy1;

    if (!isfinite(x) || !isfinite(y) || !isfinite(width) ||
        !isfinite(height) || !(width > 0.0) || !(height > 0.0) ||
        !(page_w > 0.0) || !(page_h > 0.0))
        return 0;
    x0 = x > 0.0 ? x : 0.0;
    y0 = y > 0.0 ? y : 0.0;
    x1 = x + width < page_w ? x + width : page_w;
    y1 = y + height < page_h ? y + height : page_h;
    if (!(x1 > x0) || !(y1 > y0))
        return 0;
    sy0 = (page_h - y1) / uu;
    sy1 = (page_h - y0) / uu;
    sx0 = x0 / uu;
    sx1 = x1 / uu;
    switch (info->rotation) {
    case 90:
        ux0 = box->x1 - sy1; ux1 = box->x1 - sy0;
        uy0 = box->y0 + sx0; uy1 = box->y0 + sx1;
        break;
    case 180:
        ux0 = box->x1 - sx1; ux1 = box->x1 - sx0;
        uy0 = box->y1 - sy1; uy1 = box->y1 - sy0;
        break;
    case 270:
        ux0 = box->x0 + sy0; ux1 = box->x0 + sy1;
        uy0 = box->y1 - sx1; uy1 = box->y1 - sx0;
        break;
    case 0:
        ux0 = box->x0 + sx0; ux1 = box->x0 + sx1;
        uy0 = box->y0 + sy0; uy1 = box->y0 + sy1;
        break;
    default:
        return 0;
    }
    options->has_viewport = 1;
    options->viewport_x0 = ux0;
    options->viewport_y0 = uy0;
    options->viewport_x1 = ux1;
    options->viewport_y1 = uy1;
    return 1;
}

int qwv_raster(void *doc, size_t page_index, const QwvRasterRequest *request,
               QwvRasterReport *out_report) {
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfRasterDiagnostics diagnostics;
    QwPdfViewCancel *previous = NULL;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwPdfPurpose purpose = QW_PDF_PURPOSE_VIEW;
    size_t max_pixels = 0u;
    double scale = 1.0;
    int allow_truncated = 0;
    int has_region = 0;
    double region_x = 0.0, region_y = 0.0, region_w = 0.0, region_h = 0.0;
    uint64_t operation_id = 0u;
    QwStatus status;
    int gate;

    if (out_report == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    if (!qwv_gate(out_report, sizeof(*out_report), 0u, &gate))
        return gate;
    memset(out_report, 0, sizeof(*out_report));
    qwv_set_gate(out_report, sizeof(*out_report));
    if (request != NULL) {
        if (!qwv_gate(request, sizeof(*request), 0u, &gate))
            return gate;
        if (request->reserved2 != 0u ||
            (request->flags & ~QWV_RASTER_FLAG_ALLOW_TRUNCATED) != 0u ||
            (request->purpose != QWV_RASTER_PURPOSE_VIEW &&
             request->purpose != QWV_RASTER_PURPOSE_PRINT) ||
            !isfinite(request->scale) || !(request->scale > 0.0) ||
            (request->has_region != 0 && request->has_region != 1))
            return QWV_STATUS_ERR_INVALID_ARGUMENT;
        if (request->has_region == 0 &&
            (request->region_x != 0.0 || request->region_y != 0.0 ||
             request->region_width != 0.0 || request->region_height != 0.0))
            return QWV_STATUS_ERR_INVALID_ARGUMENT;
        purpose = (QwPdfPurpose)request->purpose;
        scale = request->scale;
        max_pixels = request->max_pixels;
        allow_truncated =
            (request->flags & QWV_RASTER_FLAG_ALLOW_TRUNCATED) != 0u;
        has_region = request->has_region;
        region_x = request->region_x;
        region_y = request->region_y;
        region_w = request->region_width;
        region_h = request->region_height;
        operation_id = request->operation_id;
    }
    if (doc == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    if (operation_id != 0u) {
        op = (QwPdfViewOpId)operation_id;
        status = qw_pdf_view_op_enter(op, &previous);
        if (status != QW_STATUS_OK)
            return (int)status;
    }
    status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) {
        if (operation_id != 0u)
            qw_pdf_view_op_leave(op, previous, status);
        return (int)status;
    }
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;
    options.allow_truncated = allow_truncated;
    if (purpose == QW_PDF_PURPOSE_PRINT) {
        QwPdfViewSecurityInfo security;
        memset(&security, 0, sizeof(security));
        security.struct_size = sizeof(security);
        status = qw_pdf_view_security_info((const QwPdfViewDoc *)doc,
                                            &security);
        if (status == QW_STATUS_OK &&
            security.print_permission !=
                QW_PDF_VIEW_PRINT_PERMISSION_ALLOWED &&
            security.print_permission !=
                QW_PDF_VIEW_PRINT_PERMISSION_REDUCED_QUALITY)
            status = QW_STATUS_ERR_SECURITY;
        if (status != QW_STATUS_OK) {
            if (operation_id != 0u)
                qw_pdf_view_op_leave(op, previous, status);
            return (int)status;
        }
    }
    if (has_region) {
        QwPdfViewPageInfo info;
        memset(&info, 0, sizeof(info));
        info.struct_size = sizeof(info);
        status = qw_pdf_view_page_info((const QwPdfViewDoc *)doc, page_index,
                                       &info);
        if (status == QW_STATUS_OK &&
            !qwv_display_rect_to_viewport(&info, region_x, region_y, region_w,
                                          region_h, &options))
            status = QW_STATUS_ERR_INVALID_ARGUMENT;
        if (status != QW_STATUS_OK) {
            if (operation_id != 0u)
                qw_pdf_view_op_leave(op, previous, status);
            return (int)status;
        }
    }
    memset(&image, 0, sizeof(image));
    memset(&diagnostics, 0, sizeof(diagnostics));
    status = qw_pdf_raster_page_for_purpose((const QwPdfViewDoc *)doc,
                                            page_index, purpose, &options,
                                            &image, &diagnostics);
    if (operation_id != 0u)
        qw_pdf_view_op_leave(op, previous, status);
    if (status != QW_STATUS_OK) {
        qw_pdf_raster_image_free(&image);
        memset(out_report, 0, sizeof(*out_report));
        qwv_set_gate(out_report, sizeof(*out_report));
        return (int)status;
    }
    out_report->purpose = (QwvRasterPurpose)purpose;
    out_report->flags = image.truncated ? QWV_RASTER_REPORT_FLAG_TRUNCATED : 0u;
    out_report->pixels = image.pixels;
    out_report->width = image.width;
    out_report->height = image.height;
    out_report->bytes = image.bytes;
    out_report->ops_applied = image.ops_applied;
    out_report->ops_skipped = image.ops_skipped;
    out_report->coverage = qw_pdf_raster_diagnostic_coverage();
    out_report->annotations_missing_appearance =
        diagnostics.annotations_missing_appearance;
    out_report->widgets_missing_appearance =
        diagnostics.widgets_missing_appearance;
    out_report->needs_appearances = diagnostics.needs_appearances;
    return QWV_STATUS_OK;
}

void qwv_raster_free(QwvRasterReport *report) {
    if (report == NULL)
        return;
    free(report->pixels);
    memset(report, 0, sizeof(*report));
    qwv_set_gate(report, sizeof(*report));
}

int qwv_operation_open(uint64_t *out_operation_id) {
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwStatus status;
    if (out_operation_id == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_operation_id = 0u;
    status = qw_pdf_view_op_open(&op);
    if (status == QW_STATUS_OK)
        *out_operation_id = (uint64_t)op;
    return (int)status;
}

int qwv_operation_cancel(uint64_t operation_id) {
    return qw_pdf_view_op_cancel((QwPdfViewOpId)operation_id);
}

int qwv_operation_state(uint64_t operation_id, int *out_state,
                        int *out_status) {
    return qw_pdf_view_op_state((QwPdfViewOpId)operation_id, out_state,
                                out_status);
}

int qwv_operation_release(uint64_t operation_id) {
    return qw_pdf_view_op_release((QwPdfViewOpId)operation_id);
}
