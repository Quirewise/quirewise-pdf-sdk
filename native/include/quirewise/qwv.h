/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 LumaLeaf. See ../../LICENSE and ../../NOTICE.
 */
/*
 * Quirewise shared-library ABI 2 (qwv_*).
 *
 * This is the public C view of the stable shared-library wrapper built from
 * raster/bindings/quirewise_view_shim.c. The shim includes this header and
 * compiles static assertions for the x64 layout, so the declarations here and
 * the exported implementation cannot drift silently. The caller-facing
 * contract is documented per group below; the Dart bindings, the Python
 * verification scripts and the documentation mirror the same layout.
 *
 * Conventions:
 *   - `void *doc` is an opaque handle returned by qwv_open_file*(); close it
 *     with qwv_close(). A handle is not thread-safe; one handle per thread.
 *   - Coordinates in display space have their origin at the top-left of the
 *     rotated, cropped page, x right, y down, in display points (/UserUnit
 *     applied exactly once). Bitmap output is RGBA, top-down.
 *   - Functions return a QwStatus value from quirewise/types/status.h
 *     (0 = OK, negative = error, also documented in the Rust-free form:
 *     -1 argument, -2 out of memory, -3 io, -4 format, -5 unsupported,
 *     -6 decode, -8 empty, -9 external decoder, -11 resource limit,
 *     -12 cancelled, -13 security, -14 internal). New additive symbols keep
 *     ABI 2; old libraries do not export them and callers must probe.
 *   - Unless stated otherwise, output buffers are zeroed before work so a
 *     failure does not leave stale pointers.
 */
#ifndef QUIREWISE_QWV_H
#define QUIREWISE_QWV_H

#include <stddef.h>
#include <stdint.h>

/* Symbol export/import marker. A consumer of the shared library may define
 * QWV_SHARED_IMPORTS (Windows dllimport); the wrapper build defines
 * QWV_SHARED_EXPORTS. On ELF platforms the default visibility only matters
 * for the wrapper build; consumers can leave QWV_API empty. */
#ifndef QWV_API
#  if defined(_WIN32)
#    if defined(QWV_SHARED_EXPORTS)
#      define QWV_API __declspec(dllexport)
#    elif defined(QWV_SHARED_IMPORTS)
#      define QWV_API __declspec(dllimport)
#    else
#      define QWV_API
#    endif
#  elif defined(QWV_SHARED_EXPORTS)
#    define QWV_API __attribute__((visibility("default")))
#  else
#    define QWV_API
#  endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* qwv_abi_version() returns this value. ABI 2 is preserved across all
 * additive symbols below; 16 legacy symbols keep their signatures. */
#define QWV_ABI_VERSION 2

/* ------------------------------------------------------------------ */
/* Document                                                            */

QWV_API int qwv_abi_version(void);
QWV_API int qwv_open_file(const char *utf8_path, const char *password,
                          void **out_doc);
QWV_API int qwv_open_file_with_repair(const char *utf8_path,
                                       const char *password, int level,
                                       void **out_doc);
QWV_API void qwv_close(void *doc);
QWV_API size_t qwv_repair_count(const void *doc);
QWV_API size_t qwv_document_bytes(const void *doc);
QWV_API int qwv_unlock(void *doc, const char *password);
QWV_API int qwv_lock_state(void *doc);

/* ------------------------------------------------------------------ */
/* Security / effective print permission (U01, additive in ABI 2)      */

/*
 * Older libraries do not export this symbol; consumers must probe it and
 * keep the permission unknown when it is absent. The struct is versioned by
 * struct_size and fields are never reordered.
 */
typedef struct QwvSecurityInfo {
    size_t struct_size;       /* sizeof(QwvSecurityInfo) on input */
    int encryption;           /* 0 unknown, 1 none, 2 encrypted */
    int lock_state;           /* 0 unlocked, 1 locked, 2 wrong password */
    int print_permission;     /* 0 unknown, 1 allowed, 2 reduced, 3 denied */
    int session;              /* 0 unknown, 1 none, 2 user, 3 owner */
} QwvSecurityInfo;

QWV_API int qwv_security_info(void *doc, QwvSecurityInfo *out_info);

/* ------------------------------------------------------------------ */
/* Document metadata (U05, additive in ABI 2)                          */

/*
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

QWV_API int qwv_metadata_info(void *doc, QwvMetadataInfo *out_info);
QWV_API void qwv_metadata_free(QwvMetadataInfo *info);

/* ------------------------------------------------------------------ */
/* Page geometry, labels, viewer preferences and content flags         */

QWV_API int qwv_page_count(void *doc, size_t *out_count);
QWV_API int qwv_page_info(void *doc, size_t index, double *out_width,
                          double *out_height, int *out_rotation);

/*
 * Extended page geometry (U08). The historical qwv_page_info() only exposes
 * the display size and rotation; this additive symbol also returns the raw
 * boxes and /UserUnit. Raw boxes are unrotated PDF user-space points (before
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

QWV_API int qwv_page_info_ex(void *doc, size_t index, QwvPageInfoEx *out_info);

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

QWV_API int qwv_view_preferences(void *doc, QwvViewPreferences *out_prefs);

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

QWV_API int qwv_page_labels(void *doc, QwvPageLabelRange **out_ranges,
                            size_t *out_count);
QWV_API void qwv_page_labels_free(QwvPageLabelRange *ranges, size_t count);

/*
 * Page content flags (U09, additive in ABI 2). Each field is tri-state:
 * -1 not determined, 0 absent, 1 present. Callers must treat -1 as unknown,
 * never as false. out_flags->struct_size is filled by the caller and only a
 * lower bound is checked so future fields can be appended.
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
                                   QwvPageContentFlags *out_flags);

/* ------------------------------------------------------------------ */
/* Outline and page text                                               */

/*
 * Outline entry (flattened depth-first). `title` is malloc-owned UTF-8 and
 * may be NULL; release the array with qwv_outline_free().
 */
typedef struct QwvOutlineEntry {
    char *title;          /* malloc-owned UTF-8, may be NULL */
    size_t page_index;
    int depth;            /* 0 = top level */
    int has_destination;
    int has_xy;
    double x;
    double y;
} QwvOutlineEntry;

QWV_API int qwv_outline(void *doc, QwvOutlineEntry **out_entries,
                        size_t *out_count);
QWV_API void qwv_outline_free(QwvOutlineEntry *entries, size_t count);

/*
 * One flattened page text run; coordinates use the view layer's convention
 * (PDF user-space-like origin, y up). `text`/`font_name` are malloc-owned and
 * may be NULL. Release the array with qwv_page_text_free().
 */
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
                          size_t *out_count);
QWV_API void qwv_page_text_free(QwvTextRun *runs, size_t count);

/* ------------------------------------------------------------------ */
/* Raster: legacy, diagnostics, purpose, region, budget, cancellation  */

/*
 * Output-purpose support for qwv_raster_page_for_purpose(). The purpose mask
 * is a capability probe: bit 0 = VIEW, bit 1 = PRINT. qwv_raster_page() and
 * ABI 2 are unchanged; old callers keep legacy screen painting, and a caller
 * that needs PRINT must not fall back to the old symbol.
 *
 * NOTE: these purpose numbers (0 = VIEW, 1 = PRINT) are NOT the numbers used
 * by QwvRasterRequest.purpose (0 = legacy, 1 = VIEW, 2 = PRINT). Never mix
 * the two; new callers should use qwv_raster_page_ex() or the
 * QWV_RASTER_REQUEST_* constants.
 */
#define QWV_RASTER_PURPOSE_VIEW 0
#define QWV_RASTER_PURPOSE_PRINT 1

QWV_API unsigned qwv_raster_purpose_mask(void);

/* Renders page `index` for an explicit output purpose (0 = VIEW, 1 = PRINT).
 * Optional out parameters may be NULL; outputs are zeroed before work. The
 * legacy qwv_raster_page() keeps legacy painting. Release pixels with
 * qwv_free_pixels() or qwv_raster_report_free() as appropriate. */
QWV_API int qwv_raster_page_for_purpose(
    void *doc, size_t index, double scale, size_t max_pixels, int purpose,
    unsigned char **out_pixels, int *out_width, int *out_height,
    size_t *out_bytes, size_t *out_skipped, size_t *out_missing_appearance,
    size_t *out_missing_widgets, int *out_needs_appearances);

/* Legacy whole-page render. Pixels are malloc-owned; free with
 * qwv_free_pixels(). Locked documents return -13. */
QWV_API int qwv_raster_page(void *doc, size_t index, double scale,
                            size_t max_pixels, unsigned char **out_pixels,
                            int *out_width, int *out_height, size_t *out_bytes,
                            size_t *out_skipped);

QWV_API void qwv_free_pixels(void *pixels);
QWV_API int qwv_raster_abi_version(void);
QWV_API unsigned int qwv_raster_diagnostic_coverage(void);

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

/* Unified region + budget + purpose + cancellation renderer. purpose 0 keeps
 * the historical painting; 1/2 use the U03 purpose-aware entry and fill the
 * appended U03 fields. operation_id 0 keeps the historical synchronous call;
 * a non-zero id binds the U07 cancellation token before page/security/budget
 * work, so a pre-cancelled operation returns -12 first. All outputs are
 * returned in one call; the report owns the pixels and is released with
 * qwv_raster_report_free(). */
QWV_API int qwv_raster_page_ex(void *doc, size_t index,
                               const QwvRasterRequest *request,
                               QwvRasterReport *out_report);

/* Same render as qwv_raster_page() but with allow_truncated and a report
 * carrying truncated/ops_applied/coverage. On failure the report is zeroed
 * and no pixels are allocated; on success release with
 * qwv_raster_report_free(). */
QWV_API int qwv_raster_page_report(void *doc, size_t index, double scale,
                                   size_t max_pixels, int allow_truncated,
                                   QwvRasterReport *out_report);
QWV_API void qwv_raster_report_free(QwvRasterReport *report);

/*
 * Cooperative cancellation and single-operation lifecycle (U07, additive in
 * ABI 2). qwv_operation_open() reserves a process-unique id (single use,
 * at most 64 tracked entries); cancel may be called from any thread and is
 * idempotent. A queued cancel makes the call return -12 before page work or
 * pixel allocation; a running cancel is observed at the next checkpoint.
 * After a cancelled call the handle stays usable until qwv_close(); do not
 * close the handle while a call is still executing. Old libraries miss these
 * symbols: callers must probe and report unsupported, never silently fall
 * back to a non-cancellable render.
 *
 * qwv_raster_page_cancellable() is the ABI 2 fallback for whole-page legacy
 * renders: it has no truncated output, so callers needing truncation
 * diagnostics must use qwv_raster_page_ex()/qwv_raster_page_report().
 */
#define QWV_CANCEL_CAP_IN_PROGRESS 1u
#define QWV_CANCEL_CAP_PRE_START 2u
#define QWV_CANCEL_CAP_IDEMPOTENT 4u
#define QWV_CANCEL_CAP_STATE_QUERY 8u

QWV_API unsigned int qwv_cancel_capabilities(void);
QWV_API int qwv_operation_open(unsigned long long *out_operation_id);
QWV_API int qwv_operation_cancel(unsigned long long operation_id);
QWV_API int qwv_operation_state(unsigned long long operation_id,
                                int *out_state, int *out_status);
QWV_API int qwv_operation_release(unsigned long long operation_id);
QWV_API int qwv_raster_page_cancellable(
    void *doc, size_t index, double scale, size_t max_pixels,
    int allow_truncated, unsigned long long operation_id,
    unsigned char **out_pixels, int *out_width, int *out_height,
    size_t *out_bytes, size_t *out_skipped);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_QWV_H */
