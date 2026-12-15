/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 LumaLeaf. See ../../native/NOTICE and ../../native/LICENSES/MIT.txt.
 */
/*
 * Quirewise PDF shared library.
 *
 * Quirewise 的静态库在 Windows 上不导出符号（QW_API 为空），所以直接把它编成
 * DLL 会得到一个"能加载但没有导出"的空壳。这里放一层薄封装：
 *
 *   - 所有依赖仍按静态库编译；
 *   - 只导出 qwv_* 这一组稳定名字（我们自己的 ABI）；
 *   - 复杂结构（目录树、页文本）在这里压平成数组，Dart 侧只认 POD。
 *
 * 坐标约定：与 view 层一致，单位为 pt、原点左下、y 向上。
 * 位图：RGBA 小端、无 padding、原点左上。
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/repair.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#if defined(_WIN32)
#  define QWV_API __declspec(dllexport)
#else
#  define QWV_API __attribute__((visibility("default")))
#endif

/* ------------------------------------------------------------------ */
/* 文档                                                                */

QWV_API int qwv_open_file_with_repair(const char *utf8_path, const char *password,
                                       int level, void **out_doc) {
    if (out_doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_doc = NULL;
    if (utf8_path == NULL || level < QW_REPAIR_NONE || level > QW_REPAIR_R3) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }

    QwPdfViewOptions options;
    qw_pdf_view_options_init(&options);
    options.repair_level = level;
    options.password = (password != NULL && password[0] != '\0') ? password : NULL;

    QwPdfViewDoc *doc = NULL;
    QwStatus status = qw_pdf_view_open_file(utf8_path, &options, &doc, NULL);
    if (status == QW_STATUS_OK) {
        *out_doc = doc;
    }
    return (int)status;
}

/* Keep the original ABI and strict opening policy for existing callers. */
QWV_API int qwv_open_file(const char *utf8_path, const char *password, void **out_doc) {
    return qwv_open_file_with_repair(utf8_path, password, QW_REPAIR_NONE, out_doc);
}

QWV_API size_t qwv_repair_count(const void *doc) {
    return qw_pdf_view_repair_count((const QwPdfViewDoc *)doc);
}

QWV_API size_t qwv_document_bytes(const void *doc) {
    return qw_pdf_view_document_bytes((const QwPdfViewDoc *)doc);
}

QWV_API int qwv_unlock(void *doc, const char *password) {
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_unlock((QwPdfViewDoc *)doc, password, NULL);
}

QWV_API int qwv_lock_state(void *doc) {
    if (doc == NULL) return -1;
    return (int)qw_pdf_view_lock_state((const QwPdfViewDoc *)doc);
}

/*
 * Additive capability in ABI 2.  Older libraries do not export this symbol;
 * consumers must probe it and keep the permission unknown when it is absent.
 * The struct is versioned by struct_size and fields are never reordered.
 */
typedef struct QwvSecurityInfo {
    size_t struct_size;       /* sizeof(QwvSecurityInfo) on input */
    int encryption;           /* 0 unknown, 1 none, 2 encrypted */
    int lock_state;           /* 0 unlocked, 1 locked, 2 wrong password */
    int print_permission;     /* 0 unknown, 1 allowed, 2 reduced, 3 denied */
    int session;              /* 0 unknown, 1 none, 2 user, 3 owner */
} QwvSecurityInfo;

QWV_API int qwv_security_info(void *doc, QwvSecurityInfo *out_info) {
    if (out_info == NULL ||
        out_info->struct_size < sizeof(*out_info)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    out_info->encryption = 0;
    out_info->lock_state = (int)QW_PDF_VIEW_LOCKED;
    out_info->print_permission = 0;
    out_info->session = 0;
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;

    QwPdfViewSecurityInfo info;
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    QwStatus status = qw_pdf_view_security_info((const QwPdfViewDoc *)doc,
                                                &info);
    if (status != QW_STATUS_OK) return (int)status;
    out_info->encryption = (int)info.encryption;
    out_info->lock_state = (int)info.lock_state;
    out_info->print_permission = (int)info.print_permission;
    out_info->session = (int)info.session;
    return (int)QW_STATUS_OK;
}

QWV_API int qwv_page_count(void *doc, size_t *out_count) {
    if (doc == NULL || out_count == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_count = qw_pdf_view_page_count((const QwPdfViewDoc *)doc);
    return (int)QW_STATUS_OK;
}

QWV_API int qwv_page_info(void *doc, size_t index, double *out_width,
                          double *out_height, int *out_rotation) {
    if (doc == NULL || out_width == NULL || out_height == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    QwPdfViewPageInfo info;
    memset(&info, 0, sizeof(info));
    QwStatus status = qw_pdf_view_page_info((const QwPdfViewDoc *)doc, index, &info);
    if (status != QW_STATUS_OK) return (int)status;
    *out_width = info.width;
    *out_height = info.height;
    if (out_rotation != NULL) *out_rotation = info.rotation;
    return (int)QW_STATUS_OK;
}

/*
 * 渲染一页。成功时 *out_pixels 是 malloc 拥有的缓冲，调用方用完必须
 * 调 qwv_free_pixels()。失败时不分配。
 */
QWV_API int qwv_raster_page(void *doc, size_t index, double scale,
                            size_t max_pixels, unsigned char **out_pixels,
                            int *out_width, int *out_height, size_t *out_bytes,
                            size_t *out_skipped) {
    if (doc == NULL || out_pixels == NULL || out_width == NULL ||
        out_height == NULL || scale <= 0.0) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_pixels = NULL;
    *out_width = 0;
    *out_height = 0;
    if (out_bytes != NULL) *out_bytes = 0;
    if (out_skipped != NULL) *out_skipped = 0;

    QwPdfRasterOptions options;
    QwStatus status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return (int)status;
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;

    QwPdfRasterImage image;
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_page((const QwPdfViewDoc *)doc, index, &options, &image);
    if (status != QW_STATUS_OK) {
        qw_pdf_raster_image_free(&image);
        return (int)status;
    }

    *out_pixels = image.pixels;
    *out_width = image.width;
    *out_height = image.height;
    if (out_bytes != NULL) *out_bytes = image.bytes;
    if (out_skipped != NULL) *out_skipped = image.ops_skipped;
    return (int)QW_STATUS_OK;
}

/*
 * Output-purpose support for qwv_raster_page_for_purpose(). The purpose mask
 * is a capability probe: bit 0 = VIEW, bit 1 = PRINT. qwv_raster_page() and
 * ABI 2 are unchanged; old callers keep legacy screen painting, and a caller
 * that needs PRINT must not fall back to the old symbol.
 */
#define QWV_RASTER_PURPOSE_VIEW 0
#define QWV_RASTER_PURPOSE_PRINT 1

QWV_API unsigned qwv_raster_purpose_mask(void) {
    return (1u << QWV_RASTER_PURPOSE_VIEW) |
           (1u << QWV_RASTER_PURPOSE_PRINT);
}

QWV_API int qwv_raster_page_for_purpose(
    void *doc, size_t index, double scale, size_t max_pixels, int purpose,
    unsigned char **out_pixels, int *out_width, int *out_height,
    size_t *out_bytes, size_t *out_skipped, size_t *out_missing_appearance,
    size_t *out_missing_widgets, int *out_needs_appearances) {
    if (doc == NULL || out_pixels == NULL || out_width == NULL ||
        out_height == NULL || scale <= 0.0 ||
        (purpose != QWV_RASTER_PURPOSE_VIEW &&
         purpose != QWV_RASTER_PURPOSE_PRINT)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_pixels = NULL;
    *out_width = 0;
    *out_height = 0;
    if (out_bytes != NULL) *out_bytes = 0;
    if (out_skipped != NULL) *out_skipped = 0;
    if (out_missing_appearance != NULL) *out_missing_appearance = 0;
    if (out_missing_widgets != NULL) *out_missing_widgets = 0;
    if (out_needs_appearances != NULL) *out_needs_appearances = 0;

    QwPdfRasterOptions options;
    QwStatus status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return (int)status;
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;

    QwPdfRasterImage image;
    QwPdfRasterDiagnostics diagnostics;
    memset(&image, 0, sizeof(image));
    memset(&diagnostics, 0, sizeof(diagnostics));
    status = qw_pdf_raster_page_for_purpose(
        (const QwPdfViewDoc *)doc, index, (QwPdfPurpose)purpose, &options,
        &image, &diagnostics);
    if (status != QW_STATUS_OK) {
        qw_pdf_raster_image_free(&image);
        return (int)status;
    }
    *out_pixels = image.pixels;
    *out_width = image.width;
    *out_height = image.height;
    if (out_bytes != NULL) *out_bytes = image.bytes;
    if (out_skipped != NULL) *out_skipped = image.ops_skipped;
    if (out_missing_appearance != NULL) {
        *out_missing_appearance = diagnostics.annotations_missing_appearance;
    }
    if (out_missing_widgets != NULL) {
        *out_missing_widgets = diagnostics.widgets_missing_appearance;
    }
    if (out_needs_appearances != NULL) {
        *out_needs_appearances = diagnostics.needs_appearances;
    }
    return (int)QW_STATUS_OK;
}

QWV_API void qwv_free_pixels(void *pixels) {
    free(pixels);
}

/* ------------------------------------------------------------------ */
/* 渲染完整性诊断（增量接口，不改变 ABI 2 的现有符号与调用约定）          */
/*
 * 使用加性符号而不是改变 qwv_abi_version：旧调用者仍看到 ABI 2，新调用者
 * 通过 providesSymbol 探测本组符号。能力不足时继续调用 qwv_raster_page。
 *
 * coverage 的位与 QW_PDF_RASTER_DIAG_* 一致：
 *   bit 0 operations        ops_skipped 统计未应用的显示列表操作
 *   bit 1 image_decode      编码图像解码失败计入 ops_skipped
 *   bit 2 truncation        truncated 为 1 表示像素预算裁掉了行
 *   bit 3 complete_accounting 本构建对上述阶段的缺失计数完整（不含分配失败）
 */
typedef struct QwvRasterReport {
    size_t struct_size;      /* >= sizeof(QwvRasterReport); future fields append */
    unsigned char *pixels;   /* malloc-owned，用 qwv_raster_report_free 释放 */
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;
    int truncated;           /* 1 表示像素预算裁掉了行 */
    uint32_t coverage;       /* QW_PDF_RASTER_DIAG_* 位掩码 */
} QwvRasterReport;

QWV_API unsigned int qwv_raster_diagnostic_coverage(void) {
    return (unsigned int)qw_pdf_raster_diagnostic_coverage();
}

/*
 * 与 qwv_raster_page 相同的渲染，但额外支持 allow_truncated，并返回
 * truncated / ops_applied / coverage。旧函数仍固定不允许截断。
 * 成功时 out_report->pixels 由调用方用 qwv_raster_report_free 释放；
 * 失败时 *out_report 已清零，不分配像素。struct_size 必须不小于当前
 * 结构体大小；更大的调用方结构体可传入，本版本只写已知字段。
 */
QWV_API int qwv_raster_page_report(void *doc, size_t index, double scale,
                                   size_t max_pixels, int allow_truncated,
                                   QwvRasterReport *out_report) {
    size_t struct_size;

    if (doc == NULL || out_report == NULL ||
        out_report->struct_size < sizeof(*out_report) || scale <= 0.0) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    struct_size = out_report->struct_size;
    memset(out_report, 0, sizeof(*out_report));
    out_report->struct_size = struct_size;

    QwPdfRasterOptions options;
    QwStatus status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return (int)status;
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;
    options.allow_truncated = allow_truncated ? 1 : 0;

    QwPdfRasterImage image;
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_page((const QwPdfViewDoc *)doc, index, &options,
                                &image);
    if (status != QW_STATUS_OK) {
        qw_pdf_raster_image_free(&image);
        return (int)status;
    }

    out_report->pixels = image.pixels;
    out_report->width = image.width;
    out_report->height = image.height;
    out_report->bytes = image.bytes;
    out_report->ops_applied = image.ops_applied;
    out_report->ops_skipped = image.ops_skipped;
    out_report->truncated = image.truncated ? 1 : 0;
    out_report->coverage = qw_pdf_raster_diagnostic_coverage();
    return (int)QW_STATUS_OK;
}

QWV_API void qwv_raster_report_free(QwvRasterReport *report) {
    if (report == NULL) return;
    size_t struct_size = report->struct_size;
    free(report->pixels);
    memset(report, 0, sizeof(*report));
    report->struct_size = struct_size;
}

QWV_API void qwv_close(void *doc) {
    if (doc != NULL) qw_pdf_view_close((QwPdfViewDoc *)doc);
}

/* ------------------------------------------------------------------ */
/* 目录（压平成深度优先数组）                                            */

typedef struct QwvOutlineEntry {
    char *title;          /* malloc-owned UTF-8, may be NULL */
    size_t page_index;
    int depth;            /* 0 = 顶层 */
    int has_destination;
    int has_xy;
    double x;
    double y;
} QwvOutlineEntry;

static char *qwv_strdup(const char *s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char *out = (char *)malloc(n);
    if (out != NULL) memcpy(out, s, n);
    return out;
}

static size_t qwv_outline_count(const QwPdfViewOutlineItem *items, size_t count) {
    size_t total = count;
    for (size_t i = 0; i < count; i++) {
        total += qwv_outline_count(items[i].children, items[i].child_count);
    }
    return total;
}

static size_t qwv_outline_fill(const QwPdfViewOutlineItem *items, size_t count,
                               int depth, QwvOutlineEntry *out, size_t pos) {
    for (size_t i = 0; i < count; i++) {
        out[pos].title = qwv_strdup(items[i].title);
        out[pos].page_index = items[i].page_index;
        out[pos].depth = depth;
        out[pos].has_destination = items[i].has_destination;
        out[pos].has_xy = items[i].has_xy;
        out[pos].x = items[i].x;
        out[pos].y = items[i].y;
        pos++;
        if (items[i].child_count > 0) {
            pos = qwv_outline_fill(items[i].children, items[i].child_count,
                                   depth + 1, out, pos);
        }
    }
    return pos;
}

QWV_API int qwv_outline(void *doc, QwvOutlineEntry **out_entries, size_t *out_count) {
    if (doc == NULL || out_entries == NULL || out_count == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_entries = NULL;
    *out_count = 0;

    QwPdfViewOutlineItem *items = NULL;
    size_t count = 0;
    QwStatus status = qw_pdf_view_outline((const QwPdfViewDoc *)doc, &items, &count);
    if (status != QW_STATUS_OK) return (int)status;
    if (count == 0) {
        qw_pdf_view_outline_free(items, count);
        return (int)QW_STATUS_OK;
    }

    size_t total = qwv_outline_count(items, count);
    QwvOutlineEntry *entries = (QwvOutlineEntry *)calloc(total, sizeof(QwvOutlineEntry));
    if (entries == NULL) {
        qw_pdf_view_outline_free(items, count);
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qwv_outline_fill(items, count, 0, entries, 0);
    qw_pdf_view_outline_free(items, count);

    *out_entries = entries;
    *out_count = total;
    return (int)QW_STATUS_OK;
}

QWV_API void qwv_outline_free(QwvOutlineEntry *entries, size_t count) {
    if (entries == NULL) return;
    for (size_t i = 0; i < count; i++) free(entries[i].title);
    free(entries);
}

/* ------------------------------------------------------------------ */
/* 页文本（压平成 run 数组；坐标 y 向上）                                */

typedef struct QwvTextRun {
    double x0;
    double y0;
    double x1;
    double y1;
    char *text;           /* malloc-owned UTF-8, may be NULL for image runs */
    char *font_name;      /* malloc-owned, may be NULL */
    double font_size;
    uint32_t color;
    size_t line_id;
    int is_image;
} QwvTextRun;

QWV_API int qwv_page_text(void *doc, size_t index, QwvTextRun **out_runs,
                         size_t *out_count) {
    if (doc == NULL || out_runs == NULL || out_count == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_runs = NULL;
    *out_count = 0;

    QwPdfViewPageText text;
    memset(&text, 0, sizeof(text));
    text.struct_size = sizeof(text);
    QwStatus status = qw_pdf_view_page_text((QwPdfViewDoc *)doc, index, &text);
    if (status != QW_STATUS_OK) return (int)status;
    if (text.run_count == 0) {
        qw_pdf_view_page_text_free(&text);
        return (int)QW_STATUS_OK;
    }

    QwvTextRun *runs = (QwvTextRun *)calloc(text.run_count, sizeof(QwvTextRun));
    if (runs == NULL) {
        qw_pdf_view_page_text_free(&text);
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    for (size_t i = 0; i < text.run_count; i++) {
        const QwPdfViewRun *run = &text.runs[i];
        runs[i].x0 = run->bbox.x0;
        runs[i].y0 = run->bbox.y0;
        runs[i].x1 = run->bbox.x1;
        runs[i].y1 = run->bbox.y1;
        runs[i].text = qwv_strdup(run->text);
        runs[i].font_name = qwv_strdup(run->font_name);
        runs[i].font_size = run->font_size;
        runs[i].color = run->color;
        runs[i].line_id = run->line_id;
        runs[i].is_image = run->is_image;
    }
    const size_t run_count = text.run_count;
    qw_pdf_view_page_text_free(&text);

    *out_runs = runs;
    *out_count = run_count;
    return (int)QW_STATUS_OK;
}

QWV_API void qwv_page_text_free(QwvTextRun *runs, size_t count) {
    if (runs == NULL) return;
    for (size_t i = 0; i < count; i++) {
        free(runs[i].text);
        free(runs[i].font_name);
    }
    free(runs);
}

QWV_API int qwv_abi_version(void) {
    return 2;
}
