/*
 * PDF view handles: lifetime, page geometry and the encryption state machine.
 *
 * The parser lives in quirewise-pdf; this translation unit owns the handle,
 * the arena that backs one parse, the snapshots charged to that handle and
 * the reopen path used by unlock. Page resources and drawing helpers live in
 * the sibling view units.
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static atomic_uint_fast64_t qw_pdf_view_next_serial = 1u;

/* Only list mutations take this lock. The caller owns each token until
 * unwatch returns, even when destruction has already unlinked it. */
struct QwPdfViewReleaseWatch {
    QwPdfViewReleaseWatch **link;
    QwPdfViewReleaseWatch *next;
    void (*notify)(void *);
    void *context;
    atomic_int running;
};

static atomic_flag watch_lock = ATOMIC_FLAG_INIT;

static void watch_enter(void) {
    while (atomic_flag_test_and_set_explicit(&watch_lock, memory_order_acquire)) {}
}

static void watch_leave(void) {
    atomic_flag_clear_explicit(&watch_lock, memory_order_release);
}

static void watch_unlink(QwPdfViewReleaseWatch *watch) {
    if (watch->link == NULL) return;
    *watch->link = watch->next;
    if (watch->next != NULL) watch->next->link = watch->link;
    watch->link = NULL;
    watch->next = NULL;
}

QwPdfViewReleaseWatch *qw_pdf_view_watch_release(
    const QwPdfViewDoc *doc, void (*notify)(void *), void *context) {
    QwPdfViewReleaseWatch *watch;
    if (doc == NULL || notify == NULL) return NULL;
    watch = (QwPdfViewReleaseWatch *)malloc(sizeof(*watch));
    if (watch == NULL) return NULL;
    watch->notify = notify;
    watch->context = context;
    atomic_init(&watch->running, 0);
    /* Handle lifetime metadata is mutable even for read-only consumers. */
    watch->link = &((QwPdfViewDoc *)doc)->release_watches;
    watch_enter();
    watch->next = *watch->link;
    if (watch->next != NULL) watch->next->link = &watch->next;
    *watch->link = watch;
    watch_leave();
    return watch;
}

void qw_pdf_view_unwatch_release(QwPdfViewReleaseWatch *watch) {
    if (watch == NULL) return;
    watch_enter();
    watch_unlink(watch);
    watch_leave();
    while (atomic_load_explicit(&watch->running, memory_order_acquire)) {}
    free(watch);
}

static void notify_release(QwPdfViewDoc *doc) {
    for (;;) {
        QwPdfViewReleaseWatch *watch;
        watch_enter();
        watch = doc->release_watches;
        if (watch != NULL) {
            watch_unlink(watch);
            atomic_store_explicit(&watch->running, 1, memory_order_relaxed);
        }
        watch_leave();
        if (watch == NULL) return;
        watch->notify(watch->context);
        /* This store transfers the token back to a concurrent unwatch. */
        atomic_store_explicit(&watch->running, 0, memory_order_release);
    }
}

static QwStatus qw_pdf_view_parse(QwPdfViewDoc *doc, const char *password) {
    QwSource source;
    QwPdfDocument *document = NULL;
    QwReport *report = NULL;
    QwStatus status;

    if (qw_source_memory(doc->bytes, doc->size, &source) != QW_STATUS_OK) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (doc->repair_level > QW_REPAIR_NONE) {
        report = qw_report_create();
        if (report == NULL) {
            qw_source_close(&source);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    status = qw_pdf_open_ex(&source, &doc->limits, doc->repair_level,
                            password, 1, doc->arena, &document, report);
    qw_source_close(&source);
    if (status == QW_STATUS_OK && report != NULL) {
        /* The parser borrows the report. Keep only the opening snapshot. */
        doc->repair_count = qw_report_repair_action_count(report);
        document->report = NULL;
    }
    qw_report_destroy(report);
    if (status != QW_STATUS_OK) {
        return status;
    }
    doc->document = document;
    if (qw_pdf_is_encrypted(document) && !qw_pdf_crypt_ready(document)) {
        doc->lock = password != NULL && password[0] != '\0'
                        ? QW_PDF_VIEW_WRONG_PASSWORD
                        : QW_PDF_VIEW_LOCKED;
        qw_pdf_view_metadata_load(doc);
        return QW_STATUS_OK;
    }
    doc->lock = QW_PDF_VIEW_UNLOCKED;
    qw_pdf_view_metadata_load(doc);
    return QW_STATUS_OK;
}

static void qw_pdf_view_destroy(QwPdfViewDoc *doc);

/* Drops the font program cache. The program bytes live in the arena and go
 * away with it; only the malloc-owned nodes are released here, so call this
 * before destroying or replacing the arena. */
static void qw_pdf_view_font_programs_clear(QwPdfViewDoc *doc) {
    struct QwPdfViewFontProgramCache *node;

    if (doc == NULL) {
        return;
    }
    node = doc->font_programs;
    while (node != NULL) {
        struct QwPdfViewFontProgramCache *next = node->next;
        free(node);
        node = next;
    }
    doc->font_programs = NULL;
}

QwPdfViewDoc *qw_pdf_view_retain(QwPdfViewDoc *doc) {
    if (doc != NULL) {
        (void)atomic_fetch_add_explicit(&doc->refcount, 1,
                                        memory_order_relaxed);
    }
    return doc;
}

void qw_pdf_view_release(QwPdfViewDoc *doc) {
    int previous;
    if (doc == NULL) {
        return;
    }
    previous = atomic_fetch_sub_explicit(&doc->refcount, 1,
                                         memory_order_acq_rel);
    if (previous == 1) {
        qw_pdf_view_destroy(doc);
    }
}

static void qw_pdf_view_destroy(QwPdfViewDoc *doc) {
    if (doc == NULL) {
        return;
    }
    notify_release(doc);
    qw_pdf_view_font_config_clear(doc);
    qw_pdf_view_font_programs_clear(doc);
    if (doc->arena != NULL) {
        qw_pdf_close(doc->document);
        qw_arena_destroy(doc->arena);
    }
    free(doc);
}

int qw_pdf_view_budget_ok(const QwPdfViewDoc *doc, size_t extra) {
    uint64_t limit = doc->limits.max_memory;
    if (limit == 0u) {
        return 1;
    }
    return (uint64_t)atomic_load_explicit(&doc->allocated,
                                          memory_order_relaxed) +
               (uint64_t)extra <=
           limit;
}

void qw_pdf_view_budget_charge(QwPdfViewDoc *doc, size_t bytes) {
    (void)atomic_fetch_add_explicit(&doc->allocated, bytes,
                                    memory_order_relaxed);
}

void qw_pdf_view_budget_release(QwPdfViewDoc *doc, size_t bytes) {
    if (doc == NULL) {
        return;
    }
    (void)atomic_fetch_sub_explicit(&doc->allocated, bytes,
                                    memory_order_relaxed);
}

static void qw_pdf_view_record_error(QwPdfViewDoc *doc, QwStatus status,
                                     const char *code, const char *message,
                                     QwError *error) {
    qw_error_set(&doc->error, status, code, message);
    if (error != NULL) {
        *error = doc->error;
    }
}

static QwStatus qw_pdf_view_open_owned(uint8_t *bytes, size_t size,
                                       const QwPdfViewOptions *options,
                                       QwPdfViewDoc **out_doc, QwError *error) {
    QwPdfViewDoc *doc;
    QwStatus status;

    if (bytes == NULL || size == 0u || out_doc == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL && options->limits.max_bytes != 0u &&
        (uint64_t)size > options->limits.max_bytes) {
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    *out_doc = NULL;
    doc = (QwPdfViewDoc *)calloc(1u, sizeof(*doc));
    if (doc == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_error_clear(&doc->error);
    doc->serial = atomic_fetch_add_explicit(&qw_pdf_view_next_serial, 1u,
                                            memory_order_relaxed);
    atomic_init(&doc->refcount, 1);
    atomic_init(&doc->allocated, 0u);
    qw_limits_init(&doc->limits);
    doc->font_flags = QW_PDF_VIEW_FONT_DEFAULT;
    if (options != NULL) {
        doc->limits = options->limits;
        doc->repair_level = options->repair_level;
    }
    qw_limits_apply_defaults(&doc->limits);
    doc->arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (doc->arena == NULL) {
        free(doc);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    doc->bytes = (uint8_t *)qw_arena_alloc(doc->arena, size, 1);
    if (doc->bytes == NULL) {
        qw_pdf_view_destroy(doc);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(doc->bytes, bytes, size);
    doc->size = size;

    status = qw_pdf_view_parse(doc, options != NULL ? options->password : NULL);
    if (status != QW_STATUS_OK) {
        qw_error_set(error, status, "pdf/open_failed", "cannot open the PDF");
        qw_pdf_view_destroy(doc);
        return status;
    }
    *out_doc = doc;
    return QW_STATUS_OK;
}

void qw_pdf_view_options_init(QwPdfViewOptions *options) {
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    qw_limits_init(&options->limits);
}

void qw_pdf_view_font_options_init(QwPdfViewFontOptions *options) {
    if (options == NULL) {
        return;
    }
    memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->flags = QW_PDF_VIEW_FONT_DEFAULT;
}

void qw_pdf_view_font_config_clear(QwPdfViewDoc *doc) {
    size_t i;
    if (doc == NULL) {
        return;
    }
    for (i = 0u; i < doc->font_user_dir_count; ++i)
        free(doc->font_user_dirs[i]);
    free(doc->font_user_dirs);
    for (i = 0u; i < doc->font_system_dir_count; ++i)
        free(doc->font_system_dirs[i]);
    free(doc->font_system_dirs);
    doc->font_user_dirs = NULL;
    doc->font_user_dir_count = 0u;
    doc->font_system_dirs = NULL;
    doc->font_system_dir_count = 0u;
    doc->font_flags = QW_PDF_VIEW_FONT_DEFAULT;
}

static char **qw_pdf_view_copy_dirs(const char *const *dirs, size_t count) {
    char **copy;
    size_t i;
    if (count == 0u)
        return NULL;
    if (dirs == NULL || count > 256u)
        return NULL;
    copy = (char **)calloc(count, sizeof(*copy));
    if (copy == NULL)
        return NULL;
    for (i = 0u; i < count; ++i) {
        if (dirs[i] == NULL || dirs[i][0] == '\0') {
            while (i > 0u)
                free(copy[--i]);
            free(copy);
            return NULL;
        }
        copy[i] = qw_pdf_view_strdup(dirs[i]);
        if (copy[i] == NULL) {
            while (i > 0u)
                free(copy[--i]);
            free(copy);
            return NULL;
        }
    }
    return copy;
}

QwStatus qw_pdf_view_set_font_options(QwPdfViewDoc *doc,
                                      const QwPdfViewFontOptions *options,
                                      QwError *error) {
    char **user_dirs = NULL;
    char **system_dirs = NULL;
    size_t user_count = 0u;
    size_t system_count = 0u;
    uint32_t flags = QW_PDF_VIEW_FONT_DEFAULT;
    size_t i;

    if (doc == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "a document handle is required");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (options != NULL) {
        if (options->struct_size != sizeof(*options) ||
            (options->flags & ~QW_PDF_VIEW_FONT_FLAGS_KNOWN) != 0u ||
            options->reserved != 0u) {
            if (error != NULL)
                qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             "pdf/view/invalid_argument",
                             "invalid font options");
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        flags = options->flags;
        user_count = options->user_dir_count;
        system_count = options->system_dir_count;
        if (user_count != 0u) {
            if (options->user_dirs == NULL) {
                if (error != NULL)
                    qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                                 "pdf/view/invalid_argument",
                                 "user_dirs is required when user_dir_count > 0");
                return QW_STATUS_ERR_INVALID_ARGUMENT;
            }
            user_dirs = qw_pdf_view_copy_dirs(options->user_dirs, user_count);
            if (user_dirs == NULL) {
                if (error != NULL)
                    qw_error_set(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "pdf/view/out_of_memory",
                                 "cannot copy user font directories");
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
        if (system_count != 0u) {
            if (options->system_dirs == NULL) {
                for (i = 0u; i < user_count; ++i)
                    free(user_dirs[i]);
                free(user_dirs);
                if (error != NULL)
                    qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                                 "pdf/view/invalid_argument",
                                 "system_dirs is required when system_dir_count > 0");
                return QW_STATUS_ERR_INVALID_ARGUMENT;
            }
            system_dirs = qw_pdf_view_copy_dirs(options->system_dirs,
                                                system_count);
            if (system_dirs == NULL) {
                for (i = 0u; i < user_count; ++i)
                    free(user_dirs[i]);
                free(user_dirs);
                if (error != NULL)
                    qw_error_set(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "pdf/view/out_of_memory",
                                 "cannot copy system font directories");
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    qw_pdf_view_font_config_clear(doc);
    doc->font_flags = flags;
    doc->font_user_dirs = user_dirs;
    doc->font_user_dir_count = user_count;
    doc->font_system_dirs = system_dirs;
    doc->font_system_dir_count = system_count;
    if (doc->document != NULL)
        qw_pdf_clear_font_cache(doc->document);
    qw_error_clear(&doc->error);
    if (error != NULL)
        qw_error_clear(error);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_font_options(const QwPdfViewDoc *doc,
                                  QwPdfViewFontOptions *out_options,
                                  QwError *error) {
    if (out_options == NULL || out_options->struct_size != sizeof(*out_options)) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "out_options must be initialised with its size");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "a document handle is required");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_options, 0, sizeof(*out_options));
    out_options->struct_size = sizeof(*out_options);
    out_options->flags = doc->font_flags;
    out_options->user_dir_count = doc->font_user_dir_count;
    out_options->user_dirs =
        doc->font_user_dir_count != 0u ? (const char *const *)doc->font_user_dirs
                                       : NULL;
    out_options->system_dir_count = doc->font_system_dir_count;
    out_options->system_dirs =
        doc->font_system_dir_count != 0u
            ? (const char *const *)doc->font_system_dirs
            : NULL;
    if (error != NULL)
        qw_error_clear(error);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_refresh_fonts(QwPdfViewDoc *doc, QwError *error) {
    if (doc == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "a document handle is required");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->document != NULL)
        qw_pdf_clear_font_cache(doc->document);
    if (error != NULL)
        qw_error_clear(error);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_open_memory(const void *data, size_t size,
                                 const QwPdfViewOptions *options,
                                 QwPdfViewDoc **out_doc, QwError *error) {
    return qw_pdf_view_open_owned((uint8_t *)data, size, options, out_doc,
                                  error);
}

QwStatus qw_pdf_view_open_file(const char *utf8_path,
                               const QwPdfViewOptions *options,
                               QwPdfViewDoc **out_doc, QwError *error) {
    QwSource source;
    QwBuffer buffer;
    QwError read_error;
    QwStatus status;

    if (utf8_path == NULL || out_doc == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_doc = NULL;
    qw_error_clear(&read_error);
    status = qw_source_file(utf8_path, &source, &read_error);
    if (status != QW_STATUS_OK) {
        if (error != NULL) {
            *error = read_error;
        }
        return status;
    }
    qw_buffer_init(&buffer);
    {
        QwLimits limits;
        qw_limits_init(&limits);
        qw_limits_apply_defaults(&limits);
        if (options != NULL) {
            limits = options->limits;
            qw_limits_apply_defaults(&limits);
        }
        status = qw_source_read_all(&source, &buffer, &limits, &read_error);
    }
    qw_source_close(&source);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        if (error != NULL) {
            *error = read_error;
        }
        return status;
    }
    status = qw_pdf_view_open_owned(buffer.data, buffer.size, options, out_doc,
                                    error);
    qw_buffer_free(&buffer);
    return status;
}

void qw_pdf_view_close(QwPdfViewDoc *doc) {
    qw_pdf_view_release(doc);
}

size_t qw_pdf_view_repair_count(const QwPdfViewDoc *doc) {
    return doc != NULL ? doc->repair_count : 0u;
}

size_t qw_pdf_view_document_bytes(const QwPdfViewDoc *doc) {
    return doc != NULL && doc->arena != NULL ? qw_arena_bytes(doc->arena) : 0u;
}

uint64_t qw_pdf_view_document_serial(const QwPdfViewDoc *doc) {
    return doc != NULL ? doc->serial : 0u;
}

const QwError *qw_pdf_view_last_error(const QwPdfViewDoc *doc) {
    if (doc == NULL) {
        return NULL;
    }
    return &doc->error;
}

size_t qw_pdf_view_page_count(const QwPdfViewDoc *doc) {
    if (doc == NULL || doc->document == NULL) {
        return 0u;
    }
    return qw_pdf_page_count(doc->document);
}

QwPdfViewLockState qw_pdf_view_lock_state(const QwPdfViewDoc *doc) {
    if (doc == NULL) {
        return QW_PDF_VIEW_LOCKED;
    }
    return doc->lock;
}

QwStatus qw_pdf_view_unlock(QwPdfViewDoc *doc, const char *password,
                            QwError *error) {
    QwArena *arena;
    uint8_t *bytes;
    QwPdfViewDoc attempt;
    QwStatus status;

    if (doc == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock == QW_PDF_VIEW_UNLOCKED) {
        qw_error_clear(&doc->error);
        if (error != NULL) {
            *error = doc->error;
        }
        return QW_STATUS_OK;
    }
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    bytes = (uint8_t *)qw_arena_alloc(arena, doc->size, 1);
    if (bytes == NULL) {
        qw_arena_destroy(arena);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memcpy(bytes, doc->bytes, doc->size);

    memset(&attempt, 0, sizeof(attempt));
    attempt.arena = arena;
    attempt.bytes = bytes;
    attempt.size = doc->size;
    attempt.limits = doc->limits;
    attempt.repair_level = doc->repair_level;
    status = qw_pdf_view_parse(&attempt, password);
    if (status == QW_STATUS_OK && attempt.lock == QW_PDF_VIEW_UNLOCKED) {
        qw_pdf_close(doc->document);
        /* The cached programs point into the arena that is about to go away. */
        qw_pdf_view_font_programs_clear(doc);
        qw_arena_destroy(doc->arena);
        doc->arena = arena;
        doc->bytes = bytes;
        doc->document = attempt.document;
        doc->metadata = attempt.metadata;
        doc->repair_count = attempt.repair_count;
        doc->lock = QW_PDF_VIEW_UNLOCKED;
        qw_error_clear(&doc->error);
        if (error != NULL) {
            *error = doc->error;
        }
        return QW_STATUS_OK;
    }
    qw_pdf_close(attempt.document);
    qw_arena_destroy(arena);
    if (status != QW_STATUS_OK) {
        qw_pdf_view_record_error(doc, status, "pdf/unlock_failed",
                                 "cannot reopen the document", error);
        return status;
    }
    doc->lock = QW_PDF_VIEW_WRONG_PASSWORD;
    qw_pdf_view_record_error(doc, QW_STATUS_ERR_SECURITY,
                             "pdf/wrong_password",
                             "the password does not unlock this document",
                             error);
    return QW_STATUS_ERR_SECURITY;
}

static int qw_pdf_view_normalize_rotation(int rotation) {
    int normalized = rotation % 360;
    if (normalized < 0) {
        normalized += 360;
    }
    if (normalized % 90 != 0) {
        normalized = ((normalized + 45) / 90) * 90;
        normalized %= 360;
    }
    return normalized;
}

QwStatus qw_pdf_view_page_info(const QwPdfViewDoc *doc, size_t index,
                               QwPdfViewPageInfo *out_info) {
    const QwPdfPage *page;
    double user_unit = 1.0;
    double width;
    double height;
    QwPdfObj *user_unit_obj;

    if (doc == NULL || out_info == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    out_info->index = index;
    out_info->media_box.x0 = page->media_x0;
    out_info->media_box.y0 = page->media_y0;
    out_info->media_box.x1 = page->media_x1;
    out_info->media_box.y1 = page->media_y1;
    if (page->has_crop) {
        out_info->has_crop_box = 1;
        out_info->crop_box.x0 = page->crop_x0;
        out_info->crop_box.y0 = page->crop_y0;
        out_info->crop_box.x1 = page->crop_x1;
        out_info->crop_box.y1 = page->crop_y1;
    } else {
        out_info->crop_box = out_info->media_box;
    }
    out_info->rotation = qw_pdf_view_normalize_rotation(page->rotate);

    user_unit_obj = qw_pdf_dict_get(doc->document, page->dict, "UserUnit");
    if (user_unit_obj != NULL) {
        user_unit = qw_pdf_obj_number(doc->document, user_unit_obj, 1.0);
        if (!(user_unit > 0.0)) {
            user_unit = 1.0;
        }
    }
    out_info->user_unit = user_unit;
    width = fabs(out_info->crop_box.x1 - out_info->crop_box.x0) * user_unit;
    height = fabs(out_info->crop_box.y1 - out_info->crop_box.y0) * user_unit;
    if (out_info->rotation == 90 || out_info->rotation == 270) {
        out_info->width = height;
        out_info->height = width;
    } else {
        out_info->width = width;
        out_info->height = height;
    }
    return QW_STATUS_OK;
}

char *qw_pdf_view_strdup(const char *text) {
    size_t length;
    char *copy;

    if (text == NULL) {
        return NULL;
    }
    length = strlen(text);
    copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        memcpy(copy, text, length + 1u);
    }
    return copy;
}

static void qw_pdf_view_free_runs(QwPdfViewRun *runs, size_t count) {
    size_t i;

    if (runs == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        free((void *)runs[i].text);
        free((void *)runs[i].font_name);
        free((void *)runs[i].image_media_type);
        free((void *)runs[i].image_data);
    }
    free(runs);
}

QwStatus qw_pdf_view_page_text(QwPdfViewDoc *doc, size_t index,
                               QwPdfViewPageText *out_text) {
    const QwPdfPage *page;
    QwPdfPageText page_text;
    QwArena *arena;
    QwStatus status;

    if (doc == NULL || out_text == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_text, 0, sizeof(*out_text));
    out_text->struct_size = sizeof(*out_text);
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&page_text, 0, sizeof(page_text));
    status = qw_pdf_extract_text(doc->document, page, arena, &page_text, NULL);
    if (status == QW_STATUS_OK && page_text.run_count > 0u) {
        size_t estimate = page_text.run_count * sizeof(QwPdfViewRun);
        size_t estimate_index;
        QwPdfViewRun *runs;

        for (estimate_index = 0u; estimate_index < page_text.run_count;
             ++estimate_index) {
            const QwPdfTextRun *source = &page_text.runs[estimate_index];
            if (source->text != NULL) estimate += strlen(source->text) + 1u;
            if (source->font_name != NULL) estimate += strlen(source->font_name) + 1u;
            if (source->image_media_type != NULL)
                estimate += strlen(source->image_media_type) + 1u;
            if (source->is_image && source->image_data != NULL)
                estimate += source->image_size;
        }
        if (!qw_pdf_view_budget_ok(doc, estimate)) {
            qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        runs =
            (QwPdfViewRun *)calloc(page_text.run_count, sizeof(QwPdfViewRun));
        size_t i;
        double line_y0 = 0.0;
        double line_y1 = 0.0;
        double text_key = 0.0;
        size_t line_id = 0u;
        size_t text_line_id = 0u;
        int have_line = 0;
        int have_text_line = 0;

        if (runs == NULL) {
            qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < page_text.run_count; ++i) {
            const QwPdfTextRun *source = &page_text.runs[i];
            QwPdfViewRun *run = &runs[i];

            run->bbox.x0 = source->bbox.x0;
            run->bbox.y0 = source->bbox.y0;
            run->bbox.x1 = source->bbox.x1;
            run->bbox.y1 = source->bbox.y1;
            run->font_size = source->font_size;
            run->color = source->color;
            run->origin_x = source->origin_x;
            run->origin_y = source->origin_y;
            run->tm_a = source->tm_a;
            run->tm_b = source->tm_b;
            run->tm_c = source->tm_c;
            run->tm_d = source->tm_d;
            run->is_image = source->is_image;
            run->image_width = source->image_width;
            run->image_height = source->image_height;
            if (source->is_image && source->image_data != NULL &&
                source->image_size > 0u) {
                uint8_t *copy = (uint8_t *)malloc(source->image_size);
                if (copy == NULL) {
                    qw_pdf_view_free_runs(runs, page_text.run_count);
                    qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                memcpy(copy, source->image_data, source->image_size);
                run->image_data = copy;
                run->image_size = source->image_size;
            }
            run->text = qw_pdf_view_strdup(source->text);
            run->font_name = qw_pdf_view_strdup(source->font_name);
            run->image_media_type =
                qw_pdf_view_strdup(source->image_media_type);
            if ((source->text != NULL && run->text == NULL) ||
                (source->font_name != NULL && run->font_name == NULL) ||
                (source->image_media_type != NULL &&
                 run->image_media_type == NULL)) {
                qw_pdf_view_free_runs(runs, page_text.run_count);
                qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }

            if (run->text != NULL && !run->is_image) {
                double width = run->bbox.x1 - run->bbox.x0;
                double height = run->bbox.y1 - run->bbox.y0;
                int vertical;
                if (fabs(run->tm_a) + fabs(run->tm_b) > 0.0) {
                    vertical = fabs(run->tm_b) > fabs(run->tm_a);
                } else {
                    vertical = height > width;
                }
                double key = vertical ? (run->bbox.x0 + run->bbox.x1) * 0.5
                                      : (run->bbox.y0 + run->bbox.y1) * 0.5;
                double tolerance = vertical ? width * 0.5 : height * 0.5;
                if (tolerance < 2.0) {
                    tolerance = 2.0;
                }
                if (!have_text_line || fabs(key - text_key) > tolerance) {
                    if (have_text_line) {
                        ++text_line_id;
                    }
                    text_key = key;
                    have_text_line = 1;
                }
                run->line_id = text_line_id;
                line_id = text_line_id;
                have_line = 1;
                line_y0 = run->bbox.y0;
                line_y1 = run->bbox.y1;
                continue;
            }
            if (!have_line) {
                have_line = 1;
                line_id = 0u;
                line_y0 = run->bbox.y0;
                line_y1 = run->bbox.y1;
            } else {
                double height = run->bbox.y1 - run->bbox.y0;
                double line_height = line_y1 - line_y0;
                double overlap_top =
                    run->bbox.y1 < line_y1 ? run->bbox.y1 : line_y1;
                double overlap_bottom =
                    run->bbox.y0 > line_y0 ? run->bbox.y0 : line_y0;
                double overlap = overlap_top - overlap_bottom;
                double shorter = height < line_height ? height : line_height;

                if (height <= 0.0) height = 1.0;
                if (line_height <= 0.0) line_height = 1.0;
                if (shorter <= 0.0) shorter = 1.0;
                if (overlap > 0.5 * shorter) {
                    if (run->bbox.y0 < line_y0) line_y0 = run->bbox.y0;
                    if (run->bbox.y1 > line_y1) line_y1 = run->bbox.y1;
                } else {
                    ++line_id;
                    line_y0 = run->bbox.y0;
                    line_y1 = run->bbox.y1;
                }
            }
            run->line_id = line_id;
        }
        /* Order text runs within each line by their projection along the
         * baseline direction. Extraction order follows the content stream;
         * image/placeholder runs keep their slots. */
        {
            QwPdfViewRun *sorted = (QwPdfViewRun *)malloc(
                page_text.run_count * sizeof(QwPdfViewRun));
            size_t *slots = (size_t *)malloc(page_text.run_count *
                                             sizeof(size_t));
            if (sorted != NULL && slots != NULL) {
                size_t count = 0u;
                size_t k;
                int swapped = 1;
                for (i = 0u; i < page_text.run_count; ++i) {
                    if (runs[i].text != NULL) {
                        slots[count] = i;
                        sorted[count] = runs[i];
                        ++count;
                    }
                }
                while (swapped) {
                    swapped = 0;
                    for (k = 0u; k + 1u < count; ++k) {
                        double dir_a = sqrt(sorted[k].tm_a * sorted[k].tm_a +
                                            sorted[k].tm_b * sorted[k].tm_b);
                        double dir_b = sqrt(sorted[k + 1u].tm_a *
                                                sorted[k + 1u].tm_a +
                                            sorted[k + 1u].tm_b *
                                                sorted[k + 1u].tm_b);
                        double proj_a;
                        double proj_b;
                        int later;
                        if (dir_a <= 0.0 || dir_b <= 0.0) {
                            continue;
                        }
                        proj_a = (sorted[k].origin_x * sorted[k].tm_a +
                                  sorted[k].origin_y * sorted[k].tm_b) / dir_a;
                        proj_b = (sorted[k + 1u].origin_x * sorted[k + 1u].tm_a +
                                  sorted[k + 1u].origin_y *
                                      sorted[k + 1u].tm_b) / dir_b;
                        later = sorted[k].line_id > sorted[k + 1u].line_id ||
                                (sorted[k].line_id == sorted[k + 1u].line_id &&
                                 proj_a > proj_b);
                        if (later) {
                            QwPdfViewRun tmp = sorted[k];
                            sorted[k] = sorted[k + 1u];
                            sorted[k + 1u] = tmp;
                            swapped = 1;
                        }
                    }
                }
                for (k = 0u; k < count; ++k) {
                    runs[slots[k]] = sorted[k];
                }
            }
            free(sorted);
            free(slots);
        }
        out_text->runs = runs;
        out_text->run_count = page_text.run_count;
        out_text->reserved = estimate;
        out_text->owner = doc;
        qw_pdf_view_budget_charge(doc, estimate);
    }
    qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
    return status;
}

void qw_pdf_view_page_text_free(QwPdfViewPageText *text) {
    if (text == NULL) {
        return;
    }
    qw_pdf_view_free_runs(text->runs, text->run_count);
    qw_pdf_view_budget_release(text->owner, text->reserved);
    memset(text, 0, sizeof(*text));
}

QwPdfViewAction qw_pdf_view_status_action(QwStatus status) {
    switch (status) {
    case QW_STATUS_OK:
        return QW_PDF_VIEW_ACTION_NONE;
    case QW_STATUS_ERR_INVALID_ARGUMENT:
    case QW_STATUS_ERR_UNSUPPORTED:
    case QW_STATUS_ERR_EMPTY:
    case QW_STATUS_ERR_EXTERNAL_DECODER_REQUIRED:
    case QW_STATUS_ERR_RESOURCE_LIMIT:
        return QW_PDF_VIEW_ACTION_REJECT;
    case QW_STATUS_ERR_OUT_OF_MEMORY:
    case QW_STATUS_ERR_IO:
    case QW_STATUS_ERR_CANCELLED:
        return QW_PDF_VIEW_ACTION_RETRY;
    case QW_STATUS_ERR_FORMAT:
    case QW_STATUS_ERR_DECODE:
        return QW_PDF_VIEW_ACTION_REPAIR;
    case QW_STATUS_ERR_SECURITY:
        return QW_PDF_VIEW_ACTION_PROMPT_PASSWORD;
    case QW_STATUS_ERR_INTERNAL:
    default:
        return QW_PDF_VIEW_ACTION_FAIL;
    }
}

QwPdfViewAction qw_pdf_view_error_action(const QwError *error) {
    if (error == NULL) {
        return QW_PDF_VIEW_ACTION_NONE;
    }
    if (error->status == QW_STATUS_OK) {
        return QW_PDF_VIEW_ACTION_NONE;
    }
    if (strcmp(error->code, "pdf/wrong_password") == 0 ||
        strcmp(error->code, "pdf/encrypted") == 0) {
        return QW_PDF_VIEW_ACTION_PROMPT_PASSWORD;
    }
    return qw_pdf_view_status_action(error->status);
}

uint32_t qw_pdf_view_abi_version(void) {
    return QUIREWISE_PDF_VIEW_ABI_VERSION;
}
