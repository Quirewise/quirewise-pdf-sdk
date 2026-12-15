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

#include <math.h>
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

static char *qwv_strdup(const char *s) {
    if (s == NULL) return NULL;
    size_t n = strlen(s) + 1;
    char *out = (char *)malloc(n);
    if (out != NULL) memcpy(out, s, n);
    return out;
}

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

/*
 * Additive capability in ABI 2: document metadata from the opened snapshot.
 * Older libraries do not export qwv_metadata_info/qwv_metadata_free; callers
 * must probe them and keep metadata unknown when they are absent.
 *
 * State values mirror QwPdfViewMetadataInfoState / QwPdfViewMetadataState:
 *   info_state: 0 absent, 1 present, 2 invalid, 3 unavailable
 *   field states: 0 absent, 1 empty, 2 present, 3 invalid, 4 unavailable
 * Strings are malloc-owned UTF-8 copies; release them with qwv_metadata_free().
 * Unlike the view pointers, the copies stay valid after qwv_close()/unlock().
 */
typedef struct QwvMetadataInfo {
    size_t struct_size;   /* input: sizeof(QwvMetadataInfo) */
    int info_state;
    int title_state;
    int author_state;
    int subject_state;
    int keywords_state;
    int creator_state;
    int producer_state;
    int created_state;
    int modified_state;
    char *title;          /* malloc-owned UTF-8, NULL unless state is 1 or 2 */
    char *author;
    char *subject;
    char *keywords;
    char *creator;
    char *producer;
    char *created;        /* raw PDF date string, e.g. D:20261215153000+08'00' */
    char *modified;
} QwvMetadataInfo;

static void qwv_metadata_defaults(QwvMetadataInfo *info) {
    info->info_state = 3;
    info->title_state = 4;
    info->author_state = 4;
    info->subject_state = 4;
    info->keywords_state = 4;
    info->creator_state = 4;
    info->producer_state = 4;
    info->created_state = 4;
    info->modified_state = 4;
    info->title = NULL;
    info->author = NULL;
    info->subject = NULL;
    info->keywords = NULL;
    info->creator = NULL;
    info->producer = NULL;
    info->created = NULL;
    info->modified = NULL;
}

QWV_API void qwv_metadata_free(QwvMetadataInfo *info) {
    if (info == NULL || info->struct_size < sizeof(*info)) return;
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

QWV_API int qwv_metadata_info(void *doc, QwvMetadataInfo *out_info) {
    QwPdfViewMetadata metadata;
    QwStatus status;
    int failed = 0;

    if (out_info == NULL || out_info->struct_size < sizeof(*out_info)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    qwv_metadata_defaults(out_info);
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;

    memset(&metadata, 0, sizeof(metadata));
    metadata.struct_size = sizeof(metadata);
    status = qw_pdf_view_metadata((const QwPdfViewDoc *)doc, &metadata);
    if (status != QW_STATUS_OK) return (int)status;

    out_info->info_state = (int)metadata.info_state;
    out_info->title_state = (int)metadata.title_state;
    out_info->author_state = (int)metadata.author_state;
    out_info->subject_state = (int)metadata.subject_state;
    out_info->keywords_state = (int)metadata.keywords_state;
    out_info->creator_state = (int)metadata.creator_state;
    out_info->producer_state = (int)metadata.producer_state;
    out_info->created_state = (int)metadata.created_state;
    out_info->modified_state = (int)metadata.modified_state;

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
        (metadata.modified != NULL && out_info->modified == NULL)) {
        failed = 1;
    }
    if (failed) {
        qwv_metadata_free(out_info);
        qwv_metadata_defaults(out_info);
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
    }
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
 *   bit 3 complete_accounting 本构建对上述阶段的缺失计数完整（含无可用字体/
 *                            字形表的文本 op；不含分配失败与逐字形轮廓失败）
 */
/*
 * Unified report for qwv_raster_page_report() and qwv_raster_page_ex().
 * The first nine fields are the U02 layout; the U03 appearance diagnostics
 * are appended so one call can carry purpose, skipped operations, truncation
 * and missing appearances together. x64 sizeof = 80.
 *
 * Both entries only require struct_size >= sizeof(QwvRasterReport), write the
 * known 80 bytes and preserve the caller's struct_size, so a future build can
 * append fields while older callers keep working.
 */
typedef struct QwvRasterReport {
    size_t struct_size;      /* >= sizeof(QwvRasterReport); future fields append */
    unsigned char *pixels;   /* malloc-owned; free with qwv_raster_report_free */
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;
    int truncated;           /* 1 = pixel budget dropped bottom rows */
    uint32_t coverage;       /* QW_PDF_RASTER_DIAG_* mask */
    size_t annotations_missing_appearance; /* U03: paint but no usable /AP /N */
    size_t widgets_missing_appearance;     /* U03: Widget subset above */
    int needs_appearances;                 /* U03: /AcroForm /NeedAppearances */
} QwvRasterReport;

/*
 * Region request for qwv_raster_page_ex(), display space: origin at the
 * TOP-LEFT of the rotated, cropped page, x right, y down, unit = display
 * point (= user unit * /UserUnit). The shim inverts /Rotate and /UserUnit
 * exactly once into the unrotated PDF user-space viewport.
 *
 * `purpose`: 0 = legacy (historical painting, identical to qwv_raster_page),
 * 1 = VIEW, 2 = PRINT (mapped to the U03 purpose-aware C entry). Values 1/2
 * are never rendered through the legacy path.
 *
 * `operation_id`: 0 = no cancellation; otherwise the id from
 * qwv_operation_open(). The call is wrapped in qw_pdf_view_op_enter()/leave()
 * so a pre-cancelled request returns -12 before page work or budget checks,
 * and an in-flight request observes cancellation at the render/raster
 * checkpoints. A cancelled/invalid operation never returns pixels.
 *
 * x64 sizeof = 80 (U04 72-byte layout plus the appended 8-byte operation_id).
 * `struct_size` must equal sizeof(QwvRasterRequest): unlike the report, the
 * request is an input layout, so appending a field changes its size and older
 * callers must be rebuilt. (An early U04-only 72-byte build is not a supported
 * caller of this unified entry.)
 */
#define QWV_RASTER_REQUEST_LEGACY 0
#define QWV_RASTER_REQUEST_VIEW 1
#define QWV_RASTER_REQUEST_PRINT 2

typedef struct QwvRasterRequest {
    size_t struct_size;     /* sizeof(QwvRasterRequest) */
    double scale;           /* device pixels per display point; > 0 */
    size_t max_pixels;      /* 0 = raster default (4096x4096) */
    int allow_truncated;    /* 0 or 1 */
    int purpose;            /* QWV_RASTER_REQUEST_* */
    int has_region;         /* 0 only together with region_* all zero */
    double region_x;        /* display points, top-left origin, y down */
    double region_y;
    double region_width;
    double region_height;
    unsigned long long operation_id; /* 0 = no cancellation */
} QwvRasterRequest;

QWV_API unsigned int qwv_raster_diagnostic_coverage(void) {
    return (unsigned int)qw_pdf_raster_diagnostic_coverage();
}

/* 长任务取消与单次操作生命周期（增量接口，ABI 2 既有符号不变）            */
/*
 * 一次长时间渲染先由 qwv_operation_open() 取得进程内唯一操作标识，再传给
 * qwv_raster_page_cancellable() 或 qwv_raster_page_ex() 的 operation_id。
 * 取消可在调用开始前（排队阶段）或执行中由任意线程/isolate 通过
 * qwv_operation_cancel() 触发：
 *   - 开始前：操作为 QUEUED，取消后调用立即返回 ERR_CANCELLED(-12)，
 *     不执行页面工作、不分配像素；
 *   - 执行中：返回 0（已接受），原生循环在下个检查点观察到后返回 -12；
 *   - 完成后：返回 2（TOO_LATE），已完成结果不会被追溯取消；
 *   - 重复取消：返回 1（已请求），幂等；未知/已释放 id 返回 3。
 * 状态/错误码与 view 的 qw_pdf_view_op_* 及 U02 的 QwStatus 映射一致。
 * 取消后文档句柄保持可用；调用返回前不得关闭句柄。操作单次使用，完成后
 * 需 qwv_operation_release()；最多跟踪 64 个操作（满时回收最旧已完成项）。
 * 旧库缺这些符号时必须探测并报告不支持，不能用旧入口假装可取消。
 */
#define QWV_CANCEL_CAP_IN_PROGRESS 1u
#define QWV_CANCEL_CAP_PRE_START 2u
#define QWV_CANCEL_CAP_IDEMPOTENT 4u
#define QWV_CANCEL_CAP_STATE_QUERY 8u

QWV_API unsigned int qwv_cancel_capabilities(void) {
    return QWV_CANCEL_CAP_IN_PROGRESS | QWV_CANCEL_CAP_PRE_START |
           QWV_CANCEL_CAP_IDEMPOTENT | QWV_CANCEL_CAP_STATE_QUERY;
}

QWV_API int qwv_operation_open(unsigned long long *out_operation_id) {
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwStatus status;
    if (out_operation_id == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_operation_id = 0u;
    status = qw_pdf_view_op_open(&op);
    if (status == QW_STATUS_OK) {
        *out_operation_id = (unsigned long long)op;
    }
    return (int)status;
}

QWV_API int qwv_operation_cancel(unsigned long long operation_id) {
    return qw_pdf_view_op_cancel((QwPdfViewOpId)operation_id);
}

QWV_API int qwv_operation_state(unsigned long long operation_id,
                                int *out_state, int *out_status) {
    return qw_pdf_view_op_state((QwPdfViewOpId)operation_id, out_state,
                                out_status);
}

QWV_API int qwv_operation_release(unsigned long long operation_id) {
    return qw_pdf_view_op_release((QwPdfViewOpId)operation_id);
}

/*
 * 与 qwv_raster_page() 相同的渲染，但支持单次操作取消与显式允许截断：
 *   allow_truncated=0 且超 max_pixels -> ERR_RESOURCE_LIMIT(-11)，不分配像素；
 *   allow_truncated=1 -> 返回顶部且 truncated 未在 ABI 2 输出中，调用端需
 *   用 U02 的 report/ex 读取 truncated（本入口只为组合取消与预算语义）。
 * operation_id=0 表示无取消语义（等价旧入口 + allow_truncated）。
 */
QWV_API int qwv_raster_page_cancellable(
    void *doc, size_t index, double scale, size_t max_pixels,
    int allow_truncated, unsigned long long operation_id,
    unsigned char **out_pixels, int *out_width, int *out_height,
    size_t *out_bytes, size_t *out_skipped) {
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwStatus status;

    if (doc == NULL || out_pixels == NULL || out_width == NULL ||
        out_height == NULL || scale <= 0.0 ||
        (allow_truncated != 0 && allow_truncated != 1)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_pixels = NULL;
    *out_width = 0;
    *out_height = 0;
    if (out_bytes != NULL) *out_bytes = 0;
    if (out_skipped != NULL) *out_skipped = 0;

    status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return (int)status;
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;
    options.allow_truncated = allow_truncated ? 1 : 0;

    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_page_op((const QwPdfViewDoc *)doc, index, &options,
                                   (QwPdfViewOpId)operation_id, &image);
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
    if (status != QW_STATUS_OK) {
        free(out_report->pixels);
        out_report->pixels = NULL;
        return (int)status;
    }
    options.scale = scale;
    options.max_pixels = max_pixels;
    options.background = 0xFFFFFFFFu;
    options.allow_truncated = allow_truncated ? 1 : 0;

    QwPdfRasterImage image;
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_page((const QwPdfViewDoc *)doc, index, &options,
                                &image);
    if (status != QW_STATUS_OK) {
        /* Defensive: the raster entry releases its own image on failure, but a
         * future path that attached pixels before failing must not leak. */
        qw_pdf_raster_image_free(&image);
        free(out_report->pixels);
        out_report->pixels = NULL;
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
    out_report->annotations_missing_appearance = 0;
    out_report->widgets_missing_appearance = 0;
    out_report->needs_appearances = 0;
    return (int)QW_STATUS_OK;
}

QWV_API void qwv_raster_report_free(QwvRasterReport *report) {
    if (report == NULL) return;
    size_t struct_size = report->struct_size;
    free(report->pixels);
    memset(report, 0, sizeof(*report));
    report->struct_size = struct_size;
}

QWV_API int qwv_raster_abi_version(void) {
    return (int)qw_pdf_raster_abi_version();
}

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
        !(page_w > 0.0) || !(page_h > 0.0)) {
        return 0;
    }
    x0 = x > 0.0 ? x : 0.0;
    y0 = y > 0.0 ? y : 0.0;
    x1 = x + width < page_w ? x + width : page_w;
    y1 = y + height < page_h ? y + height : page_h;
    if (!(x1 > x0) || !(y1 > y0)) {
        return 0;
    }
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

/*
 * Unified region + budget + purpose + cancellation renderer. purpose 0 keeps
 * the historical painting; 1/2 use the U03 purpose-aware entry and fill the
 * appended U03 fields. operation_id 0 keeps the historical synchronous call;
 * a non-zero id binds the U07 cancellation token before page/security/budget
 * work, so a pre-cancelled operation returns -12 first. All outputs are
 * returned in one call; the report owns the pixels and is released with
 * qwv_raster_report_free().
 *
 * `request->struct_size` must equal sizeof(QwvRasterRequest); the report only
 * requires struct_size >= sizeof(QwvRasterReport) and keeps the caller's value
 * (the same append-only rule as qwv_raster_page_report()).
 */
QWV_API int qwv_raster_page_ex(void *doc, size_t index,
                               const QwvRasterRequest *request,
                               QwvRasterReport *out_report) {
    QwPdfViewPageInfo info;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfRasterDiagnostics diagnostics;
    QwPdfViewCancel *previous = NULL;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    size_t report_size;
    QwStatus status;

    if (doc == NULL || request == NULL || out_report == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (request->struct_size != sizeof(*request) ||
        out_report->struct_size < sizeof(*out_report)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    report_size = out_report->struct_size;
    memset(out_report, 0, sizeof(*out_report));
    out_report->struct_size = report_size;
    if (!isfinite(request->scale) || !(request->scale > 0.0) ||
        (request->allow_truncated != 0 && request->allow_truncated != 1) ||
        (request->has_region != 0 && request->has_region != 1) ||
        (request->purpose != QWV_RASTER_REQUEST_LEGACY &&
         request->purpose != QWV_RASTER_REQUEST_VIEW &&
         request->purpose != QWV_RASTER_REQUEST_PRINT)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (request->has_region == 0 &&
        (request->region_x != 0.0 || request->region_y != 0.0 ||
         request->region_width != 0.0 || request->region_height != 0.0)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (request->operation_id != 0u) {
        op = (QwPdfViewOpId)request->operation_id;
        status = qw_pdf_view_op_enter(op, &previous);
        if (status != QW_STATUS_OK) {
            return (int)status;
        }
    }
    status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) {
        if (request->operation_id != 0u) {
            qw_pdf_view_op_leave(op, previous, status);
        }
        return (int)status;
    }
    options.scale = request->scale;
    options.max_pixels = request->max_pixels;
    options.background = 0xFFFFFFFFu;
    options.allow_truncated = request->allow_truncated;

    if (request->has_region) {
        memset(&info, 0, sizeof(info));
        status = qw_pdf_view_page_info((const QwPdfViewDoc *)doc, index, &info);
        if (status != QW_STATUS_OK) {
            if (request->operation_id != 0u) {
                qw_pdf_view_op_leave(op, previous, status);
            }
            return (int)status;
        }
        if (!qwv_display_rect_to_viewport(&info, request->region_x,
                                          request->region_y,
                                          request->region_width,
                                          request->region_height, &options)) {
            if (request->operation_id != 0u) {
                qw_pdf_view_op_leave(op, previous,
                                     QW_STATUS_ERR_INVALID_ARGUMENT);
            }
            return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
        }
    }

    memset(&image, 0, sizeof(image));
    memset(&diagnostics, 0, sizeof(diagnostics));
    if (request->purpose == QWV_RASTER_REQUEST_LEGACY) {
        status = qw_pdf_raster_page((const QwPdfViewDoc *)doc, index,
                                    &options, &image);
    } else {
        QwPdfPurpose purpose = request->purpose == QWV_RASTER_REQUEST_PRINT
                                   ? QW_PDF_PURPOSE_PRINT
                                   : QW_PDF_PURPOSE_VIEW;
        status = qw_pdf_raster_page_for_purpose((const QwPdfViewDoc *)doc,
                                                index, purpose, &options,
                                                &image, &diagnostics);
    }
    if (request->operation_id != 0u) {
        qw_pdf_view_op_leave(op, previous, status);
    }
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
    out_report->annotations_missing_appearance =
        diagnostics.annotations_missing_appearance;
    out_report->widgets_missing_appearance =
        diagnostics.widgets_missing_appearance;
    out_report->needs_appearances = diagnostics.needs_appearances;
    return (int)QW_STATUS_OK;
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

/* ------------------------------------------------------------------ */
/* 页面几何、查看器偏好与逻辑页码（ABI 2 追加能力）                      */

/*
 * Extended page geometry. The historical qwv_page_info() only exposes the
 * display size and rotation; this additive symbol also returns the raw boxes
 * and /UserUnit. Raw boxes are unrotated PDF user-space points (before
 * /UserUnit); width/height are the display size in display points with
 * /UserUnit applied exactly once. Older libraries do not export this symbol.
 */
typedef struct QwvPageInfoEx {
    size_t struct_size;   /* input: sizeof(QwvPageInfoEx); output: size written */
    size_t index;         /* real 0-based page index */
    double media_x0;
    double media_y0;
    double media_x1;
    double media_y1;
    double crop_x0;       /* raw effective CropBox; equals MediaBox when absent */
    double crop_y0;
    double crop_x1;
    double crop_y1;
    double width;         /* display width: rotated CropBox * /UserUnit (once) */
    double height;        /* display height: rotated CropBox * /UserUnit (once) */
    double user_unit;     /* /UserUnit, 1.0 by default */
    int has_crop_box;     /* 1 when /CropBox is present */
    int rotation;         /* normalized 0/90/180/270, clockwise */
} QwvPageInfoEx;

QWV_API int qwv_page_info_ex(void *doc, size_t index, QwvPageInfoEx *out_info) {
    if (out_info == NULL || out_info->struct_size < sizeof(*out_info)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;

    QwPdfViewPageInfo info;
    memset(&info, 0, sizeof(info));
    QwStatus status = qw_pdf_view_page_info((const QwPdfViewDoc *)doc, index,
                                            &info);
    if (status != QW_STATUS_OK) return (int)status;

    out_info->index = info.index;
    out_info->media_x0 = info.media_box.x0;
    out_info->media_y0 = info.media_box.y0;
    out_info->media_x1 = info.media_box.x1;
    out_info->media_y1 = info.media_box.y1;
    out_info->crop_x0 = info.crop_box.x0;
    out_info->crop_y0 = info.crop_box.y0;
    out_info->crop_x1 = info.crop_box.x1;
    out_info->crop_y1 = info.crop_box.y1;
    out_info->width = info.width;
    out_info->height = info.height;
    out_info->user_unit = info.user_unit;
    out_info->has_crop_box = info.has_crop_box;
    out_info->rotation = info.rotation;
    return (int)QW_STATUS_OK;
}

/*
 * Catalog /ViewerPreferences subset. `print_scaling_none` is 1 only for
 * /PrintScaling /None; an absent or different value is 0 (viewer default).
 * This preference is independent of the effective print permission.
 */
typedef struct QwvViewPreferences {
    size_t struct_size;    /* input: sizeof(QwvViewPreferences) */
    int hide_toolbar;
    int hide_menubar;
    int hide_window_ui;
    int fit_window;
    int display_doc_title;
    int direction;         /* 0 L2R, 1 R2L */
    int print_scaling_none;
} QwvViewPreferences;

QWV_API int qwv_view_preferences(void *doc, QwvViewPreferences *out_prefs) {
    if (out_prefs == NULL || out_prefs->struct_size < sizeof(*out_prefs)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_prefs, 0, sizeof(*out_prefs));
    out_prefs->struct_size = sizeof(*out_prefs);
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;

    QwPdfViewPreferences prefs;
    memset(&prefs, 0, sizeof(prefs));
    QwStatus status = qw_pdf_view_preferences((const QwPdfViewDoc *)doc,
                                              &prefs);
    if (status != QW_STATUS_OK) return (int)status;

    out_prefs->hide_toolbar = prefs.hide_toolbar;
    out_prefs->hide_menubar = prefs.hide_menubar;
    out_prefs->hide_window_ui = prefs.hide_window_ui;
    out_prefs->fit_window = prefs.fit_window;
    out_prefs->display_doc_title = prefs.display_doc_title;
    out_prefs->direction = prefs.direction;
    out_prefs->print_scaling_none = prefs.print_scaling_none;
    return (int)QW_STATUS_OK;
}

/*
 * One /PageLabels range. `start_page` is the real 0-based page index; the
 * logical label is derived from prefix/style/start_number. `prefix` is
 * malloc-owned and released by qwv_page_labels_free().
 */
typedef struct QwvPageLabelRange {
    size_t start_page;
    int style;             /* 0 decimal, 1 upper roman, 2 lower roman,
                            * 3 upper alpha, 4 lower alpha */
    int start_number;      /* /St, default 1 */
    char *prefix;          /* malloc-owned /P, never NULL (may be "") */
} QwvPageLabelRange;

QWV_API void qwv_page_labels_free(QwvPageLabelRange *ranges, size_t count) {
    size_t i;
    if (ranges == NULL) return;
    for (i = 0u; i < count; ++i) {
        free(ranges[i].prefix);
    }
    free(ranges);
}

QWV_API int qwv_page_labels(void *doc, QwvPageLabelRange **out_ranges,
                            size_t *out_count) {
    QwPdfViewPageLabel *items = NULL;
    QwvPageLabelRange *ranges = NULL;
    size_t count = 0u;
    size_t i;
    QwStatus status;

    if (out_ranges == NULL || out_count == NULL) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_ranges = NULL;
    *out_count = 0u;
    if (doc == NULL) return (int)QW_STATUS_ERR_INVALID_ARGUMENT;

    status = qw_pdf_view_page_labels((const QwPdfViewDoc *)doc, &items, &count);
    if (status != QW_STATUS_OK) return (int)status;
    if (count == 0u) {
        qw_pdf_view_page_labels_free(items, count);
        return (int)QW_STATUS_OK;
    }
    ranges = (QwvPageLabelRange *)calloc(count, sizeof(*ranges));
    if (ranges == NULL) {
        qw_pdf_view_page_labels_free(items, count);
        return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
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
            return (int)QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    qw_pdf_view_page_labels_free(items, count);
    *out_ranges = ranges;
    *out_count = count;
    return (int)QW_STATUS_OK;
}

/*
 * 页面内容标志（ABI 2 追加导出，旧符号与调用约定不变）。
 * 各字段为三态：-1 未确定/无法可靠判断，0 无，1 有。调用方必须把 -1
 * 当作未知，不得当作 false。out_flags->struct_size 由调用方填入
 * sizeof(QwvPageContentFlags)，只校验下限以便后续追加字段。
 */
typedef struct QwvPageContentFlags {
    size_t struct_size;
    int has_text;
    int has_visible_text;
    int has_searchable_text;
    int has_transparency;
    unsigned int unknown_reason;
} QwvPageContentFlags;

QWV_API int qwv_page_content_flags(void *doc, size_t index,
                                   QwvPageContentFlags *out_flags) {
    QwPdfViewPageContentFlags view;
    QwStatus status;

    if (out_flags == NULL ||
        out_flags->struct_size < sizeof(QwvPageContentFlags)) {
        return (int)QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&view, 0, sizeof(view));
    status = qw_pdf_view_page_content_flags((const QwPdfViewDoc *)doc, index,
                                            &view);
    out_flags->struct_size = sizeof(QwvPageContentFlags);
    if (status != QW_STATUS_OK) {
        out_flags->has_text = -1;
        out_flags->has_visible_text = -1;
        out_flags->has_searchable_text = -1;
        out_flags->has_transparency = -1;
        out_flags->unknown_reason = 0;
        return (int)status;
    }
    out_flags->has_text = view.has_text;
    out_flags->has_visible_text = view.has_visible_text;
    out_flags->has_searchable_text = view.has_searchable_text;
    out_flags->has_transparency = view.has_transparency;
    out_flags->unknown_reason = view.unknown_reason;
    return (int)QW_STATUS_OK;
}

QWV_API int qwv_abi_version(void) {
    return 2;
}
