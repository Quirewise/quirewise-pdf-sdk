/* Quirewise PDF SDK optional edit/scan consumer.
 *
 * This translation unit is compiled only when QUIREWISE_PDF_SDK_BUILD_EDIT=ON
 * and wraps the public PDF Edit API (which must itself be built with EDIT and
 * SCAN).  It is a real C11 product consumer: callers open a PDF buffer,
 * inspect/read/replace draws, rotate page/draw instances, run scan deskew
 * detect/preview/apply, undo/redo and serialize the edited PDF.  The lower
 * QwPdfEdit handle stays private to this component. */

#include "quirewise/pdf_view/pdf_view_edit.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/report.h"
#include "quirewise/pdf/pdf_edit.h"

struct QwPdfViewEdit {
    QwPdfEdit *pdf_edit;
    QwError last_error;
};

static QwStatus qw_pve_fail(QwPdfViewEdit *handle, QwStatus status,
                            const char *code, const char *message,
                            QwError *error) {
    QwError value;
    qw_error_clear(&value);
    qw_error_set(&value, status,
                 code != NULL ? code : "pdf/view/edit_failed",
                 message != NULL ? message : "PDF edit operation failed");
    if (handle != NULL) handle->last_error = value;
    if (error != NULL) *error = value;
    return status;
}

static QwStatus qw_pve_fail_report(QwPdfViewEdit *handle, QwStatus status,
                                   const QwReport *report,
                                   const char *fallback_code,
                                   const char *fallback_message,
                                   QwError *error) {
    const QwError *recorded =
        report != NULL ? qw_report_error(report) : NULL;
    if (recorded != NULL && recorded->status != QW_STATUS_OK) {
        if (handle != NULL) handle->last_error = *recorded;
        if (error != NULL) *error = *recorded;
        return recorded->status;
    }
    return qw_pve_fail(handle, status, fallback_code, fallback_message, error);
}

static void qw_pve_copy_text(char *dst, size_t capacity, const char *src) {
    size_t length;
    if (dst == NULL || capacity == 0u) return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    length = strlen(src);
    if (length >= capacity) length = capacity - 1u;
    memcpy(dst, src, length);
    dst[length] = '\0';
}

static QwStatus qw_pve_out_struct(void *out, size_t given, size_t expected,
                                  QwPdfViewEdit *handle, QwError *error) {
    if (out == NULL) {
        return qw_pve_fail(handle, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "an output structure is required", error);
    }
    if (given != 0u && given != expected) {
        memset(out, 0, expected);
        return qw_pve_fail(handle, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "output struct_size is invalid", error);
    }
    memset(out, 0, expected);
    return QW_STATUS_OK;
}

static void qw_pve_fill_draw(const QwPdfEditDraw *source,
                             QwPdfViewEditDrawInfo *target) {
    target->instance_id = source->instance_id;
    target->page_index = source->page_index;
    target->width = source->width;
    target->height = source->height;
    target->bits_per_component = source->bits_per_component;
    target->components = source->components;
    target->editable = source->editable;
}

QwStatus qw_pdf_view_edit_open_memory(const void *data, size_t size,
                                      const QwLimits *limits,
                                      QwPdfViewEdit **out_edit,
                                      QwError *error) {
    QwReport *report;
    QwPdfEdit *pdf_edit = NULL;
    QwPdfViewEdit *handle;
    QwStatus status;

    if (out_edit == NULL) {
        return qw_pve_fail(NULL, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "out_edit must be non-NULL", error);
    }
    *out_edit = NULL;
    if (data == NULL || size == 0u) {
        return qw_pve_fail(NULL, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "PDF bytes and size are required", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(NULL, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the open report", error);
    }
    status = qw_pdf_edit_open((const uint8_t *)data, size, limits, report,
                              &pdf_edit);
    if (status != QW_STATUS_OK || pdf_edit == NULL) {
        status = qw_pve_fail_report(NULL, status, report,
                                    "pdf/view/edit_open_failed",
                                    "cannot open the PDF for editing", error);
        qw_report_destroy(report);
        return status;
    }
    qw_report_destroy(report);
    handle = (QwPdfViewEdit *)calloc(1u, sizeof(*handle));
    if (handle == NULL) {
        qw_pdf_edit_close(pdf_edit);
        return qw_pve_fail(NULL, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the edit handle", error);
    }
    handle->pdf_edit = pdf_edit;
    qw_error_clear(&handle->last_error);
    *out_edit = handle;
    return QW_STATUS_OK;
}

void qw_pdf_view_edit_close(QwPdfViewEdit *edit) {
    if (edit == NULL) return;
    qw_pdf_edit_close(edit->pdf_edit);
    edit->pdf_edit = NULL;
    free(edit);
}

const QwError *qw_pdf_view_edit_last_error(const QwPdfViewEdit *edit) {
    return edit != NULL ? &edit->last_error : NULL;
}

size_t qw_pdf_view_edit_page_count(const QwPdfViewEdit *edit) {
    return edit != NULL && edit->pdf_edit != NULL
               ? qw_pdf_edit_page_count(edit->pdf_edit)
               : 0u;
}

size_t qw_pdf_view_edit_draw_count(const QwPdfViewEdit *edit) {
    return edit != NULL && edit->pdf_edit != NULL
               ? qw_pdf_edit_draw_count(edit->pdf_edit)
               : 0u;
}

QwStatus qw_pdf_view_edit_draw_at(const QwPdfViewEdit *edit, size_t index,
                                  QwPdfViewEditDrawInfo *out_draw,
                                  QwError *error) {
    QwPdfEditDraw draw;
    QwStatus status;

    status = qw_pve_out_struct(out_draw,
                               out_draw != NULL ? out_draw->struct_size : 0u,
                               sizeof(*out_draw),
                               (QwPdfViewEdit *)edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail((QwPdfViewEdit *)edit,
                           QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    memset(&draw, 0, sizeof(draw));
    status = qw_pdf_edit_draw_at(edit->pdf_edit, index, &draw);
    if (status != QW_STATUS_OK) {
        return qw_pve_fail((QwPdfViewEdit *)edit, status,
                           "pdf/view/edit_draw_unavailable",
                           "draw index is out of range", error);
    }
    out_draw->struct_size = sizeof(*out_draw);
    qw_pve_fill_draw(&draw, out_draw);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_edit_find_draw(const QwPdfViewEdit *edit,
                                    uint64_t instance_id,
                                    QwPdfViewEditDrawInfo *out_draw,
                                    QwError *error) {
    QwPdfEditDraw draw;
    QwStatus status;

    status = qw_pve_out_struct(out_draw,
                               out_draw != NULL ? out_draw->struct_size : 0u,
                               sizeof(*out_draw),
                               (QwPdfViewEdit *)edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail((QwPdfViewEdit *)edit,
                           QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    memset(&draw, 0, sizeof(draw));
    status = qw_pdf_edit_find_draw(edit->pdf_edit, instance_id, &draw);
    if (status != QW_STATUS_OK) {
        return qw_pve_fail((QwPdfViewEdit *)edit, status,
                           "pdf/view/edit_draw_unavailable",
                           "draw instance id is unknown", error);
    }
    out_draw->struct_size = sizeof(*out_draw);
    qw_pve_fill_draw(&draw, out_draw);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_edit_read_pixels(const QwPdfViewEdit *edit,
                                      uint64_t instance_id,
                                      const uint8_t **out_pixels,
                                      size_t *out_size, QwError *error) {
    QwReport *report;
    QwStatus status;

    if (out_pixels != NULL) *out_pixels = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (edit == NULL || edit->pdf_edit == NULL || out_pixels == NULL ||
        out_size == NULL) {
        return qw_pve_fail((QwPdfViewEdit *)edit,
                           QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle and pixel outputs are required", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail((QwPdfViewEdit *)edit,
                           QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the read report", error);
    }
    status = qw_pdf_edit_read_pixels(edit->pdf_edit, instance_id, out_pixels,
                                     out_size, report);
    if (status != QW_STATUS_OK) {
        *out_pixels = NULL;
        *out_size = 0u;
        status = qw_pve_fail_report((QwPdfViewEdit *)edit, status, report,
                                    "pdf/view/edit_read_failed",
                                    "cannot read draw pixels", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_replace_draw_rgba8(QwPdfViewEdit *edit,
                                             uint64_t instance_id,
                                             uint32_t width, uint32_t height,
                                             const uint8_t *rgba,
                                             size_t rgba_size,
                                             QwError *error) {
    QwReport *report;
    QwPdfEditRgba8 block;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the replace report", error);
    }
    memset(&block, 0, sizeof(block));
    block.width = width;
    block.height = height;
    block.pixels = rgba;
    block.size = rgba_size;
    status = qw_pdf_edit_replace_draw_rgba8(edit->pdf_edit, instance_id,
                                            &block, NULL, report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(
            edit, status, report, "pdf/view/edit_replace_failed",
            "cannot replace draw pixels (opaque RGBA8)", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_replace_draw_gray8_alpha(
    QwPdfViewEdit *edit, uint64_t instance_id, uint32_t width,
    uint32_t height, const uint8_t *gray, size_t gray_size,
    const uint8_t *alpha, size_t alpha_size, QwError *error) {
    QwReport *report;
    QwPdfEditGray8Alpha block;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the replace report", error);
    }
    memset(&block, 0, sizeof(block));
    block.width = width;
    block.height = height;
    block.gray = gray;
    block.gray_size = gray_size;
    block.alpha = alpha;
    block.alpha_size = alpha_size;
    status = qw_pdf_edit_replace_draw_gray8_alpha(edit->pdf_edit,
                                                  instance_id, &block, NULL,
                                                  report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(
            edit, status, report, "pdf/view/edit_replace_failed",
            "cannot replace gray draw pixels", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_replace_draw_image8(
    QwPdfViewEdit *edit, uint64_t instance_id, uint32_t width,
    uint32_t height, int components, const uint8_t *samples,
    size_t samples_size, uint32_t encoding, int allow_lossy, QwError *error) {
    QwReport *report;
    QwPdfEditImage8 block;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the replace report", error);
    }
    memset(&block, 0, sizeof(block));
    block.struct_size = sizeof(block);
    block.width = width;
    block.height = height;
    block.components = components;
    block.samples = samples;
    block.samples_size = samples_size;
    block.encoding = encoding;
    block.allow_lossy = allow_lossy;
    status = qw_pdf_edit_replace_draw_image8(edit->pdf_edit, instance_id,
                                             &block, NULL, report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(
            edit, status, report, "pdf/view/edit_replace_failed",
            "cannot replace draw image (image8)", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_rotate_draw(QwPdfViewEdit *edit,
                                      uint64_t instance_id, int degrees,
                                      QwError *error) {
    QwReport *report;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the rotate report", error);
    }
    status = qw_pdf_edit_rotate_draw(edit->pdf_edit, instance_id, degrees,
                                     NULL, report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/edit_rotate_failed",
                                    "cannot rotate the draw instance", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_page_rotate(QwPdfViewEdit *edit,
                                      size_t page_index, int degrees,
                                      QwError *error) {
    QwReport *report;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the page rotate report", error);
    }
    status = qw_pdf_edit_page_rotate(edit->pdf_edit, page_index, degrees,
                                     report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/edit_rotate_failed",
                                    "cannot rotate the page", error);
    }
    qw_report_destroy(report);
    return status;
}

int qw_pdf_view_edit_can_undo(const QwPdfViewEdit *edit) {
    return edit != NULL && edit->pdf_edit != NULL
               ? qw_pdf_edit_can_undo(edit->pdf_edit)
               : 0;
}

int qw_pdf_view_edit_can_redo(const QwPdfViewEdit *edit) {
    return edit != NULL && edit->pdf_edit != NULL
               ? qw_pdf_edit_can_redo(edit->pdf_edit)
               : 0;
}

QwStatus qw_pdf_view_edit_undo(QwPdfViewEdit *edit, QwError *error) {
    QwReport *report;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the undo report", error);
    }
    status = qw_pdf_edit_undo(edit->pdf_edit, report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/edit_undo_failed",
                                    "cannot undo the edit", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_redo(QwPdfViewEdit *edit, QwError *error) {
    QwReport *report;
    QwStatus status;

    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the redo report", error);
    }
    status = qw_pdf_edit_redo(edit->pdf_edit, report);
    if (status != QW_STATUS_OK) {
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/edit_redo_failed",
                                    "cannot redo the edit", error);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_write_memory(QwPdfViewEdit *edit,
                                       uint8_t **out_data, size_t *out_size,
                                       QwError *error) {
    QwReport *report;
    QwBuffer buffer;
    QwSink sink;
    QwStatus status;

    if (out_data != NULL) *out_data = NULL;
    if (out_size != NULL) *out_size = 0u;
    if (out_data == NULL || out_size == NULL ||
        edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle and output pointers are required",
                           error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the write report", error);
    }
    qw_buffer_init(&buffer);
    memset(&sink, 0, sizeof(sink));
    status = qw_sink_memory(&buffer, &sink);
    if (status == QW_STATUS_OK) {
        status = qw_pdf_edit_write(edit->pdf_edit, &sink, report);
        (void)qw_sink_close(&sink);
    }
    if (status == QW_STATUS_OK && !qw_report_failed(report) &&
        buffer.size > 0u) {
        uint8_t *copy = (uint8_t *)malloc(buffer.size);
        if (copy == NULL) {
            status = qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "internal/out_of_memory",
                                 "cannot allocate the written PDF buffer",
                                 error);
        } else {
            memcpy(copy, buffer.data, buffer.size);
            *out_data = copy;
            *out_size = buffer.size;
        }
    } else {
        if (status == QW_STATUS_OK) status = QW_STATUS_ERR_INTERNAL;
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/edit_write_failed",
                                    "cannot serialize the edited PDF", error);
    }
    qw_buffer_free(&buffer);
    qw_report_destroy(report);
    return status;
}

void qw_pdf_view_edit_free(void *memory) {
    free(memory);
}

QwStatus qw_pdf_view_edit_scan_detect(QwPdfViewEdit *edit, size_t page_index,
                                      QwPdfViewEditScanDetection *out,
                                      QwError *error) {
    QwReport *report;
    QwPdfEditScanDetection detection;
    QwStatus status;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan detect report", error);
    }
    memset(&detection, 0, sizeof(detection));
    detection.struct_size = sizeof(detection);
    status = qw_pdf_edit_scan_detect(edit->pdf_edit, page_index, &detection,
                                     report);
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_detect_failed",
                                    "cannot detect PDF scan skew", error);
    } else {
        out->struct_size = sizeof(*out);
        out->eligible = detection.eligible;
        out->detected = detection.detected;
        out->detection_state = detection.detection_state;
        out->baseline_angle_degrees = detection.baseline_angle_degrees;
        out->correction_angle_degrees = detection.correction_angle_degrees;
        out->confidence = detection.confidence;
        out->ink_pixels = detection.ink_pixels;
        out->width = detection.width;
        out->height = detection.height;
        out->draw_instance_id = detection.draw_instance_id;
        qw_pve_copy_text(out->reason, sizeof(out->reason), detection.reason);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_preview(QwPdfViewEdit *edit, size_t page_index,
                                       QwPdfViewEditScanPreview *out,
                                       QwError *error) {
    QwReport *report;
    QwPdfEditScanPreview preview;
    QwStatus status;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan preview report", error);
    }
    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    status = qw_pdf_edit_scan_preview(edit->pdf_edit, page_index, &preview,
                                      report);
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_preview_failed",
                                    "cannot preview PDF scan deskew", error);
    } else {
        out->struct_size = sizeof(*out);
        out->detection_state = preview.detection_state;
        out->baseline_angle_degrees = preview.baseline_angle_degrees;
        out->correction_angle_degrees = preview.correction_angle_degrees;
        out->confidence = preview.confidence;
        out->ink_pixels = preview.ink_pixels;
        out->draw_instance_id = preview.draw_instance_id;
        out->source_width = preview.source_width;
        out->source_height = preview.source_height;
        out->rotated_width = preview.rotated_width;
        out->rotated_height = preview.rotated_height;
        out->crop_x = preview.crop_x;
        out->crop_y = preview.crop_y;
        out->width = preview.width;
        out->height = preview.height;
        out->pixels = preview.pixels;
        out->pixels_size = preview.pixels_size;
        qw_pve_copy_text(out->reason, sizeof(out->reason), preview.reason);
        preview.pixels = NULL;
        qw_pdf_edit_scan_preview_destroy(&preview);
    }
    qw_report_destroy(report);
    return status;
}

void qw_pdf_view_edit_scan_preview_destroy(QwPdfViewEditScanPreview *preview) {
    if (preview == NULL) return;
    if (preview->pixels != NULL) free(preview->pixels);
    memset(preview, 0, sizeof(*preview));
}

static QwStatus qw_pve_expanded_preview(QwPdfViewEdit *edit,
                                        size_t page_index,
                                        QwPdfViewEditScanPreview *out,
                                        QwError *error) {
    QwReport *report;
    QwPdfEditScanPreview preview;
    QwStatus status;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan preview report", error);
    }
    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    status = qw_pdf_edit_scan_preview_expanded(edit->pdf_edit, page_index,
                                               &preview, report);
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_preview_failed",
                                    "cannot preview PDF scan deskew", error);
    } else {
        out->struct_size = sizeof(*out);
        out->detection_state = preview.detection_state;
        out->baseline_angle_degrees = preview.baseline_angle_degrees;
        out->correction_angle_degrees = preview.correction_angle_degrees;
        out->confidence = preview.confidence;
        out->ink_pixels = preview.ink_pixels;
        out->draw_instance_id = preview.draw_instance_id;
        out->source_width = preview.source_width;
        out->source_height = preview.source_height;
        out->rotated_width = preview.rotated_width;
        out->rotated_height = preview.rotated_height;
        out->crop_x = preview.crop_x;
        out->crop_y = preview.crop_y;
        out->width = preview.width;
        out->height = preview.height;
        out->pixels = preview.pixels;
        out->pixels_size = preview.pixels_size;
        qw_pve_copy_text(out->reason, sizeof(out->reason), preview.reason);
        preview.pixels = NULL;
        qw_pdf_edit_scan_preview_destroy(&preview);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_preview_expanded(
    QwPdfViewEdit *edit, size_t page_index, QwPdfViewEditScanPreview *out,
    QwError *error) {
    return qw_pve_expanded_preview(edit, page_index, out, error);
}

QwStatus qw_pdf_view_edit_scan_apply_expanded(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error) {
    QwReport *report;
    QwPdfEditScanApplyInfo info;
    QwStatus status;

    status = qw_pve_out_struct(out_info,
                               out_info != NULL ? out_info->struct_size : 0u,
                               sizeof(*out_info), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan apply report", error);
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_edit_scan_apply_expanded(edit->pdf_edit, page_index,
                                             &info, NULL, report);
    if (status != QW_STATUS_OK) {
        memset(out_info, 0, sizeof(*out_info));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_apply_failed",
                                    "cannot apply PDF scan deskew", error);
    } else {
        out_info->struct_size = sizeof(*out_info);
        out_info->detection_state = info.detection_state;
        out_info->baseline_angle_degrees = info.baseline_angle_degrees;
        out_info->correction_angle_degrees = info.correction_angle_degrees;
        out_info->confidence = info.confidence;
        out_info->ink_pixels = info.ink_pixels;
        out_info->draw_instance_id = info.draw_instance_id;
        out_info->width = info.width;
        out_info->height = info.height;
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_reframe_expanded(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanReframeInfo *out, QwError *error) {
    QwReport *report;
    QwPdfEditScanReframeInfo info;
    QwStatus status;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the reframe report", error);
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_edit_scan_reframe_expanded(edit->pdf_edit, page_index,
                                               &info, report);
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_reframe_failed",
                                    "cannot reframe the PDF scan page", error);
    } else {
        size_t index;
        out->struct_size = sizeof(*out);
        out->placed_x0 = info.placed_x0;
        out->placed_y0 = info.placed_y0;
        out->placed_x1 = info.placed_x1;
        out->placed_y1 = info.placed_y1;
        for (index = 0u; index < 4u; index++) {
            out->media_box[index] = info.media_box[index];
            out->crop_box[index] = info.crop_box[index];
            out->new_media_box[index] = info.new_media_box[index];
            out->new_crop_box[index] = info.new_crop_box[index];
        }
        out->media_expanded = info.media_expanded;
        out->crop_expanded = info.crop_expanded;
        out->crop_written = info.crop_written;
        qw_pve_copy_text(out->reason, sizeof(out->reason), info.reason);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_apply(QwPdfViewEdit *edit, size_t page_index,
                                     QwPdfViewEditScanApplyInfo *out_info,
                                     QwError *error) {
    QwReport *report;
    QwPdfEditScanApplyInfo info;
    QwStatus status;

    status = qw_pve_out_struct(out_info,
                               out_info != NULL ? out_info->struct_size : 0u,
                               sizeof(*out_info), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan apply report", error);
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_edit_scan_apply(edit->pdf_edit, page_index, &info, NULL,
                                    report);
    if (status != QW_STATUS_OK) {
        memset(out_info, 0, sizeof(*out_info));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_apply_failed",
                                    "cannot apply PDF scan deskew", error);
    } else {
        out_info->struct_size = sizeof(*out_info);
        out_info->detection_state = info.detection_state;
        out_info->baseline_angle_degrees = info.baseline_angle_degrees;
        out_info->correction_angle_degrees = info.correction_angle_degrees;
        out_info->confidence = info.confidence;
        out_info->ink_pixels = info.ink_pixels;
        out_info->draw_instance_id = info.draw_instance_id;
        out_info->width = info.width;
        out_info->height = info.height;
    }
    qw_report_destroy(report);
    return status;
}

typedef enum QwPveScanGeomKind {
    QW_PVE_SCAN_PERSPECTIVE = 0,
    QW_PVE_SCAN_DEWARP = 1,
    QW_PVE_SCAN_CROP = 2
} QwPveScanGeomKind;

static QwStatus qw_pve_scan_geom_preview(
    QwPdfViewEdit *edit, size_t page_index, QwPveScanGeomKind kind,
    uint32_t x, uint32_t y, uint32_t width, uint32_t height,
    QwPdfViewEditScanPreview *out, QwError *error) {
    QwReport *report;
    QwPdfEditScanPreview preview;
    QwStatus status;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan preview report", error);
    }
    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    if (kind == QW_PVE_SCAN_PERSPECTIVE) {
        status = qw_pdf_edit_scan_preview_perspective(
            edit->pdf_edit, page_index, &preview, report);
    } else if (kind == QW_PVE_SCAN_DEWARP) {
        status = qw_pdf_edit_scan_preview_dewarp(edit->pdf_edit, page_index,
                                                 &preview, report);
    } else {
        status = qw_pdf_edit_scan_preview_crop(edit->pdf_edit, page_index, x,
                                               y, width, height, &preview,
                                               report);
    }
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_preview_failed",
                                    "cannot preview PDF scan capture correction",
                                    error);
    } else {
        out->struct_size = sizeof(*out);
        out->detection_state = preview.detection_state;
        out->baseline_angle_degrees = preview.baseline_angle_degrees;
        out->correction_angle_degrees = preview.correction_angle_degrees;
        out->confidence = preview.confidence;
        out->ink_pixels = preview.ink_pixels;
        out->draw_instance_id = preview.draw_instance_id;
        out->source_width = preview.source_width;
        out->source_height = preview.source_height;
        out->rotated_width = preview.rotated_width;
        out->rotated_height = preview.rotated_height;
        out->crop_x = preview.crop_x;
        out->crop_y = preview.crop_y;
        out->width = preview.width;
        out->height = preview.height;
        out->pixels = preview.pixels;
        out->pixels_size = preview.pixels_size;
        qw_pve_copy_text(out->reason, sizeof(out->reason), preview.reason);
        preview.pixels = NULL;
        qw_pdf_edit_scan_preview_destroy(&preview);
    }
    qw_report_destroy(report);
    return status;
}

static QwStatus qw_pve_scan_geom_apply(
    QwPdfViewEdit *edit, size_t page_index, QwPveScanGeomKind kind,
    uint32_t x, uint32_t y, uint32_t width, uint32_t height,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error) {
    QwReport *report;
    QwPdfEditScanApplyInfo info;
    QwStatus status;

    status = qw_pve_out_struct(out_info,
                               out_info != NULL ? out_info->struct_size : 0u,
                               sizeof(*out_info), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the scan apply report", error);
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    if (kind == QW_PVE_SCAN_PERSPECTIVE) {
        status = qw_pdf_edit_scan_apply_perspective(
            edit->pdf_edit, page_index, &info, NULL, report);
    } else if (kind == QW_PVE_SCAN_DEWARP) {
        status = qw_pdf_edit_scan_apply_dewarp(edit->pdf_edit, page_index,
                                               &info, NULL, report);
    } else {
        status = qw_pdf_edit_scan_apply_crop(edit->pdf_edit, page_index, x, y,
                                             width, height, &info, NULL,
                                             report);
    }
    if (status != QW_STATUS_OK) {
        memset(out_info, 0, sizeof(*out_info));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_apply_failed",
                                    "cannot apply PDF scan capture correction",
                                    error);
    } else {
        out_info->struct_size = sizeof(*out_info);
        out_info->detection_state = info.detection_state;
        out_info->baseline_angle_degrees = info.baseline_angle_degrees;
        out_info->correction_angle_degrees = info.correction_angle_degrees;
        out_info->confidence = info.confidence;
        out_info->ink_pixels = info.ink_pixels;
        out_info->draw_instance_id = info.draw_instance_id;
        out_info->width = info.width;
        out_info->height = info.height;
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_detect_quad(
    QwPdfViewEdit *edit, size_t page_index, QwPdfViewEditScanQuadInfo *out,
    QwError *error) {
    QwReport *report;
    QwPdfEditScanQuadInfo info;
    QwStatus status;
    size_t index;

    status = qw_pve_out_struct(out, out != NULL ? out->struct_size : 0u,
                               sizeof(*out), edit, error);
    if (status != QW_STATUS_OK) return status;
    if (edit == NULL || edit->pdf_edit == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_INVALID_ARGUMENT,
                           "pdf/view/edit_invalid_argument",
                           "edit handle must be non-NULL", error);
    }
    report = qw_report_create();
    if (report == NULL) {
        return qw_pve_fail(edit, QW_STATUS_ERR_OUT_OF_MEMORY,
                           "internal/out_of_memory",
                           "cannot allocate the quad detect report", error);
    }
    memset(&info, 0, sizeof(info));
    info.struct_size = sizeof(info);
    status = qw_pdf_edit_scan_detect_quad(edit->pdf_edit, page_index, &info,
                                          report);
    if (status != QW_STATUS_OK) {
        memset(out, 0, sizeof(*out));
        status = qw_pve_fail_report(edit, status, report,
                                    "pdf/view/scan_detect_failed",
                                    "cannot detect the PDF scan document quad",
                                    error);
    } else {
        out->struct_size = sizeof(*out);
        out->eligible = info.eligible;
        out->detected = info.detected;
        out->detection_state = info.detection_state;
        for (index = 0u; index < 8u; index++) {
            out->corners[index] = info.corners[index];
        }
        for (index = 0u; index < 9u; index++) {
            out->homography[index] = info.homography[index];
        }
        out->confidence = info.confidence;
        out->line_rms = info.line_rms;
        out->area_fraction = info.area_fraction;
        out->source_width = info.source_width;
        out->source_height = info.source_height;
        out->rect_width = info.rect_width;
        out->rect_height = info.rect_height;
        out->draw_instance_id = info.draw_instance_id;
        qw_pve_copy_text(out->reason, sizeof(out->reason), info.reason);
    }
    qw_report_destroy(report);
    return status;
}

QwStatus qw_pdf_view_edit_scan_preview_perspective(
    QwPdfViewEdit *edit, size_t page_index, QwPdfViewEditScanPreview *out,
    QwError *error) {
    return qw_pve_scan_geom_preview(edit, page_index, QW_PVE_SCAN_PERSPECTIVE,
                                    0u, 0u, 0u, 0u, out, error);
}

QwStatus qw_pdf_view_edit_scan_apply_perspective(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error) {
    return qw_pve_scan_geom_apply(edit, page_index, QW_PVE_SCAN_PERSPECTIVE,
                                  0u, 0u, 0u, 0u, out_info, error);
}

QwStatus qw_pdf_view_edit_scan_preview_dewarp(
    QwPdfViewEdit *edit, size_t page_index, QwPdfViewEditScanPreview *out,
    QwError *error) {
    return qw_pve_scan_geom_preview(edit, page_index, QW_PVE_SCAN_DEWARP, 0u,
                                    0u, 0u, 0u, out, error);
}

QwStatus qw_pdf_view_edit_scan_apply_dewarp(
    QwPdfViewEdit *edit, size_t page_index,
    QwPdfViewEditScanApplyInfo *out_info, QwError *error) {
    return qw_pve_scan_geom_apply(edit, page_index, QW_PVE_SCAN_DEWARP, 0u, 0u,
                                  0u, 0u, out_info, error);
}

QwStatus qw_pdf_view_edit_scan_preview_crop(
    QwPdfViewEdit *edit, size_t page_index, uint32_t x, uint32_t y,
    uint32_t width, uint32_t height, QwPdfViewEditScanPreview *out,
    QwError *error) {
    return qw_pve_scan_geom_preview(edit, page_index, QW_PVE_SCAN_CROP, x, y,
                                    width, height, out, error);
}

QwStatus qw_pdf_view_edit_scan_apply_crop(
    QwPdfViewEdit *edit, size_t page_index, uint32_t x, uint32_t y,
    uint32_t width, uint32_t height, QwPdfViewEditScanApplyInfo *out_info,
    QwError *error) {
    return qw_pve_scan_geom_apply(edit, page_index, QW_PVE_SCAN_CROP, x, y,
                                  width, height, out_info, error);
}
