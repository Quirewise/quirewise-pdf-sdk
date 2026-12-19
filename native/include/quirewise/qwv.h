/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 LumaLeaf. See ../../LICENSE and ../../NOTICE.
 */
/*
 * Quirewise shared-library ABI 3 (qwv_*).
 *
 * This is the public C view of the stable shared-library wrapper built from
 * raster/bindings/quirewise_view_shim.c and raster/bindings/qwv_text.c. The
 * wrapper includes this header and compiles static layout assertions for the
 * 64-bit ABI, so the declarations and the exported implementation cannot drift
 * silently. The Dart bindings and the native verification tools mirror the
 * same layout.
 *
 * ABI 3 is a deliberate break. The version gate is independent of every
 * structure:
 *
 *   1. Load the library and call qwv_abi_version() before reading or filling
 *      any structure. It returns QWV_ABI_VERSION (3) for this ABI.
 *   2. Reject a library whose qwv_abi_version() value is not 3 (for example an
 *      ABI 2 library that returns 2). Do not probe optional symbols and do not
 *      fall back to an older call path.
 *   3. Optionally call qwv_abi_check(QWV_ABI_VERSION), which also takes only
 *      scalar arguments and never reads a structure.
 *   4. Several input/output structures carry their own layout gate
 *      (struct_size, abi_version, reserved). The library validates that gate
 *      before reading or writing any other field. Passing an ABI 2 structure
 *      to a new entry returns QWV_STATUS_ERR_STRUCT_SIZE or
 *      QWV_STATUS_ERR_ABI_MISMATCH without touching the payload.
 *
 * Removed ABI 2 entry points and their replacements are listed in
 * docs/ABI-3.md. ABI 2 callers are not supported by this library.
 *
 * Conventions
 * -----------
 * - `void *doc` is an opaque document handle returned by qwv_open_document();
 *   close it with qwv_close(). A handle is not thread-safe; use one handle per
 *   thread. Read-only page queries are safe concurrently once each thread
 *   holds its own handle.
 * - Coordinates in display space have their origin at the top-left of the
 *   rotated, cropped page, x right, y down, in display points (/UserUnit
 *   applied exactly once). Page user space has its origin at the lower-left of
 *   the unrotated MediaBox, y up, in PDF points. Bitmap output is RGBA8,
 *   top-down, with no row padding.
 * - Strings are UTF-8 without a BOM. Unless a function says otherwise, strings
 *   are NUL-terminated and returned with an explicit byte length (excluding
 *   the NUL). Lengths and offsets are UTF-8 bytes; text interaction offsets are
 *   UTF-16 code units because reader selections and Dart use UTF-16. Surrogate
 *   pairs are never split by a conversion.
 * - Structures begin with:
 *
 *       size_t   struct_size;  input/output: exact sizeof(the structure)
 *       uint32_t abi_version;  must equal QWV_ABI_VERSION
 *       uint32_t reserved;     must be 0
 *
 *   Input structures are validated before any other field is read. Output
 *   structures are validated before any field is written. `struct_size` is
 *   exact in ABI 3: appending fields requires a new ABI.
 * - Functions return a QwvStatus value: 0 on success, a negative error code
 *   otherwise. Status codes 0..-14 mirror the Quirewise core taxonomy; -15 and
 *   -16 are qwv layout-gate failures. qwv_status_name() returns a stable
 *   lower-case token for logging and diagnostics.
 * - Outputs are cleared before work; failure leaves no half-built object.
 *   Additive capability queries are replaced by qwv_capabilities().
 * - A handle is not closed while a call using it is executing. Cancelling an
 *   operation never closes or invalidates the handle.
 * - Host system fonts are read-only and never copied into any package, log or
 *   output. The default font policy never probes host system directories.
 */
#ifndef QUIREWISE_QWV_H
#define QUIREWISE_QWV_H

#include <stddef.h>
#include <stdint.h>

/* Symbol export/import marker. A consumer of the shared library may define
 * QWV_SHARED_IMPORTS (Windows dllimport); the wrapper build defines
 * QWV_SHARED_EXPORTS. On ELF platforms default visibility only matters for the
 * wrapper build; consumers can leave QWV_API empty. */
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

#define QWV_ABI_VERSION 3
#define QWV_VERSION_MAJOR 0
#define QWV_VERSION_MINOR 65
#define QWV_VERSION_PATCH 0
#define QWV_VERSION_STRING "0.65.0"

/* Status values. 0..-14 match the Quirewise core QwStatus taxonomy; -15 and
 * -16 are the ABI 3 layout gate. */
typedef enum QwvStatus {
    QWV_STATUS_OK = 0,
    QWV_STATUS_ERR_INVALID_ARGUMENT = -1,
    QWV_STATUS_ERR_OUT_OF_MEMORY = -2,
    QWV_STATUS_ERR_IO = -3,
    QWV_STATUS_ERR_FORMAT = -4,
    QWV_STATUS_ERR_UNSUPPORTED = -5,
    QWV_STATUS_ERR_DECODE = -6,
    QWV_STATUS_ERR_EMPTY = -8,
    QWV_STATUS_ERR_EXTERNAL_DECODER_REQUIRED = -9,
    QWV_STATUS_ERR_RESOURCE_LIMIT = -11,
    QWV_STATUS_ERR_CANCELLED = -12,
    QWV_STATUS_ERR_SECURITY = -13,
    QWV_STATUS_ERR_INTERNAL = -14,
    QWV_STATUS_ERR_ABI_MISMATCH = -15,
    QWV_STATUS_ERR_STRUCT_SIZE = -16
} QwvStatus;

/* Stable error tokens for qwv-level failures. */
#define QWV_ERROR_ABI_MISMATCH "qwv/abi_mismatch"
#define QWV_ERROR_STRUCT_SIZE "qwv/struct_size"
#define QWV_ERROR_INVALID_ARGUMENT "qwv/invalid_argument"
#define QWV_ERROR_OUT_OF_MEMORY "qwv/out_of_memory"
#define QWV_ERROR_UNSUPPORTED "qwv/unsupported"
#define QWV_ERROR_CANCELLED "qwv/cancelled"
#define QWV_ERROR_SECURITY "qwv/security"

/* ------------------------------------------------------------------ */
/* Version gate and capabilities                                       */

/* Independent version entry. Safe to call before reading any structure or
 * resolving any other symbol. ABI 3 returns QWV_ABI_VERSION (3); an ABI 2
 * library returns 2 and must be rejected by the caller. */
QWV_API int qwv_abi_version(void);

/* Human-readable library version, e.g. "0.65.0". Static storage. */
QWV_API const char *qwv_version_string(void);

/* Returns QWV_STATUS_OK when expected_abi == QWV_ABI_VERSION, otherwise
 * QWV_STATUS_ERR_ABI_MISMATCH. Takes only a scalar argument. */
QWV_API int qwv_abi_check(unsigned expected_abi);

/* Stable lower-case name for a status value; "unknown" for unknown values. */
QWV_API const char *qwv_status_name(int status);

/* Capability bits. */
#define QWV_CAP_RASTER_VIEW (1u << 0)
#define QWV_CAP_RASTER_PRINT (1u << 1)
#define QWV_CAP_RASTER_REGION (1u << 2)
#define QWV_CAP_RASTER_TRUNCATE (1u << 3)
#define QWV_CAP_CANCEL_IN_PROGRESS (1u << 4)
#define QWV_CAP_CANCEL_PRE_START (1u << 5)
#define QWV_CAP_CANCEL_IDEMPOTENT (1u << 6)
#define QWV_CAP_CANCEL_STATE_QUERY (1u << 7)
#define QWV_CAP_FONT_CONFIG (1u << 8)
#define QWV_CAP_FONT_DIAGNOSTICS (1u << 9)
#define QWV_CAP_TEXT_SNAPSHOT (1u << 10)
#define QWV_CAP_TEXT_INTERACTION (1u << 11)
#define QWV_CAP_READING_ORDER (1u << 12)
#define QWV_CAP_PAGE_ANALYSIS (1u << 13)

QWV_API unsigned qwv_capabilities(void);

/* ------------------------------------------------------------------ */
/* Shared value types                                                  */

typedef struct QwvRect {
    double x0;
    double y0;
    double x1;
    double y1;
} QwvRect;

/* Four corners in order: origin, origin+advance, origin+advance+up, origin+up.
 * All points use page user space (points, y up). */
typedef struct QwvQuad {
    double x[4];
    double y[4];
} QwvQuad;

/* ------------------------------------------------------------------ */
/* Document lifetime                                                   */

/* Document-level font policy. Paths are UTF-8; the arrays and strings are
 * borrowed for the duration of the call and copied by the library.
 *
 * Flags:
 *   QWV_FONT_ALLOW_USER_DIRS  use the configured user_dirs, in order;
 *   QWV_FONT_ALLOW_SYSTEM     use system_dirs, or the platform default font
 *                             directories when system_dirs is NULL/0;
 *   QWV_FONT_DETERMINISTIC    ignore user_dirs/system_dirs and use only
 *                             document-embedded programs and built-in assets.
 * The default is QWV_FONT_DEFAULT: system fonts off, no directories configured,
 * and therefore the same offline, deterministic behaviour as deterministic
 * mode. QWV_FONT_DEFAULT is not a compatibility fallback.
 */
#define QWV_FONT_ALLOW_USER_DIRS (1u << 0)
#define QWV_FONT_ALLOW_SYSTEM (1u << 1)
#define QWV_FONT_DETERMINISTIC (1u << 2)
#define QWV_FONT_FLAGS_KNOWN \
    (QWV_FONT_ALLOW_USER_DIRS | QWV_FONT_ALLOW_SYSTEM | QWV_FONT_DETERMINISTIC)
#define QWV_FONT_DEFAULT QWV_FONT_ALLOW_USER_DIRS

typedef struct QwvFontOptions {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    uint32_t flags;            /* QWV_FONT_* */
    uint32_t reserved2;        /* must be 0 */
    size_t user_dir_count;
    const char *const *user_dirs;
    size_t system_dir_count;
    const char *const *system_dirs;
} QwvFontOptions;

/* Fills a default font policy (QWV_FONT_DEFAULT, no directories). */
QWV_API void qwv_font_options_init(QwvFontOptions *options);

/* Opening options. `password` is UTF-8 and may be NULL; `repair_level` is
 * 0 (none), 1 (rebuild structure), 2 (salvage content) or 3 (deep rebuild).
 * `fonts` may be NULL for the default font policy. */
typedef struct QwvOpenOptions {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    const char *password;
    int repair_level;
    uint32_t flags;            /* must be 0 */
    const QwvFontOptions *fonts;
} QwvOpenOptions;

QWV_API void qwv_open_options_init(QwvOpenOptions *options);

/* Opens a PDF from a UTF-8 path. An encrypted document opens successfully in
 * the locked state; use qwv_unlock(). A successful handle owns its snapshot.
 * Returns QWV_STATUS_OK with *out_doc set, or a negative status with
 * *out_doc == NULL. `options` may be NULL for the defaults. */
QWV_API int qwv_open_document(const char *utf8_path,
                              const QwvOpenOptions *options,
                              void **out_doc);

/* Releases the handle. NULL is accepted. */
QWV_API void qwv_close(void *doc);
QWV_API size_t qwv_document_bytes(const void *doc);
QWV_API size_t qwv_repair_count(const void *doc);

/* Supplies a password for a locked document. An empty password is tried as
 * the user password; an owner password grants every permission. */
QWV_API int qwv_unlock(void *doc, const char *password);

/* 0 unlocked, 1 locked, 2 wrong password, -1 invalid argument. */
QWV_API int qwv_lock_state(const void *doc);

/* Document-level font policy. The effective policy is independent per handle;
 * changing it invalidates cached face selections and diagnostics for that
 * handle only. qwv_set_font_options(NULL) resets the handle to the default
 * policy. The returned directory pointers in qwv_font_options() are borrowed
 * and remain valid until the next set/refresh/close on that handle. */
QWV_API int qwv_set_font_options(void *doc, const QwvFontOptions *options);
QWV_API int qwv_font_options(const void *doc, QwvFontOptions *out_options);
QWV_API int qwv_refresh_fonts(void *doc);

/* Font source and selection diagnostics for one page. The query resolves the
 * page layout and all of its glyphs so substitution, missing-glyph, fallback,
 * directory and deterministic-mode events are reported. Items and all three
 * strings are malloc-owned; release them with qwv_font_diagnostics_free(). */
#define QWV_FONT_DIAG_STAGE_SOURCE 0u
#define QWV_FONT_DIAG_STAGE_SELECTION 1u

typedef struct QwvFontDiagnostic {
    uint32_t severity;      /* 0 info, 1 warning, 2 error */
    uint32_t stage;         /* QWV_FONT_DIAG_STAGE_* */
    uint32_t codepoint;     /* 0 for font-level events */
    uint32_t reserved;
    char *code;             /* malloc-owned UTF-8 */
    char *message;          /* malloc-owned UTF-8 */
    char *path;             /* malloc-owned UTF-8 or NULL */
} QwvFontDiagnostic;

QWV_API int qwv_font_diagnostics(void *doc, size_t page_index,
                                 QwvFontDiagnostic **out_items,
                                 size_t *out_count);
QWV_API void qwv_font_diagnostics_free(QwvFontDiagnostic *items,
                                       size_t count);

/* ------------------------------------------------------------------ */
/* Security and metadata                                               */

typedef enum QwvEncryption {
    QWV_ENCRYPTION_UNKNOWN = 0,
    QWV_ENCRYPTION_NONE = 1,
    QWV_ENCRYPTION_ENCRYPTED = 2
} QwvEncryption;

typedef enum QwvLockState {
    QWV_LOCK_UNLOCKED = 0,
    QWV_LOCK_LOCKED = 1,
    QWV_LOCK_WRONG_PASSWORD = 2
} QwvLockState;

typedef enum QwvPrintPermission {
    QWV_PRINT_UNKNOWN = 0,
    QWV_PRINT_ALLOWED = 1,
    QWV_PRINT_REDUCED_QUALITY = 2,
    QWV_PRINT_DENIED = 3
} QwvPrintPermission;

typedef enum QwvSession {
    QWV_SESSION_UNKNOWN = 0,
    QWV_SESSION_NONE = 1,
    QWV_SESSION_USER = 2,
    QWV_SESSION_OWNER = 3
} QwvSession;

typedef struct QwvSecurityInfo {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvEncryption encryption;
    QwvLockState lock_state;
    QwvPrintPermission print_permission;
    QwvSession session;
} QwvSecurityInfo;

/* Fills encryption facts and the effective print permission. UNKNOWN must not
 * be treated as ALLOWED, and a locked handle reports UNKNOWN. On failure the
 * structure is zeroed (encryption UNKNOWN, lock state UNLOCKED is not implied:
 * callers must check the return status). */
QWV_API int qwv_security_info(void *doc, QwvSecurityInfo *out_info);

typedef enum QwvMetadataInfoState {
    QWV_METADATA_INFO_ABSENT = 0,
    QWV_METADATA_INFO_PRESENT = 1,
    QWV_METADATA_INFO_INVALID = 2,
    QWV_METADATA_INFO_UNAVAILABLE = 3
} QwvMetadataInfoState;

typedef enum QwvMetadataFieldState {
    QWV_METADATA_FIELD_ABSENT = 0,
    QWV_METADATA_FIELD_EMPTY = 1,
    QWV_METADATA_FIELD_PRESENT = 2,
    QWV_METADATA_FIELD_INVALID = 3,
    QWV_METADATA_FIELD_UNAVAILABLE = 4
} QwvMetadataFieldState;

/* Metadata strings are malloc-owned UTF-8 copies and remain valid until
 * qwv_metadata_free(); they are independent of the document handle. */
typedef struct QwvMetadataInfo {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvMetadataInfoState info_state;
    QwvMetadataFieldState title_state;
    QwvMetadataFieldState author_state;
    QwvMetadataFieldState subject_state;
    QwvMetadataFieldState keywords_state;
    QwvMetadataFieldState creator_state;
    QwvMetadataFieldState producer_state;
    QwvMetadataFieldState created_state;
    QwvMetadataFieldState modified_state;
    char *title;
    char *author;
    char *subject;
    char *keywords;
    char *creator;
    char *producer;
    char *created;
    char *modified;
} QwvMetadataInfo;

QWV_API int qwv_metadata_info(void *doc, QwvMetadataInfo *out_info);
QWV_API void qwv_metadata_free(QwvMetadataInfo *info);

/* ------------------------------------------------------------------ */
/* Page geometry, preferences, labels, outline, content flags          */

typedef struct QwvPageInfo {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    size_t index;
    double media_x0;
    double media_y0;
    double media_x1;
    double media_y1;
    double crop_x0;
    double crop_y0;
    double crop_x1;
    double crop_y1;
    int has_crop_box;
    int rotation;
    double width;
    double height;
    double user_unit;
} QwvPageInfo;

QWV_API int qwv_page_count(void *doc, size_t *out_count);

/* Fills the raw boxes (unrotated PDF user space), has_crop_box, normalized
 * rotation (0/90/180/270 clockwise), display width/height (rotated effective
 * CropBox times /UserUnit exactly once) and /UserUnit. */
QWV_API int qwv_page_geometry(const void *doc, size_t index,
                              QwvPageInfo *out_info);

typedef struct QwvViewPreferences {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    int hide_toolbar;
    int hide_menubar;
    int hide_window_ui;
    int fit_window;
    int display_doc_title;
    int direction;        /* 0 L2R, 1 R2L */
    int print_scaling_none;
} QwvViewPreferences;

QWV_API int qwv_view_preferences(void *doc, QwvViewPreferences *out_prefs);

/* One /PageLabels range. Array elements are unchanged from ABI 2 and are
 * released with qwv_page_labels_free(). */
typedef struct QwvPageLabelRange {
    size_t start_page;
    int style;
    int start_number;
    char *prefix;
} QwvPageLabelRange;

QWV_API int qwv_page_labels(void *doc, QwvPageLabelRange **out_ranges,
                            size_t *out_count);
QWV_API void qwv_page_labels_free(QwvPageLabelRange *ranges, size_t count);

/* Page content flags. Each field is tri-state: -1 not determined, 0 absent,
 * 1 present. Callers must treat -1 as unknown. */
typedef struct QwvPageContentFlags {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    int has_text;
    int has_visible_text;
    int has_searchable_text;
    int has_transparency;
    uint32_t unknown_reason;
} QwvPageContentFlags;

QWV_API int qwv_page_content_flags(void *doc, size_t index,
                                   QwvPageContentFlags *out_flags);

/* Flattened outline entry. `title` is malloc-owned UTF-8 and may be NULL;
 * release the array with qwv_outline_free(). Array elements keep their ABI 2
 * layout. */
typedef struct QwvOutlineEntry {
    char *title;
    size_t page_index;
    int depth;
    int has_destination;
    int has_xy;
    double x;
    double y;
} QwvOutlineEntry;

QWV_API int qwv_outline(void *doc, QwvOutlineEntry **out_entries,
                        size_t *out_count);
QWV_API void qwv_outline_free(QwvOutlineEntry *entries, size_t count);

/* Page classification (hidden text, scan, OCR, mixed content, duplicates,
 * structure). Values mirror the PDF page-analysis model; the caller owns no
 * memory. A page with an unreadable content stream can still succeed with
 * class UNRECOGNIZED and confidence LOW. */
typedef enum QwvPageClass {
    QWV_PAGE_CLASS_EMPTY = 1,
    QWV_PAGE_CLASS_VECTOR_ONLY = 2,
    QWV_PAGE_CLASS_IMAGE_ONLY = 3,
    QWV_PAGE_CLASS_VISIBLE_TEXT_ONLY = 4,
    QWV_PAGE_CLASS_VISIBLE_TEXT_AND_IMAGE = 5,
    QWV_PAGE_CLASS_HIDDEN_TEXT_ONLY = 6,
    QWV_PAGE_CLASS_HIDDEN_TEXT_AND_IMAGE = 7,
    QWV_PAGE_CLASS_WHITESPACE_TEXT_ONLY = 8,
    QWV_PAGE_CLASS_UNRECOGNIZED = 9
} QwvPageClass;

typedef enum QwvPageConfidence {
    QWV_PAGE_CONFIDENCE_HIGH = 1,
    QWV_PAGE_CONFIDENCE_MEDIUM = 2,
    QWV_PAGE_CONFIDENCE_LOW = 3
} QwvPageConfidence;

/* Page-analysis flags. Names match the PDF analysis model bit positions. */
#define QWV_PAGE_FLAG_HAS_TEXT_LAYER (1u << 0)
#define QWV_PAGE_FLAG_HAS_VISIBLE_TEXT (1u << 1)
#define QWV_PAGE_FLAG_HAS_HIDDEN_TEXT (1u << 2)
#define QWV_PAGE_FLAG_HAS_UNKNOWN_TEXT (1u << 3)
#define QWV_PAGE_FLAG_HAS_REAL_IMAGES (1u << 4)
#define QWV_PAGE_FLAG_HAS_PAGE_COVERING_IMAGE (1u << 5)
#define QWV_PAGE_FLAG_SCAN_CANDIDATE (1u << 6)
#define QWV_PAGE_FLAG_HIDDEN_OCR_LAYER (1u << 7)
#define QWV_PAGE_FLAG_DOUBLE_TEXT_LAYER (1u << 8)
#define QWV_PAGE_FLAG_HAS_VISIBLE_OVERLAP (1u << 9)
#define QWV_PAGE_FLAG_HAS_HIDDEN_DUPLICATE_GROUP (1u << 10)
#define QWV_PAGE_FLAG_HAS_BLANK_TEXT (1u << 11)
#define QWV_PAGE_FLAG_HAS_ACTUAL_TEXT (1u << 12)
#define QWV_PAGE_FLAG_HAS_MARKED_CONTENT (1u << 13)
#define QWV_PAGE_FLAG_HAS_STRUCTURE_TREE (1u << 14)
#define QWV_PAGE_FLAG_PAGE_TAGGED (1u << 15)
#define QWV_PAGE_FLAG_UNTAGGED (1u << 16)
#define QWV_PAGE_FLAG_STRUCTURE_VALID (1u << 17)
#define QWV_PAGE_FLAG_STRUCTURE_CONFLICT (1u << 18)
#define QWV_PAGE_FLAG_HAS_ARTIFACTS (1u << 19)
#define QWV_PAGE_FLAG_HAS_CLOSED_LAYER_TEXT (1u << 20)
#define QWV_PAGE_FLAG_HAS_WHITE_OR_BG_TEXT (1u << 21)
#define QWV_PAGE_FLAG_HAS_OUT_OF_PAGE_TEXT (1u << 22)
#define QWV_PAGE_FLAG_HAS_OUTSIDE_CROP_TEXT (1u << 23)
#define QWV_PAGE_FLAG_HAS_CLIPPED_TEXT (1u << 24)
#define QWV_PAGE_FLAG_HAS_TINY_OR_ZERO_SIZE_TEXT (1u << 25)
#define QWV_PAGE_FLAG_HAS_TRANSPARENT_TEXT (1u << 26)
#define QWV_PAGE_FLAG_HAS_COVERED_TEXT (1u << 27)
#define QWV_PAGE_FLAG_HAS_TYPE3_TEXT (1u << 28)
#define QWV_PAGE_FLAG_HAS_UNMAPPED_TEXT (1u << 29)
#define QWV_PAGE_FLAG_HAS_VECTOR_PAINT (1u << 30)

#define QWV_PAGE_FLAG2_ANALYSIS_INCOMPLETE (1u << 0)
#define QWV_PAGE_FLAG2_CLASS_HEURISTIC (1u << 1)
#define QWV_PAGE_FLAG2_STRUCTURE_TRUNCATED (1u << 2)
#define QWV_PAGE_FLAG2_OC_PARTIAL (1u << 3)
#define QWV_PAGE_FLAG2_COLOR_UNKNOWN_PRESENT (1u << 4)
#define QWV_PAGE_FLAG2_CLIP_APPROXIMATED (1u << 5)

typedef struct QwvPageAnalysis {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    size_t page_index;
    size_t page_count;
    QwvPageClass page_class;
    QwvPageConfidence confidence;
    uint32_t flags;
    uint32_t flags2;
    uint32_t cluster_count;
    uint32_t visible_cluster_count;
    uint32_t hidden_cluster_count;
    uint32_t unknown_cluster_count;
    uint32_t blank_cluster_count;
    uint32_t unmapped_cluster_count;
    uint32_t glyphless_cluster_count;
    uint32_t type3_cluster_count;
    uint32_t tr_hidden_cluster_count;
    uint32_t color_hidden_cluster_count;
    uint32_t alpha_hidden_cluster_count;
    uint32_t geometry_hidden_cluster_count;
    uint32_t layer_hidden_cluster_count;
    uint32_t covered_hidden_cluster_count;
    uint32_t tiny_or_zero_cluster_count;
    uint32_t visible_overlap_cluster_count;
    uint32_t hidden_duplicate_cluster_count;
    uint32_t duplicate_group_count;
    uint32_t actual_text_span_count;
    uint32_t marked_content_count;
    uint32_t mcid_count;
    uint32_t struct_element_count;
    uint32_t conflict_count;
    uint32_t image_count;
    uint32_t page_covering_image_count;
    uint32_t visible_text_bytes;
    uint32_t hidden_text_bytes;
    uint32_t ocr_text_bytes;
    uint32_t unknown_text_bytes;
    uint32_t searchable_text_bytes;
    uint32_t all_text_bytes;
    double page_image_coverage;
    uint32_t diagnostic_count;
    uint32_t reserved2;
} QwvPageAnalysis;

/* Explicit page analysis (hidden text, scan/OCR layers, duplicate layers,
 * structure, geometry visibility). It is opt-in and never changes page_info or
 * content_flags. Locked documents return QWV_STATUS_ERR_SECURITY. */
QWV_API int qwv_page_analysis(void *doc, size_t index,
                              QwvPageAnalysis *out_analysis);

/* ------------------------------------------------------------------ */
/* Text snapshot: clusters, geometry, selection, search, reading order */

#define QWV_TEXT_SNAPSHOT_READING_ORDER (1u << 0)
#define QWV_TEXT_SNAPSHOT_SKIP_GLYPH_IMAGES (1u << 1)
#define QWV_TEXT_SNAPSHOT_FLAGS_KNOWN \
    (QWV_TEXT_SNAPSHOT_READING_ORDER | QWV_TEXT_SNAPSHOT_SKIP_GLYPH_IMAGES)

typedef enum QwvTextVisibility {
    QWV_TEXT_VISIBILITY_UNSPECIFIED = 0,
    QWV_TEXT_VISIBILITY_UNKNOWN = 1,
    QWV_TEXT_VISIBILITY_VISIBLE = 2,
    QWV_TEXT_VISIBILITY_INVISIBLE = 3,
    QWV_TEXT_VISIBILITY_BLANK = 4,
    QWV_TEXT_VISIBILITY_SEMANTIC_ONLY = 5
} QwvTextVisibility;

typedef enum QwvTextWritingMode {
    QWV_TEXT_WRITING_UNKNOWN = 0,
    QWV_TEXT_WRITING_HORIZONTAL = 1,
    QWV_TEXT_WRITING_VERTICAL = 2
} QwvTextWritingMode;

typedef enum QwvTextDirection {
    QWV_TEXT_DIRECTION_UNKNOWN = 0,
    QWV_TEXT_DIRECTION_LTR = 1,
    QWV_TEXT_DIRECTION_RTL = 2,
    QWV_TEXT_DIRECTION_TTB = 3,
    QWV_TEXT_DIRECTION_BTT = 4
} QwvTextDirection;

/* Snapshot classification flags. */
#define QWV_TEXT_FLAG_HAS_TEXT (1u << 0)
#define QWV_TEXT_FLAG_HAS_VISIBLE_TEXT (1u << 1)
#define QWV_TEXT_FLAG_HAS_INVISIBLE_TEXT (1u << 2)
#define QWV_TEXT_FLAG_HAS_UNKNOWN_VISIBILITY (1u << 3)
#define QWV_TEXT_FLAG_HAS_GLYPHLESS_TEXT (1u << 4)
#define QWV_TEXT_FLAG_HAS_UNMAPPED_TEXT (1u << 5)
#define QWV_TEXT_FLAG_HAS_TYPE3_TEXT (1u << 6)
#define QWV_TEXT_FLAG_HAS_REAL_IMAGES (1u << 7)
#define QWV_TEXT_FLAG_HAS_INLINE_IMAGES (1u << 8)
#define QWV_TEXT_FLAG_HAS_FORM_IMAGES (1u << 9)
#define QWV_TEXT_FLAG_HAS_SOFT_MASK_IMAGES (1u << 10)
#define QWV_TEXT_FLAG_SCAN_ONLY (1u << 11)

/* Which layout refinement the snapshot carries. */
#define QWV_TEXT_REFINE_NONE 0u
#define QWV_TEXT_REFINE_COMPLEX (1u << 0)
#define QWV_TEXT_REFINE_BASE_FALLBACK (1u << 1)

/* Reading-order flags (mirror the PDF reading-order model). */
#define QWV_ORDER_COLUMNS_DETECTED (1u << 0)
#define QWV_ORDER_AMBIGUOUS_COLUMNS (1u << 1)
#define QWV_ORDER_SPANNING_ELEMENTS (1u << 2)
#define QWV_ORDER_HEADER_DETECTED (1u << 3)
#define QWV_ORDER_FOOTER_DETECTED (1u << 4)
#define QWV_ORDER_FOOTNOTE_DETECTED (1u << 5)
#define QWV_ORDER_TABLE_DETECTED (1u << 6)
#define QWV_ORDER_FORMULA_DETECTED (1u << 7)
#define QWV_ORDER_STRUCTURE_VERIFIED (1u << 8)
#define QWV_ORDER_STRUCTURE_CONFLICT (1u << 9)
#define QWV_ORDER_UNTAGGED (1u << 10)
#define QWV_ORDER_STRUCTURE_UNMAPPED (1u << 11)
#define QWV_ORDER_GEOMETRY_FALLBACK (1u << 12)
#define QWV_ORDER_ORDER_UNCERTAIN (1u << 13)
#define QWV_ORDER_REORDERED (1u << 14)
#define QWV_ORDER_MIXED_DIRECTION (1u << 15)
#define QWV_ORDER_RTL_COLUMNS (1u << 16)
#define QWV_ORDER_PAGE_CONTINUATION (1u << 17)
#define QWV_ORDER_ARTIFACTS_PRESENT (1u << 18)
#define QWV_ORDER_STRUCTURE_PARTIAL (1u << 19)

typedef struct QwvTextSnapshot QwvTextSnapshot;
typedef struct QwvTextSelection QwvTextSelection;

typedef struct QwvTextInfo {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    size_t page_index;
    size_t page_count;
    size_t line_count;
    size_t cluster_count;
    size_t char_count;
    size_t glyph_count;
    size_t source_count;
    size_t blank_cluster_count;
    size_t invisible_cluster_count;
    size_t unknown_visibility_count;
    size_t glyphless_cluster_count;
    size_t unmapped_cluster_count;
    size_t type3_cluster_count;
    size_t real_image_count;
    size_t xobject_image_count;
    size_t inline_image_count;
    size_t form_image_count;
    size_t smask_image_count;
    size_t synthetic_glyph_image_count;
    size_t diagnostic_count;
    uint32_t flags;
    uint32_t refinement;
    uint32_t reading_order_flags;
    uint32_t reading_order_mode;
} QwvTextInfo;

typedef struct QwvTextLine {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    size_t line_id;
    const char *text;
    size_t text_bytes;
    size_t char_count;
    QwvRect bbox;
    QwvRect ink_bbox;
    double origin_x;
    double origin_y;
    double direction_x;
    double direction_y;
    size_t cluster_count;
    size_t char_quad_count;
    size_t visible_count;
    size_t invisible_count;
    size_t blank_count;
    size_t unknown_visibility_count;
    size_t glyphless_count;
    size_t unmapped_count;
    size_t type3_count;
    size_t paint_first;
    size_t paint_last;
} QwvTextLine;

#define QWV_TEXT_CLUSTER_FLAG_GLYPHLESS (1u << 0)
#define QWV_TEXT_CLUSTER_FLAG_UNMAPPED (1u << 1)
#define QWV_TEXT_CLUSTER_FLAG_TYPE3 (1u << 2)
#define QWV_TEXT_CLUSTER_FLAG_SEMANTIC_ONLY (1u << 3)

typedef struct QwvTextCluster {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    uint32_t cluster;
    uint32_t line;
    QwvTextVisibility visibility;
    QwvTextWritingMode writing_mode;
    QwvTextDirection direction;
    uint32_t flags;
    uint32_t glyph_count;
    uint32_t source_count;
    size_t u16_start;
    size_t u16_end;
    size_t byte_start;
    size_t byte_end;
    double origin_x;
    double origin_y;
    double baseline_x;
    double baseline_y;
    double advance_x;
    double advance_y;
    QwvQuad quad;
} QwvTextCluster;

/* Real source images in paint order (never synthetic glyph images). */
typedef enum QwvImageKind {
    QWV_IMAGE_XOBJECT = 1,
    QWV_IMAGE_INLINE = 2
} QwvImageKind;

#define QWV_IMAGE_FLAG_FORM_SCOPE (1u << 0)
#define QWV_IMAGE_FLAG_FLIP_X (1u << 1)
#define QWV_IMAGE_FLAG_FLIP_Y (1u << 2)
#define QWV_IMAGE_FLAG_SOFT_MASK (1u << 3)
#define QWV_IMAGE_FLAG_IMAGE_MASK (1u << 4)
#define QWV_IMAGE_FLAG_OC (1u << 5)

typedef struct QwvImageInfo {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvImageKind kind;
    uint32_t flags;
    uint32_t paint_index;
    uint32_t occurrence;
    uint32_t inline_index;
    uint32_t scope_kind;
    uint32_t scope_depth;
    int64_t object_number;
    int64_t generation;
    int64_t scope_object_number;
    int64_t scope_generation;
    uint64_t inline_offset;
    const char *resource_name;
    const char *scope_name;
    const char *blend_mode;
    QwvRect bbox;
    QwvQuad quad;
    uint32_t pixel_width;
    uint32_t pixel_height;
    uint32_t bits_per_component;
    uint32_t color_components;
    int is_image_mask;
    int has_smask;
    int has_oc;
    int oc_visible;
    int64_t smask_object_number;
    int64_t smask_generation;
    double fill_alpha;
    double stroke_alpha;
} QwvImageInfo;

/* One warning copied from the layout/semantic build. Strings are borrowed
 * from the snapshot and remain valid until it is closed. */
typedef struct QwvDiagnostic {
    uint32_t severity;      /* 0 info, 1 warning, 2 error */
    uint32_t reserved;
    const char *code;
    const char *message;
    const char *location;
} QwvDiagnostic;

/* Snapshot creation flags:
 *   QWV_TEXT_SNAPSHOT_READING_ORDER  build the logical reading-order line
 *       view and interaction model (multi-column/vertical/RTL/structure/
 *       tables/formulas). The default 0 mode keeps the visual-line view.
 *   QWV_TEXT_SNAPSHOT_SKIP_GLYPH_IMAGES  accepted for uniformity; real source
 *       images are metadata only and synthetic glyph images are never created.
 * Unknown bits are rejected. A locked document returns ERR_SECURITY. */
QWV_API int qwv_text_snapshot_open(void *doc, size_t page_index,
                                   uint32_t flags,
                                   QwvTextSnapshot **out_snapshot);
QWV_API void qwv_text_snapshot_close(QwvTextSnapshot *snapshot);
QWV_API int qwv_text_info(const QwvTextSnapshot *snapshot,
                          QwvTextInfo *out_info);

QWV_API size_t qwv_text_line_count(const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_line(const QwvTextSnapshot *snapshot, size_t index,
                          QwvTextLine *out_line);
QWV_API size_t qwv_text_cluster_count(const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_cluster(const QwvTextSnapshot *snapshot, size_t index,
                             QwvTextCluster *out_cluster);
QWV_API size_t qwv_text_cluster_line(const QwvTextSnapshot *snapshot,
                                     uint32_t cluster);
QWV_API uint32_t qwv_text_line_cluster(const QwvTextSnapshot *snapshot,
                                       size_t line, size_t ordinal);

QWV_API size_t qwv_text_image_count(const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_image(const QwvTextSnapshot *snapshot, size_t index,
                           QwvImageInfo *out_image);
QWV_API size_t qwv_text_diagnostic_count(const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_diagnostic(const QwvTextSnapshot *snapshot, size_t index,
                                QwvDiagnostic *out_diagnostic);

/* Text model and offsets. Source text is the page's logical text: snapshot
 * lines in line order, clusters inside a line in logical order, one U+000A
 * between lines. Normalized text applies the documented search normalization
 * (ligature expansion, optional-diacritic folding, case folding, whitespace
 * folding, line-break hyphen removal). Offsets are UTF-16 code units; byte
 * offsets are UTF-8 bytes. Both length values exclude the terminating NUL. */
QWV_API const char *qwv_text_source_text(const QwvTextSnapshot *snapshot,
                                         size_t *out_bytes);
QWV_API size_t qwv_text_source_utf16_units(const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_source_u16_to_byte(const QwvTextSnapshot *snapshot,
                                        size_t u16, size_t *out_byte);
QWV_API int qwv_text_source_byte_to_u16(const QwvTextSnapshot *snapshot,
                                        size_t byte, size_t *out_u16);
QWV_API int qwv_text_cluster_u16_range(const QwvTextSnapshot *snapshot,
                                       uint32_t cluster, size_t *out_start,
                                       size_t *out_end);
QWV_API int qwv_text_cluster_byte_range(const QwvTextSnapshot *snapshot,
                                        uint32_t cluster, size_t *out_start,
                                        size_t *out_end);
QWV_API int qwv_text_cluster_quad(const QwvTextSnapshot *snapshot,
                                  uint32_t cluster, QwvQuad *out_quad);

QWV_API const char *qwv_text_normalized_text(const QwvTextSnapshot *snapshot,
                                             size_t *out_bytes);
QWV_API size_t qwv_text_normalized_utf16_units(
    const QwvTextSnapshot *snapshot);
QWV_API int qwv_text_normalized_u16_to_byte(const QwvTextSnapshot *snapshot,
                                            size_t u16, size_t *out_byte);
QWV_API int qwv_text_normalized_byte_to_u16(const QwvTextSnapshot *snapshot,
                                            size_t byte, size_t *out_u16);
QWV_API int qwv_text_normalized_unit_span(const QwvTextSnapshot *snapshot,
                                          size_t unit,
                                          size_t *out_logical_start,
                                          size_t *out_logical_end);
QWV_API int qwv_text_normalized_range_to_logical(
    const QwvTextSnapshot *snapshot, size_t norm_start, size_t norm_end,
    size_t *out_logical_start, size_t *out_logical_end);
QWV_API int qwv_text_logical_range_to_normalized(
    const QwvTextSnapshot *snapshot, size_t logical_start, size_t logical_end,
    size_t *out_norm_start, size_t *out_norm_end);

/* Search. Returns the first match at or after from_norm_u16. An empty
 * normalized query or a query past the text reports found == 0 (OK). */
typedef struct QwvTextSearchResult {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    int found;
    uint32_t reserved2;
    size_t norm_start_u16;
    size_t norm_end_u16;
} QwvTextSearchResult;

QWV_API int qwv_text_search(const QwvTextSnapshot *snapshot, const char *query,
                            size_t from_norm_u16,
                            QwvTextSearchResult *out_result);

/* Hit testing in page user space. A miss reports kind NONE and cluster/line
 * UINT32_MAX. `caret_u16` is the logical UTF-16 caret. */
#define QWV_TEXT_HIT_NONE 0
#define QWV_TEXT_HIT_CLUSTER 1

typedef struct QwvTextHit {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    int kind;
    uint32_t cluster;
    uint32_t line;
    int caret_after;
    int reversed_direction;
    size_t caret_u16;
} QwvTextHit;

QWV_API int qwv_text_hit_test(const QwvTextSnapshot *snapshot, double user_x,
                              double user_y, QwvTextHit *out_hit);

/* Selection. A logical range selects every cluster whose logical UTF-16 range
 * intersects it (cluster-boundary expansion; ligatures, combining sequences,
 * ActualText spans and surrogate pairs are never split). A selection owns its
 * clusters, quads and copied UTF-8 text; release it with
 * qwv_text_selection_close(). A point selection with a miss returns
 * QWV_STATUS_ERR_UNSUPPORTED and *out_selection == NULL. */
QWV_API int qwv_text_select_logical(const QwvTextSnapshot *snapshot,
                                    size_t anchor_u16, size_t focus_u16,
                                    QwvTextSelection **out_selection);
QWV_API int qwv_text_select_normalized(const QwvTextSnapshot *snapshot,
                                       size_t norm_anchor_u16,
                                       size_t norm_focus_u16,
                                       QwvTextSelection **out_selection);
QWV_API int qwv_text_select_points(const QwvTextSnapshot *snapshot,
                                   double anchor_x, double anchor_y,
                                   double focus_x, double focus_y,
                                   QwvTextSelection **out_selection);
QWV_API void qwv_text_selection_close(QwvTextSelection *selection);
QWV_API size_t qwv_text_selection_cluster_count(
    const QwvTextSelection *selection);
QWV_API int qwv_text_selection_cluster(const QwvTextSelection *selection,
                                       size_t index, uint32_t *out_cluster);
QWV_API size_t qwv_text_selection_quad_count(
    const QwvTextSelection *selection);
QWV_API int qwv_text_selection_quad(const QwvTextSelection *selection,
                                    size_t index, QwvQuad *out_quad);
QWV_API const char *qwv_text_selection_text(
    const QwvTextSelection *selection, size_t *out_bytes);
QWV_API size_t qwv_text_selection_utf16_units(
    const QwvTextSelection *selection);
QWV_API size_t qwv_text_selection_anchor_u16(
    const QwvTextSelection *selection);
QWV_API size_t qwv_text_selection_focus_u16(
    const QwvTextSelection *selection);
QWV_API size_t qwv_text_selection_start_u16(
    const QwvTextSelection *selection);
QWV_API size_t qwv_text_selection_end_u16(
    const QwvTextSelection *selection);
QWV_API int qwv_text_selection_reversed(
    const QwvTextSelection *selection);

/* Coordinate mapping between page user space, display space (rotated
 * effective CropBox, top-left origin, y down, display points) and device
 * space (a viewport of display space, optional mirror and scale). */
typedef enum QwvTextSpace {
    QWV_TEXT_SPACE_USER = 0,
    QWV_TEXT_SPACE_DISPLAY = 1,
    QWV_TEXT_SPACE_DEVICE = 2
} QwvTextSpace;

typedef struct QwvTextMapping {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvRect crop_box;
    int rotation;
    int reserved2;
    double user_unit;
    double display_width;
    double display_height;
    QwvRect viewport;
    double scale;
    int mirror_x;
    int mirror_y;
    int width;
    int height;
} QwvTextMapping;

QWV_API int qwv_text_mapping_init(const QwvPageInfo *page_info,
                                  const QwvRect *viewport, double scale,
                                  int mirror_x, int mirror_y,
                                  QwvTextMapping *out_mapping);
QWV_API int qwv_text_mapping_point(const QwvTextMapping *mapping,
                                   int from_space, double x, double y,
                                   int to_space, double *out_x, double *out_y);
QWV_API int qwv_text_mapping_quad(const QwvTextMapping *mapping,
                                  int from_space, const QwvQuad *quad,
                                  int to_space, QwvQuad *out_quad);
QWV_API int qwv_text_mapping_device_center_to_user(
    const QwvTextMapping *mapping, int px, int py, double *out_x,
    double *out_y);
QWV_API int qwv_text_hit_test_space(const QwvTextSnapshot *snapshot,
                                    const QwvTextMapping *mapping, int space,
                                    double x, double y, QwvTextHit *out_hit);
QWV_API int qwv_text_select_points_space(
    const QwvTextSnapshot *snapshot, const QwvTextMapping *mapping, int space,
    double anchor_x, double anchor_y, double focus_x, double focus_y,
    QwvTextSelection **out_selection);

/* ------------------------------------------------------------------ */
/* Rasterization: purpose, region, budget, cancellation                */

typedef enum QwvRasterPurpose {
    QWV_RASTER_PURPOSE_VIEW = 0,
    QWV_RASTER_PURPOSE_PRINT = 1
} QwvRasterPurpose;

#define QWV_RASTER_FLAG_ALLOW_TRUNCATED (1u << 0)
#define QWV_RASTER_REPORT_FLAG_TRUNCATED (1u << 0)

typedef struct QwvRasterRequest {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvRasterPurpose purpose;
    uint32_t flags;            /* QWV_RASTER_FLAG_* */
    double scale;              /* device pixels per display point; > 0 */
    size_t max_pixels;         /* 0 = 4096 x 4096 default; must fit budget */
    int has_region;
    uint32_t reserved2;
    double region_x;
    double region_y;
    double region_width;
    double region_height;
    uint64_t operation_id;     /* 0 = no cancellation token */
} QwvRasterRequest;

typedef struct QwvRasterReport {
    size_t struct_size;
    uint32_t abi_version;
    uint32_t reserved;
    QwvRasterPurpose purpose;
    uint32_t flags;            /* QWV_RASTER_REPORT_FLAG_* */
    unsigned char *pixels;     /* malloc-owned RGBA8, top-down; free with qwv_raster_free */
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;
    uint32_t coverage;         /* QW_PDF_RASTER_DIAG_* mask */
    uint32_t reserved2;
    size_t annotations_missing_appearance;
    size_t widgets_missing_appearance;
    int needs_appearances;
    int reserved3;
} QwvRasterReport;

/* Unified renderer. `request` may be NULL for VIEW, scale 1.0, default pixel
 * budget, full page, no cancellation. On success the report owns the pixels;
 * on failure the report is zeroed and no pixels are allocated. A pre-cancelled
 * operation returns ERR_CANCELLED before page work, permission or budget
 * checks. Locked documents return ERR_SECURITY. PRINT requires an effective
 * print permission of ALLOWED or REDUCED_QUALITY; DENIED and UNKNOWN fail
 * closed with ERR_SECURITY (VIEW is unaffected). */
QWV_API int qwv_raster(void *doc, size_t page_index,
                       const QwvRasterRequest *request,
                       QwvRasterReport *out_report);
QWV_API void qwv_raster_free(QwvRasterReport *report);

/* Cooperative cancellation. Ids are process-unique, single-use and tracked up
 * to 64 entries. qwv_operation_cancel() may be called from any thread and is
 * idempotent. A cancelled call leaves the handle usable. */
#define QWV_CANCEL_ACCEPTED 0
#define QWV_CANCEL_ALREADY_REQUESTED 1
#define QWV_CANCEL_TOO_LATE 2
#define QWV_CANCEL_UNKNOWN_OP 3

#define QWV_OPERATION_UNKNOWN 0
#define QWV_OPERATION_QUEUED 1
#define QWV_OPERATION_RUNNING 2
#define QWV_OPERATION_COMPLETED 3
#define QWV_OPERATION_CANCELLED 4
#define QWV_OPERATION_FAILED 5

#define QWV_RELEASE_DONE 0
#define QWV_RELEASE_UNKNOWN 1
#define QWV_RELEASE_BUSY 2

QWV_API int qwv_operation_open(uint64_t *out_operation_id);
QWV_API int qwv_operation_cancel(uint64_t operation_id);
QWV_API int qwv_operation_state(uint64_t operation_id, int *out_state,
                                int *out_status);
QWV_API int qwv_operation_release(uint64_t operation_id);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_QWV_H */
