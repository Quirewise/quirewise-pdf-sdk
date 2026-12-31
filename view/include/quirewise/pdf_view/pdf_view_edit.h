#ifndef QUIREWISE_PDF_VIEW_PDF_VIEW_EDIT_H
#define QUIREWISE_PDF_VIEW_PDF_VIEW_EDIT_H

/*
 * Quirewise PDF SDK edit/scan surface (optional, built only when
 * QUIREWISE_PDF_SDK_BUILD_EDIT=ON, which requires the linked PDF library to be
 * built with QUIREWISE_PDF_BUILD_EDIT=ON and QUIREWISE_PDF_BUILD_SCAN=ON).
 *
 * This is the application-facing consumer of the PDF Edit, Image/Pixel and
 * scan-deskew implementations: callers open a PDF buffer, inspect draws, read
 * or replace pixels, rotate page/draw instances, run Gray8 scan deskew
 * detect/preview/apply, undo/redo and write the edited PDF back.  The lower
 * PDF Edit handle is kept private; errors use the PDF SDK QwError contract and
 * the last error is also available on the handle.
 *
 * The PDF view/document ABI (pdf_view.h, ABI 34) is unchanged; this header has
 * its own ABI version and is only installed when the optional feature is on.
 * Editing requires an unencrypted PDF (qw_pdf_edit_open semantics); scan
 * deskew is the S0 Gray8 same-size policy (IMAGE_ONLY page, one editable
 * 8-bit DeviceGray direct draw).
 */

#include "quirewise/core/core.h"
#include "quirewise/types/status.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_PDF_VIEW_EDIT_ABI_VERSION 1u

typedef struct QwPdfViewEdit QwPdfViewEdit;

/* One immutable-at-open draw descriptor (mirrors the PDF Edit enumeration,
 * using only SDK-owned scalar fields). */
typedef struct QwPdfViewEditDrawInfo {
    size_t struct_size;          /* input: 0 or sizeof(this struct) */
    uint64_t instance_id;        /* stable id; pass to find/replace/rotate */
    size_t page_index;           /* 0-based page order */
    uint32_t width;              /* image pixels */
    uint32_t height;
    int bits_per_component;      /* 8 when editable */
    int components;              /* 1 DeviceGray, 3 DeviceRGB */
    int editable;                /* 1 when pixel read/replace is supported */
} QwPdfViewEditDrawInfo;

typedef struct QwPdfViewEditScanDetection {
    size_t struct_size;              /* input: 0 or sizeof(this struct) */
    int eligible;                    /* 1 when the scan eligibility policy passes */
    int detected;                    /* 1 when Vision state is FOUND */
    uint32_t detection_state;        /* 0 NONE, 1 LOW_CONFIDENCE, 2 FOUND */
    double baseline_angle_degrees;
    double correction_angle_degrees;
    double confidence;
    uint64_t ink_pixels;
    uint32_t width;
    uint32_t height;
    uint64_t draw_instance_id;
    char reason[64];                 /* static token copied into the struct */
} QwPdfViewEditScanDetection;

typedef struct QwPdfViewEditScanPreview {
    size_t struct_size;              /* input: 0 or sizeof(this struct) */
    uint32_t detection_state;
    double baseline_angle_degrees;
    double correction_angle_degrees;
    double confidence;
    uint64_t ink_pixels;
    uint64_t draw_instance_id;
    uint32_t source_width;
    uint32_t source_height;
    uint32_t rotated_width;
    uint32_t rotated_height;
    uint32_t crop_x;
    uint32_t crop_y;
    uint32_t width;                  /* == source dimensions */
    uint32_t height;
    uint8_t *pixels;                 /* malloc-owned tight Gray8; NULL on error */
    size_t pixels_size;              /* width * height */
    char reason[64];
} QwPdfViewEditScanPreview;

typedef struct QwPdfViewEditScanApplyInfo {
    size_t struct_size;              /* input: 0 or sizeof(this struct) */
    uint32_t detection_state;
    double baseline_angle_degrees;
    double correction_angle_degrees;
    double confidence;
    uint64_t ink_pixels;
    uint64_t draw_instance_id;
    uint32_t width;
    uint32_t height;
} QwPdfViewEditScanApplyInfo;

/* Opens an unencrypted PDF from memory.  The bytes are copied by the edit
 * model; `limits` may be NULL for defaults.  On failure *out_edit is NULL and
 * `error` (when non-NULL) describes the first stable error. */
QW_API QwStatus qw_pdf_view_edit_open_memory(
    const void *data, size_t size, const QwLimits *limits,
    QwPdfViewEdit **out_edit, QwError *error);

/* Releases the handle; NULL is accepted. */
QW_API void qw_pdf_view_edit_close(QwPdfViewEdit *edit);

/* Last error recorded on the handle (including read-only draw/lookup/pixel
 * query failures); NULL for a NULL handle.  The pointer is owned by the
 * handle and valid until the next call on it or close. */
QW_API const QwError *qw_pdf_view_edit_last_error(const QwPdfViewEdit *edit);

QW_API size_t qw_pdf_view_edit_page_count(const QwPdfViewEdit *edit);
QW_API size_t qw_pdf_view_edit_draw_count(const QwPdfViewEdit *edit);

/* Enumerates/finds a draw by global index or stable instance id.  On error
 * *out_draw is zeroed when non-NULL. */
QW_API QwStatus qw_pdf_view_edit_draw_at(
    const QwPdfViewEdit *edit, size_t index,
    QwPdfViewEditDrawInfo *out_draw, QwError *error);
QW_API QwStatus qw_pdf_view_edit_find_draw(
    const QwPdfViewEdit *edit, uint64_t instance_id,
    QwPdfViewEditDrawInfo *out_draw, QwError *error);

/* Borrowed decoded pixels for an editable draw: width*height Gray8 or
 * width*height*3 RGB24, top-down tight.  Valid until the next mutating call
 * or close.  On error *out_pixels is NULL and *out_size is 0. */
QW_API QwStatus qw_pdf_view_edit_read_pixels(
    const QwPdfViewEdit *edit, uint64_t instance_id,
    const uint8_t **out_pixels, size_t *out_size, QwError *error);

/* Replaces one draw in place (same dimensions required by the PDF Edit API).
 * RGBA input must be opaque; Gray input may carry straight alpha (NULL or
 * all-255 alpha removes an existing SMask).  Each successful call adds one
 * history revision and is undoable.  A non-opaque Gray replacement creates
 * an /SMask target, which the PDF Edit pixel gate marks non-editable: until
 * an undo or another replacement removes/replaces the SMask, read_pixels on
 * that draw returns pdf/edit_image_unsupported (the serialized PDF still
 * carries the Gray image and SMask). */
QW_API QwStatus qw_pdf_view_edit_replace_draw_rgba8(
    QwPdfViewEdit *edit, uint64_t instance_id, uint32_t width,
    uint32_t height, const uint8_t *rgba, size_t rgba_size, QwError *error);
QW_API QwStatus qw_pdf_view_edit_replace_draw_gray8_alpha(
    QwPdfViewEdit *edit, uint64_t instance_id, uint32_t width,
    uint32_t height, const uint8_t *gray, size_t gray_size,
    const uint8_t *alpha, size_t alpha_size, QwError *error);

/* Opaque 8-bit DeviceGray (components=1) or DeviceRGB (components=3)
 * replacement through the PDF Edit image8 API.  `encoding` is
 * QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_LOSSLESS (unfiltered samples) or
 * ..._JPEG (baseline JFIF JPEG; explicitly lossy and rejected with
 * status -5 / code "pdf/edit_lossy_not_allowed" when allow_lossy is zero,
 * leaving the target untouched).  Samples are top-down tight 8-bit bytes of
 * length width*height*components; one undoable revision and journal event 13
 * are recorded (undo/redo/project replay). */
#define QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_LOSSLESS 0u
#define QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_JPEG 1u
QW_API QwStatus qw_pdf_view_edit_replace_draw_image8(
    QwPdfViewEdit *edit, uint64_t instance_id, uint32_t width,
    uint32_t height, int components, const uint8_t *samples,
    size_t samples_size, uint32_t encoding, int allow_lossy, QwError *error);

/* Rotation consumers: one draw instance or one whole page, multiples of 90
 * degrees clockwise (negative/higher values normalized by the PDF Edit API).
 * These use the shared position/rotation implementation; one undoable
 * revision each. */
QW_API QwStatus qw_pdf_view_edit_rotate_draw(
    QwPdfViewEdit *edit, uint64_t instance_id, int degrees, QwError *error);
QW_API QwStatus qw_pdf_view_edit_page_rotate(
    QwPdfViewEdit *edit, size_t page_index, int degrees, QwError *error);

QW_API int qw_pdf_view_edit_can_undo(const QwPdfViewEdit *edit);
QW_API int qw_pdf_view_edit_can_redo(const QwPdfViewEdit *edit);
QW_API QwStatus qw_pdf_view_edit_undo(QwPdfViewEdit *edit, QwError *error);
QW_API QwStatus qw_pdf_view_edit_redo(QwPdfViewEdit *edit, QwError *error);

/* Serializes the edited PDF into a malloc-owned buffer (free with
 * qw_pdf_view_edit_free) and its byte length.  On error *out_data is NULL and
 * *out_size is 0. */
QW_API QwStatus qw_pdf_view_edit_write_memory(
    QwPdfViewEdit *edit, uint8_t **out_data, size_t *out_size, QwError *error);
QW_API void qw_pdf_view_edit_free(void *memory);

/* Gray8 scan deskew S0 consumer.  Mirrors the PDF Edit scan API: detect is
 * read-only; preview returns malloc-owned Gray pixels (destroy with
 * qw_pdf_view_edit_scan_preview_destroy) and never mutates; apply commits one
 * Gray replacement (journal event 11) with undo/redo/save/reopen semantics.
 * Low-confidence/absent, ineligible, RGB/colour and budget failures leave the
 * editor/history/output unchanged and zero the output structs. */
QW_API QwStatus qw_pdf_view_edit_scan_detect(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanDetection *out, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_preview(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanPreview *out, QwError *error);
QW_API void qw_pdf_view_edit_scan_preview_destroy(
    QwPdfViewEditScanPreview *preview);
QW_API QwStatus qw_pdf_view_edit_scan_apply(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error);

/* Expanded-canvas scan consumers (mirroring the PDF Edit expanded API):
 * preview keeps the complete rotated Gray8 canvas (length/height = rotated
 * dimensions, crop_x/crop_y = 0, reason "scan.preview_expanded_ready") and
 * apply commits it through the R2 resized Gray replacement (event 11).  The
 * returned preview struct uses the same layout as the cropped preview. */
QW_API QwStatus qw_pdf_view_edit_scan_preview_expanded(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanPreview *out, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_apply_expanded(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error);

/* Page-box reframe consumer (ALG3 PDF scan page-box contract): expands the
 * effective /MediaBox and an explicit/inherited /CropBox so the placed
 * rectangle of the single scan-eligible image draw fits the page frame; one
 * COW revision + journal event 12, no-op when it already fits.  All fields
 * mirror QwPdfEditScanReframeInfo with plain SDK-owned scalars. */
typedef struct QwPdfViewEditScanReframeInfo {
    size_t struct_size;              /* input: 0 or sizeof(this struct) */
    double placed_x0;
    double placed_y0;
    double placed_x1;
    double placed_y1;
    double media_box[4];
    double crop_box[4];
    double new_media_box[4];
    double new_crop_box[4];
    int media_expanded;
    int crop_expanded;
    int crop_written;
    char reason[64];
} QwPdfViewEditScanReframeInfo;

QW_API QwStatus qw_pdf_view_edit_scan_reframe_expanded(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanReframeInfo *out, QwError *error);

/* Capture-correction consumers (mirroring the PDF Edit scan geometry API):
 * document-quad detection, perspective rectification, column dewarp and
 * arbitrary rectangle crop on the single editable 8-bit DeviceGray/DeviceRGB
 * draw of an eligible IMAGE_ONLY page.  Vision only estimates
 * (qwv_detect_document_quad / qwv_estimate_dewarp); ImgProc performs the
 * pixel mapping.  preview never mutates and returns malloc-owned tight
 * samples in QwPdfViewEditScanPreview (Gray8 or RGB24, `pixels_size` reflects
 * the components); destroy with qw_pdf_view_edit_scan_preview_destroy.  apply
 * commits one lossless replacement (Gray event 11, RGB image8 event 13) with
 * the R2 wrapper when dimensions change, so undo/redo/save/reopen work.
 * Perspective and dewarp apply only on Vision state FOUND; non-FOUND results
 * return status -5 with pdf/scan_quad_low_confidence / pdf/scan_quad_not_detected
 * / pdf/scan_dewarp_low_confidence / pdf/scan_dewarp_not_detected and zero the
 * outputs.  Crop takes a half-open source rectangle; out-of-range returns
 * pdf/scan_crop_out_of_range, zero dimensions pdf/edit_invalid_argument.
 * Ineligible pages (multiple draws, vector text, annotations) return
 * pdf/scan_not_eligible; every failure leaves the editor, history and bytes
 * unchanged (no flattening, no fallback).  When PDF Edit is built without
 * scan, all entry points return pdf/scan_not_built. */
typedef struct QwPdfViewEditScanQuadInfo {
    size_t struct_size;              /* input: 0 or sizeof(this struct) */
    int eligible;                    /* 1 when the scan eligibility gate passes */
    int detected;                    /* 1 only when Vision state is FOUND */
    uint32_t detection_state;        /* 0 NONE, 1 LOW_CONFIDENCE, 2 FOUND */
    double corners[8];               /* TL,TR,BR,BL x,y in source pixels */
    double homography[9];            /* canonical rect -> source (valid on FOUND) */
    double confidence;
    double line_rms;
    double area_fraction;
    uint32_t source_width;
    uint32_t source_height;
    uint32_t rect_width;
    uint32_t rect_height;
    uint64_t draw_instance_id;
    char reason[64];                 /* static token copied into the struct */
} QwPdfViewEditScanQuadInfo;

QW_API QwStatus qw_pdf_view_edit_scan_detect_quad(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanQuadInfo *out, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_preview_perspective(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanPreview *out, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_apply_perspective(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_preview_dewarp(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanPreview *out, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_apply_dewarp(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_preview_crop(
    QwPdfViewEdit *edit, size_t page_index, uint32_t x, uint32_t y,
    uint32_t width, uint32_t height, QwPdfViewEditScanPreview *out,
    QwError *error);
QW_API QwStatus qw_pdf_view_edit_scan_apply_crop(
    QwPdfViewEdit *edit, size_t page_index, uint32_t x, uint32_t y,
    uint32_t width, uint32_t height, QwPdfViewEditScanApplyInfo *out_info,
    QwError *error);

#ifdef __cplusplus
}
#endif

#endif
