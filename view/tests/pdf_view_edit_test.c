/* PDF SDK optional edit/scan consumer: real-library C11 test. */
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/pdf_view/pdf_view_edit.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c, m) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, m); } } while (0)

static int read_file(const char *path, uint8_t **out_data, size_t *out_size)
{
    FILE *file = fopen(path, "rb");
    long length;
    uint8_t *data;
    *out_data = NULL;
    *out_size = 0u;
    if (file == NULL) return 0;
    if (fseek(file, 0L, SEEK_END) != 0) { fclose(file); return 0; }
    length = ftell(file);
    if (length < 0 || fseek(file, 0L, SEEK_SET) != 0) { fclose(file); return 0; }
    data = (uint8_t *)malloc((size_t)length != 0u ? (size_t)length : 1u);
    if (data == NULL) { fclose(file); return 0; }
    if ((size_t)length != 0u &&
        fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data); fclose(file); return 0;
    }
    fclose(file);
    *out_data = data;
    *out_size = (size_t)length;
    return 1;
}

static QwPdfViewEdit *open_edit(const uint8_t *data, size_t size)
{
    QwPdfViewEdit *edit = NULL;
    QwError error;
    QwStatus status = qw_pdf_view_edit_open_memory(data, size, NULL, &edit,
                                                   &error);
    return status == QW_STATUS_OK ? edit : NULL;
}

static int view_opens(const uint8_t *data, size_t size, size_t expect_pages)
{
    QwPdfViewDoc *doc = NULL;
    QwError error;
    QwStatus status = qw_pdf_view_open_memory(data, size, NULL, &doc, &error);
    int ok = status == QW_STATUS_OK && doc != NULL &&
             qw_pdf_view_page_count(doc) == expect_pages;
    qw_pdf_view_close(doc);
    return ok;
}

static double abs_double(double value) { return value < 0.0 ? -value : value; }

int main(void)
{
    uint8_t *input = NULL;
    size_t input_size = 0u;
    uint8_t *baseline = NULL;
    size_t baseline_size = 0u;
    uint8_t *written = NULL;
    size_t written_size = 0u;
    QwPdfViewEdit *edit;
    QwError error;
    QwPdfViewEditDrawInfo draw;
    QwPdfViewEditScanDetection detect;
    QwPdfViewEditScanPreview preview;
    QwPdfViewEditScanApplyInfo apply_info;
    const uint8_t *pixels = NULL;
    size_t pixel_size = 0u;
    QwStatus status;

    CHECK(read_file(QW_PDF_VIEW_EDIT_SCAN_SKEW, &input, &input_size),
          "read scan-skew fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open scan-skew editor");
    CHECK(qw_pdf_view_edit_page_count(edit) == 1u, "one page");
    CHECK(qw_pdf_view_edit_draw_count(edit) == 1u, "one draw");
    memset(&draw, 0, sizeof(draw));
    draw.struct_size = sizeof(draw);
    status = qw_pdf_view_edit_draw_at(edit, 0u, &draw, &error);
    CHECK(status == QW_STATUS_OK && draw.page_index == 0u &&
              draw.width == 160u &&
              draw.height == 120u && draw.components == 1 &&
              draw.editable == 1,
          "draw_at returns the scan image");
    {
        QwPdfViewEditDrawInfo found;
        memset(&found, 0, sizeof(found));
        found.struct_size = sizeof(found);
        CHECK(qw_pdf_view_edit_find_draw(edit, draw.instance_id, &found,
                                         &error) == QW_STATUS_OK &&
                  found.instance_id == draw.instance_id,
              "find_draw finds the same instance");
    }
    CHECK(qw_pdf_view_edit_read_pixels(edit, draw.instance_id, &pixels,
                                       &pixel_size, &error) == QW_STATUS_OK &&
              pixels != NULL && pixel_size == 160u * 120u,
          "read_pixels returns Gray8 source");
    CHECK(qw_pdf_view_edit_write_memory(edit, &baseline, &baseline_size,
                                        &error) == QW_STATUS_OK &&
              baseline != NULL && baseline_size > 0u,
          "write_memory baseline");
    CHECK(view_opens(baseline, baseline_size, 1u),
          "PDF view opens the written baseline");

    memset(&detect, 0, sizeof(detect));
    detect.struct_size = sizeof(detect);
    status = qw_pdf_view_edit_scan_detect(edit, 0u, &detect, &error);
    CHECK(status == QW_STATUS_OK, "scan_detect succeeds");
    CHECK(detect.eligible == 1 && detect.detected == 1 &&
              detect.detection_state == 2u &&
              detect.draw_instance_id == draw.instance_id,
          "detect reports eligible FOUND for the draw");
    CHECK(detect.reason[0] != '\0' &&
              strcmp(detect.reason, "scan.detected") == 0,
          "detect copies reason token");
    CHECK(abs_double(detect.baseline_angle_degrees - 2.35) <= 0.5,
          "detect baseline near the measured skew");
    CHECK(detect.width == 160u && detect.height == 120u,
          "detect reports dimensions");

    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    status = qw_pdf_view_edit_scan_preview(edit, 0u, &preview, &error);
    CHECK(status == QW_STATUS_OK && preview.pixels != NULL &&
              preview.pixels_size == 160u * 120u &&
              preview.width == 160u && preview.height == 120u &&
              preview.rotated_width >= 160u && preview.rotated_height >= 120u,
          "scan_preview returns cropped Gray pixels");
    CHECK(strcmp(preview.reason, "scan.preview_ready") == 0,
          "preview copies reason token");
    CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                        &error) == QW_STATUS_OK &&
              written_size == baseline_size &&
              memcmp(written, baseline, baseline_size) == 0,
          "preview leaves the PDF bytes unchanged");
    free(written); written = NULL; written_size = 0u;

    memset(&apply_info, 0, sizeof(apply_info));
    apply_info.struct_size = sizeof(apply_info);
    status = qw_pdf_view_edit_scan_apply(edit, 0u, &apply_info, &error);
    CHECK(status == QW_STATUS_OK && apply_info.width == 160u &&
              apply_info.height == 120u &&
              apply_info.draw_instance_id == draw.instance_id,
          "scan_apply succeeds");
    CHECK(qw_pdf_view_edit_can_undo(edit) == 1,
          "apply adds an undoable revision");
    CHECK(qw_pdf_view_edit_read_pixels(edit, draw.instance_id, &pixels,
                                       &pixel_size, &error) == QW_STATUS_OK &&
              pixel_size == preview.pixels_size &&
              memcmp(pixels, preview.pixels, pixel_size) == 0,
          "applied pixels equal preview pixels");
    CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                        &error) == QW_STATUS_OK &&
              written != NULL && written_size != baseline_size,
          "applied PDF serializes");
    CHECK(view_opens(written, written_size, 1u),
          "PDF view opens the scan-edited PDF");
    {
        QwPdfViewEdit *reopened = open_edit(written, written_size);
        const uint8_t *rp = NULL;
        size_t rs = 0u;
        CHECK(reopened != NULL, "reopen edited PDF in edit handle");
        CHECK(qw_pdf_view_edit_read_pixels(reopened, draw.instance_id, &rp,
                                           &rs, &error) == QW_STATUS_OK &&
                  rs == preview.pixels_size &&
                  memcmp(rp, preview.pixels, rs) == 0,
              "reopened edit handle has the scan pixels");
        qw_pdf_view_edit_close(reopened);
    }
    free(written); written = NULL; written_size = 0u;

    CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
          "undo scan apply");
    CHECK(qw_pdf_view_edit_can_redo(edit) == 1, "redo is available after undo");
    CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                        &error) == QW_STATUS_OK &&
              written_size == baseline_size &&
              memcmp(written, baseline, baseline_size) == 0,
          "undo restores baseline PDF bytes");
    free(written); written = NULL; written_size = 0u;
    CHECK(qw_pdf_view_edit_redo(edit, &error) == QW_STATUS_OK,
          "redo scan apply");
    CHECK(qw_pdf_view_edit_read_pixels(edit, draw.instance_id, &pixels,
                                       &pixel_size, &error) == QW_STATUS_OK &&
              memcmp(pixels, preview.pixels, preview.pixels_size) == 0,
          "redo restores scan pixels");

    /* Expanded-canvas scan + page-box reframe consumers. */
    CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
          "return to baseline before expanded scan");
    {
        QwPdfViewEditScanReframeInfo reframe;
        uint8_t *after_apply = NULL;
        size_t after_apply_size = 0u;
        uint8_t *framed = NULL;
        size_t framed_size = 0u;

        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        status = qw_pdf_view_edit_scan_preview_expanded(edit, 0u, &preview,
                                                        &error);
        CHECK(status == QW_STATUS_OK && preview.pixels != NULL &&
                  preview.width == 165u && preview.height == 127u &&
                  preview.pixels_size == 165u * 127u &&
                  preview.crop_x == 0u && preview.crop_y == 0u &&
                  strcmp(preview.reason, "scan.preview_expanded_ready") == 0,
              "expanded preview returns the complete 165x127 canvas");
        qw_pdf_view_edit_scan_preview_destroy(&preview);

        memset(&apply_info, 0, sizeof(apply_info));
        apply_info.struct_size = sizeof(apply_info);
        status = qw_pdf_view_edit_scan_apply_expanded(edit, 0u, &apply_info,
                                                      &error);
        CHECK(status == QW_STATUS_OK && apply_info.width == 165u &&
                  apply_info.height == 127u,
              "expanded apply commits 165x127");
        CHECK(qw_pdf_view_edit_write_memory(edit, &after_apply,
                                            &after_apply_size,
                                            &error) == QW_STATUS_OK &&
                  after_apply != NULL && after_apply_size > 0u,
              "write expanded-applied PDF");
        CHECK(view_opens(after_apply, after_apply_size, 1u),
              "view opens expanded-applied PDF");

        memset(&reframe, 0, sizeof(reframe));
        reframe.struct_size = sizeof(reframe);
        status = qw_pdf_view_edit_scan_reframe_expanded(edit, 0u, &reframe,
                                                        &error);
        CHECK(status == QW_STATUS_OK, "reframe consumer succeeds");
        CHECK(reframe.media_expanded == 1 && reframe.crop_expanded == 0 &&
                  reframe.crop_written == 0 &&
                  strcmp(reframe.reason, "scan.reframe_ready") == 0,
              "reframe flags/reason");
        CHECK(abs_double(reframe.placed_x0 + 2.5) <= 1e-4 &&
                  abs_double(reframe.placed_y0 + 3.50004) <= 1e-4 &&
                  abs_double(reframe.placed_x1 - 162.5) <= 1e-4 &&
                  abs_double(reframe.placed_y1 - 123.49992) <= 1e-4,
              "reframe placed rectangle from the full CTM");
        CHECK(abs_double(reframe.media_box[0]) <= 1e-9 &&
                  abs_double(reframe.media_box[2] - 160.0) <= 1e-9 &&
                  abs_double(reframe.new_media_box[0] + 2.5) <= 1e-4 &&
                  abs_double(reframe.new_media_box[1] + 3.50004) <= 1e-4 &&
                  abs_double(reframe.new_media_box[2] - 162.5) <= 1e-4 &&
                  abs_double(reframe.new_media_box[3] - 123.49992) <= 1e-4,
              "reframe boxes");
        CHECK(qw_pdf_view_edit_write_memory(edit, &framed, &framed_size,
                                            &error) == QW_STATUS_OK &&
                  view_opens(framed, framed_size, 1u),
              "view opens reframed PDF");
        {
            static const char needle[] =
                "/MediaBox [-2.5 -3.50004 162.5 123.49992]";
            size_t i, nlen = sizeof(needle) - 1u;
            int found = 0;
            if (framed != NULL && framed_size >= nlen) {
                for (i = 0u; i + nlen <= framed_size; i++) {
                    if (memcmp(framed + i, needle, nlen) == 0) {
                        found = 1;
                        break;
                    }
                }
            }
            CHECK(found, "written PDF carries the expanded MediaBox");
        }
        memset(&reframe, 0, sizeof(reframe));
        reframe.struct_size = sizeof(reframe);
        CHECK(qw_pdf_view_edit_scan_reframe_expanded(edit, 0u, &reframe,
                                                     &error) ==
                      QW_STATUS_OK &&
                  reframe.media_expanded == 0 && reframe.crop_expanded == 0 &&
                  strcmp(reframe.reason, "scan.reframe_unchanged") == 0,
              "second reframe is a no-op");
        CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
              "undo reframe");
        free(written); written = NULL; written_size = 0u;
        CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                            &error) == QW_STATUS_OK &&
                  written_size == after_apply_size &&
                  memcmp(written, after_apply, after_apply_size) == 0,
              "undo reframe restores post-apply bytes");
        CHECK(qw_pdf_view_edit_redo(edit, &error) == QW_STATUS_OK,
              "redo reframe");
        free(written); written = NULL; written_size = 0u;
        CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                            &error) == QW_STATUS_OK &&
                  written_size == framed_size &&
                  memcmp(written, framed, framed_size) == 0,
              "redo reframe restores framed bytes");
        free(written); written = NULL; written_size = 0u;
        CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK &&
                  qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
              "undo reframe and expanded apply");
        CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                            &error) == QW_STATUS_OK &&
                  written_size == baseline_size &&
                  memcmp(written, baseline, baseline_size) == 0,
              "baseline bytes restored after expanded/reframe undo");
        free(written); written = NULL; written_size = 0u;
        CHECK(qw_pdf_view_edit_redo(edit, &error) == QW_STATUS_OK,
              "redo back to the applied scan state");
        free(after_apply);
        free(framed);
    }

    /* Rotate-draw and page-rotate consumers. */
    CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
          "return to baseline before rotation");
    CHECK(qw_pdf_view_edit_rotate_draw(edit, draw.instance_id, 90, &error) ==
              QW_STATUS_OK,
          "rotate_draw consumer succeeds");
    CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                        &error) == QW_STATUS_OK &&
              view_opens(written, written_size, 1u),
          "rotated draw PDF opens in view");
    free(written); written = NULL; written_size = 0u;
    CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
          "undo rotate_draw");
    CHECK(qw_pdf_view_edit_page_rotate(edit, 0u, 90, &error) == QW_STATUS_OK,
          "page_rotate consumer succeeds");
    CHECK(qw_pdf_view_edit_write_memory(edit, &written, &written_size,
                                        &error) == QW_STATUS_OK &&
              view_opens(written, written_size, 1u),
          "rotated page PDF opens in view");
    free(written); written = NULL; written_size = 0u;
    CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
          "undo page rotate");
    qw_pdf_view_edit_scan_preview_destroy(&preview);
    qw_pdf_view_edit_close(edit);
    free(baseline); baseline = NULL; baseline_size = 0u;
    free(input); input = NULL;

    /* RGB pixel replacement consumer. */
    CHECK(read_file(QW_PDF_VIEW_EDIT_RGB_GRAY, &input, &input_size),
          "read rgb-and-gray fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL && qw_pdf_view_edit_draw_count(edit) == 2u,
          "open two-draw editor");
    {
        QwPdfViewEditDrawInfo rgb_draw;
        QwPdfViewEditDrawInfo gray_draw;
        int found_rgb = 0, found_gray = 0;
        size_t i;
        for (i = 0u; i < 2u; i++) {
            QwPdfViewEditDrawInfo item;
            memset(&item, 0, sizeof(item));
            item.struct_size = sizeof(item);
            if (qw_pdf_view_edit_draw_at(edit, i, &item, &error) ==
                QW_STATUS_OK) {
                if (item.components == 3 && item.editable) {
                    rgb_draw = item; found_rgb = 1;
                }
                if (item.components == 1 && item.editable) {
                    gray_draw = item; found_gray = 1;
                }
            }
        }
        CHECK(found_rgb && found_gray, "found editable RGB and Gray draws");
        if (found_rgb) {
            const uint8_t *source = NULL;
            size_t source_size = 0u;
            uint8_t *rgba = NULL;
            size_t count = (size_t)rgb_draw.width * rgb_draw.height;
            size_t k;
            CHECK(qw_pdf_view_edit_read_pixels(edit, rgb_draw.instance_id,
                                               &source, &source_size,
                                               &error) == QW_STATUS_OK &&
                      source_size == count * 3u,
                  "read RGB draw");
            rgba = (uint8_t *)malloc(count * 4u);
            CHECK(rgba != NULL, "allocate RGBA block");
            if (rgba != NULL && source != NULL && source_size == count * 3u) {
                for (k = 0u; k < count; k++) {
                    rgba[k * 4u] = source[k * 3u];
                    rgba[k * 4u + 1u] = source[k * 3u + 1u];
                    rgba[k * 4u + 2u] = source[k * 3u + 2u];
                    rgba[k * 4u + 3u] = 255u;
                }
                CHECK(qw_pdf_view_edit_replace_draw_rgba8(
                          edit, rgb_draw.instance_id, rgb_draw.width,
                          rgb_draw.height, rgba, count * 4u, &error) ==
                          QW_STATUS_OK,
                      "replace_draw_rgba8 consumer succeeds");
                CHECK(qw_pdf_view_edit_write_memory(edit, &written,
                                                    &written_size,
                                                    &error) == QW_STATUS_OK &&
                          view_opens(written, written_size, 1u),
                      "RGB-replaced PDF opens in view");
                free(written); written = NULL; written_size = 0u;
                CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
                      "undo RGB replacement");
            }
            free(rgba);
        }
        if (found_gray) {
            const uint8_t *source = NULL;
            size_t source_size = 0u;
            uint8_t *alpha = NULL;
            size_t count = (size_t)gray_draw.width * gray_draw.height;
            size_t k;
            CHECK(qw_pdf_view_edit_read_pixels(edit, gray_draw.instance_id,
                                               &source, &source_size,
                                               &error) == QW_STATUS_OK &&
                      source_size == count,
                  "read Gray draw");
            alpha = (uint8_t *)malloc(count);
            CHECK(alpha != NULL, "allocate alpha block");
            if (alpha != NULL && source != NULL && source_size == count) {
                for (k = 0u; k < count; k++) {
                    alpha[k] = (uint8_t)(k % 7u == 0u ? 0u : 180u);
                }
                CHECK(qw_pdf_view_edit_replace_draw_gray8_alpha(
                          edit, gray_draw.instance_id, gray_draw.width,
                          gray_draw.height, source, source_size, alpha,
                          count, &error) == QW_STATUS_OK,
                      "replace_draw_gray8_alpha consumer succeeds");
                CHECK(qw_pdf_view_edit_write_memory(edit, &written,
                                                    &written_size,
                                                    &error) == QW_STATUS_OK &&
                          view_opens(written, written_size, 1u),
                      "Gray+alpha-replaced PDF opens in view");
                free(written); written = NULL; written_size = 0u;
                CHECK(qw_pdf_view_edit_undo(edit, &error) == QW_STATUS_OK,
                      "undo Gray+alpha replacement");
            }
            free(alpha);
        }
    }
    qw_pdf_view_edit_close(edit);
    free(input); input = NULL; input_size = 0u;

    /* Negative scan paths and error contract. */
    CHECK(read_file(QW_PDF_VIEW_EDIT_SCAN_BLANK, &input, &input_size),
          "read scan-blank fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open blank editor");
    memset(&detect, 0, sizeof(detect));
    detect.struct_size = sizeof(detect);
    CHECK(qw_pdf_view_edit_scan_detect(edit, 0u, &detect, &error) ==
              QW_STATUS_OK,
          "blank detect completes");
    CHECK(detect.eligible == 1 && detect.detected == 0 &&
              detect.detection_state != 2u &&
              strcmp(detect.reason, "scan.detected") != 0,
          "blank is eligible but not detected");
    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    CHECK(qw_pdf_view_edit_scan_preview(edit, 0u, &preview, &error) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "blank preview refused");
    CHECK(preview.pixels == NULL && preview.pixels_size == 0u,
          "blank preview zeroed");
    CHECK(qw_pdf_view_edit_scan_apply(edit, 0u, &apply_info, &error) ==
              QW_STATUS_ERR_UNSUPPORTED,
          "blank apply refused");
    CHECK(qw_pdf_view_edit_can_undo(edit) == 0,
          "blank apply adds no history");
    memset(&draw, 0xA5, sizeof(draw));
    draw.struct_size = 1u;
    CHECK(qw_pdf_view_edit_draw_at(edit, 0u, &draw, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "bad draw struct_size rejected");
    CHECK(draw.instance_id == 0u && draw.width == 0u,
          "bad draw output zeroed");
    CHECK(qw_pdf_view_edit_last_error(edit) != NULL &&
              qw_pdf_view_edit_last_error(edit)->status ==
                  QW_STATUS_ERR_INVALID_ARGUMENT &&
              qw_pdf_view_edit_last_error(edit)->code[0] != '\0',
          "draw_at failure updates last_error");
    {
        QwPdfViewEditDrawInfo range_draw;
        const uint8_t *unknown_pixels = NULL;
        size_t unknown_size = 0u;
        QwStatus read_status;
        memset(&range_draw, 0, sizeof(range_draw));
        range_draw.struct_size = sizeof(range_draw);
        CHECK(qw_pdf_view_edit_draw_at(edit, 99u, &range_draw, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range draw_at rejected");
        CHECK(qw_pdf_view_edit_last_error(edit) != NULL &&
                  qw_pdf_view_edit_last_error(edit)->status ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  qw_pdf_view_edit_last_error(edit)->code[0] != '\0',
              "out-of-range draw_at updates last_error");
        CHECK(qw_pdf_view_edit_find_draw(edit, 0xFFFFFFFFu, &range_draw,
                                         &error) == QW_STATUS_ERR_INVALID_ARGUMENT,
              "unknown find_draw rejected");
        CHECK(qw_pdf_view_edit_last_error(edit) != NULL &&
                  qw_pdf_view_edit_last_error(edit)->status ==
                      QW_STATUS_ERR_INVALID_ARGUMENT &&
                  qw_pdf_view_edit_last_error(edit)->code[0] != '\0',
              "unknown find_draw updates last_error");
        read_status = qw_pdf_view_edit_read_pixels(
            edit, 0xFFFFFFFFu, &unknown_pixels, &unknown_size, &error);
        CHECK(read_status != QW_STATUS_OK && unknown_pixels == NULL &&
                  unknown_size == 0u,
              "unknown read_pixels rejected and outputs cleared");
        CHECK(qw_pdf_view_edit_last_error(edit) != NULL &&
                  qw_pdf_view_edit_last_error(edit)->status == read_status &&
                  qw_pdf_view_edit_last_error(edit)->code[0] != '\0',
              "read_pixels failure updates last_error");
    }
    memset(&detect, 0xA5, sizeof(detect));
    detect.struct_size = 1u;
    CHECK(qw_pdf_view_edit_scan_detect(edit, 0u, &detect, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "bad detect struct_size rejected");
    CHECK(detect.eligible == 0 && detect.reason[0] == '\0',
          "bad detect output zeroed");
    CHECK(qw_pdf_view_edit_last_error(edit) != NULL &&
              qw_pdf_view_edit_last_error(edit)->status ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
          "last_error records the failure");
    CHECK(qw_pdf_view_edit_open_memory(NULL, 0u, NULL, NULL, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "open rejects missing outputs");
    qw_pdf_view_edit_close(edit);
    free(input); input = NULL; input_size = 0u;

    CHECK(read_file(QW_PDF_VIEW_EDIT_SCAN_RGB, &input, &input_size),
          "read scan-rgb fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open rgb editor");
    memset(&detect, 0, sizeof(detect));
    detect.struct_size = sizeof(detect);
    CHECK(qw_pdf_view_edit_scan_detect(edit, 0u, &detect, &error) ==
              QW_STATUS_OK && detect.eligible == 1 && detect.width == 64u &&
              detect.height == 64u && detect.detection_state <= 2u &&
              detect.reason[0] != '\0',
          "RGB scan detect is supported and reports a Vision state");
    memset(&preview, 0, sizeof(preview));
    preview.struct_size = sizeof(preview);
    if (detect.detected == 1) {
        CHECK(qw_pdf_view_edit_scan_preview(edit, 0u, &preview, &error) ==
                  QW_STATUS_OK && preview.pixels != NULL &&
                  preview.pixels_size == 64u * 64u * 3u,
              "RGB scan preview returns 64x64x3 pixels");
        qw_pdf_view_edit_scan_preview_destroy(&preview);
    } else {
        CHECK(qw_pdf_view_edit_scan_preview(edit, 0u, &preview, &error) ==
                  QW_STATUS_ERR_UNSUPPORTED &&
                  preview.pixels == NULL && preview.pixels_size == 0u,
              "RGB preview refuses without a FOUND detection");
    }
    qw_pdf_view_edit_close(edit);
    free(input); input = NULL; input_size = 0u;

    CHECK(read_file(QW_PDF_VIEW_EDIT_RGB_GRAY, &input, &input_size),
          "read rgb-and-gray fixture again");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open non-eligible editor");
    memset(&detect, 0, sizeof(detect));
    detect.struct_size = sizeof(detect);
    CHECK(qw_pdf_view_edit_scan_detect(edit, 0u, &detect, &error) ==
              QW_STATUS_OK && detect.eligible == 0 &&
              strcmp(detect.reason, "scan.no_page_covering_image") == 0,
          "non-eligible detect reports reason");
    CHECK(qw_pdf_view_edit_scan_apply(edit, 0u, &apply_info, &error) ==
              QW_STATUS_ERR_UNSUPPORTED &&
              qw_pdf_view_edit_can_undo(edit) == 0,
          "non-eligible apply refused");
    qw_pdf_view_edit_close(edit);
    free(input);

    /* image8 embedded-image rewrite consumer (lossless and JPEG). */
    {
        uint8_t *in = NULL, *base = NULL, *lossless = NULL;
        uint8_t *jpeg_pdf = NULL, *jpg = NULL, *back = NULL;
        size_t in_size = 0u, base_size = 0u, lossless_size = 0u;
        size_t jpeg_pdf_size = 0u, jpg_size = 0u, back_size = 0u;
        QwPdfViewEdit *e;
        QwPdfViewEditDrawInfo cand, rd;
        uint32_t bw;
        uint32_t bh;
        size_t bn, i, found = 0u;
        uint8_t *synth;
        const uint8_t *px = NULL;
        size_t px_size = 0u;
        QwError jerr;
        QwStatus js;

        CHECK(read_file(QW_PDF_VIEW_EDIT_RGB_GRAY, &in, &in_size),
              "read rgb-and-gray for image8");
        e = open_edit(in, in_size);
        CHECK(e != NULL && qw_pdf_view_edit_draw_count(e) == 2u,
              "open image8 editor");
        if (e != NULL) {
            memset(&rd, 0, sizeof(rd));
            for (i = 0u; i < 2u; i++) {
                memset(&cand, 0, sizeof(cand));
                cand.struct_size = sizeof(cand);
                if (qw_pdf_view_edit_draw_at(e, i, &cand, &error) ==
                        QW_STATUS_OK &&
                    cand.components == 3) {
                    rd = cand;
                    found = 1u;
                }
            }
            CHECK(found == 1u, "find RGB draw for image8");
            if (found == 1u) {
                bw = rd.width;
                bh = rd.height;
                bn = (size_t)bw * (size_t)bh * 3u;
                synth = (uint8_t *)malloc(bn);
                CHECK(synth != NULL, "allocate image8 samples");
                if (synth != NULL) {
                    for (i = 0u; i < bn; i++) {
                        synth[i] = (uint8_t)((i * 7u + 13u) & 0xFFu);
                    }
                    CHECK(qw_pdf_view_edit_write_memory(e, &base, &base_size,
                                                        &error) ==
                              QW_STATUS_OK &&
                              base != NULL && base_size != 0u,
                          "image8 baseline write");
                    CHECK(qw_pdf_view_edit_replace_draw_image8(
                              e, rd.instance_id, bw, bh, 3, synth, bn,
                              QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_LOSSLESS,
                              0, &error) == QW_STATUS_OK,
                          "image8 lossless replace");
                    CHECK(qw_pdf_view_edit_read_pixels(e, rd.instance_id, &px,
                                                       &px_size, &error) ==
                              QW_STATUS_OK &&
                              px_size == bn && px != NULL &&
                              memcmp(px, synth, bn) == 0,
                          "image8 lossless readback equals samples");
                    CHECK(qw_pdf_view_edit_write_memory(e, &lossless,
                                                        &lossless_size,
                                                        &error) ==
                              QW_STATUS_OK &&
                              lossless != NULL && lossless_size != 0u,
                          "image8 lossless write");
                    memset(&jerr, 0, sizeof(jerr));
                    js = qw_pdf_view_edit_replace_draw_image8(
                        e, rd.instance_id, bw, bh, 3, synth, bn,
                        QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_JPEG, 0,
                        &jerr);
                    CHECK(js == QW_STATUS_ERR_UNSUPPORTED &&
                              strcmp(jerr.code, "pdf/edit_lossy_not_allowed") ==
                                  0,
                          "image8 lossy refusal surfaces the PDF error code");
                    CHECK(qw_pdf_view_edit_read_pixels(e, rd.instance_id, &px,
                                                       &px_size, &error) ==
                              QW_STATUS_OK &&
                              px_size == bn && px != NULL &&
                              memcmp(px, synth, bn) == 0,
                          "refused lossy keeps the current pixels");
                    CHECK(qw_pdf_view_edit_replace_draw_image8(
                              e, rd.instance_id, bw, bh, 3, synth, bn,
                              QUIREWISE_PDF_VIEW_EDIT_IMAGE_ENCODING_JPEG, 1,
                              &error) == QW_STATUS_OK,
                          "image8 JPEG replace with permission");
                    CHECK(qw_pdf_view_edit_read_pixels(e, rd.instance_id, &px,
                                                       &px_size, &error) ==
                              QW_STATUS_OK &&
                              px_size == bn && px != NULL,
                          "image8 JPEG readback");
                    if (px != NULL && px_size == bn) {
                        jpg = (uint8_t *)malloc(bn);
                        jpg_size = bn;
                        CHECK(jpg != NULL && memcpy(jpg, px, bn) != NULL,
                              "copy JPEG-decoded pixels");
                    }
                    CHECK(qw_pdf_view_edit_write_memory(e, &jpeg_pdf,
                                                        &jpeg_pdf_size,
                                                        &error) ==
                              QW_STATUS_OK &&
                              jpeg_pdf != NULL && jpeg_pdf_size != 0u &&
                              view_opens(jpeg_pdf, jpeg_pdf_size, 1u),
                          "image8 JPEG PDF opens in the view");
                    {
                        QwPdfViewEdit *re =
                            jpeg_pdf != NULL ? open_edit(jpeg_pdf,
                                                         jpeg_pdf_size)
                                             : NULL;
                        CHECK(re != NULL &&
                                  qw_pdf_view_edit_read_pixels(
                                      re, rd.instance_id, &px, &px_size,
                                      &error) == QW_STATUS_OK &&
                                  px_size == jpg_size && px != NULL &&
                                  jpg != NULL &&
                                  memcmp(px, jpg, jpg_size) == 0,
                              "reopened image8 JPEG pixels equal");
                        qw_pdf_view_edit_close(re);
                    }
                    CHECK(qw_pdf_view_edit_undo(e, &error) == QW_STATUS_OK &&
                              qw_pdf_view_edit_read_pixels(e, rd.instance_id,
                                                           &px, &px_size,
                                                           &error) ==
                                  QW_STATUS_OK &&
                              px_size == bn &&
                              memcmp(px, synth, bn) == 0,
                          "undo JPEG keeps the lossless image");
                    CHECK(qw_pdf_view_edit_undo(e, &error) == QW_STATUS_OK &&
                              qw_pdf_view_edit_write_memory(e, &back,
                                                            &back_size,
                                                            &error) ==
                                  QW_STATUS_OK &&
                              back_size == base_size &&
                              memcmp(back, base, base_size) == 0,
                          "undo both restores the baseline bytes");
                    free(synth);
                }
            }
            qw_pdf_view_edit_close(e);
        }
        free(jpg);
        free(back);
        free(jpeg_pdf);
        free(lossless);
        free(base);
        free(in);
    }

    /* Capture-correction consumers: quad detect, perspective, dewarp, crop. */
    {
        static const char *const quad_paths[2] = {
            QW_PDF_VIEW_EDIT_SCAN_QUAD_GRAY, QW_PDF_VIEW_EDIT_SCAN_QUAD_RGB};
        static const int quad_components[2] = {1, 3};
        int pass;
        for (pass = 0; pass < 2; pass++) {
            QwPdfViewEdit *g;
            QwPdfViewEditScanQuadInfo quad;
            QwPdfViewEditDrawInfo gdraw;
            uint8_t *in = NULL, *base = NULL, *bytes = NULL;
            uint8_t *copied = NULL;
            size_t in_size = 0u, base_size = 0u, bytes_size = 0u;
            size_t copied_size = 0u;
            size_t comp = (size_t)quad_components[pass];
            size_t k;

            CHECK(read_file(quad_paths[pass], &in, &in_size),
                  "read quad fixture");
            g = in != NULL ? open_edit(in, in_size) : NULL;
            CHECK(g != NULL, "open quad editor");
            if (g == NULL) {
                free(in);
                continue;
            }
            memset(&gdraw, 0, sizeof(gdraw));
            gdraw.struct_size = sizeof(gdraw);
            CHECK(qw_pdf_view_edit_draw_at(g, 0u, &gdraw, &error) ==
                      QW_STATUS_OK &&
                      gdraw.width == 260u && gdraw.height == 220u &&
                      gdraw.components == quad_components[pass] &&
                      gdraw.editable == 1,
                  "quad draw is the editable 260x220 scan");
            CHECK(qw_pdf_view_edit_write_memory(g, &base, &base_size,
                                                &error) == QW_STATUS_OK,
                  "quad baseline bytes");

            memset(&quad, 0, sizeof(quad));
            quad.struct_size = sizeof(quad);
            status = qw_pdf_view_edit_scan_detect_quad(g, 0u, &quad, &error);
            CHECK(status == QW_STATUS_OK && quad.eligible == 1 &&
                      quad.detected == 1 && quad.detection_state == 2u &&
                      strcmp(quad.reason, "scan.quad_detected") == 0,
                  "detect_quad reports FOUND");
            CHECK(quad.source_width == 260u && quad.source_height == 220u &&
                      quad.rect_width >= 140u && quad.rect_width <= 180u &&
                      quad.rect_height >= 100u && quad.rect_height <= 140u &&
                      quad.confidence > 0.5 && quad.confidence <= 1.0 &&
                      quad.area_fraction > 0.2 && quad.area_fraction < 0.5 &&
                      quad.draw_instance_id == gdraw.instance_id,
                  "quad geometry and confidence fields");
            CHECK(abs_double(quad.homography[8] - 1.0) <= 1e-9,
                  "quad homography is normalized");
            for (k = 0u; k < 8u; k++) {
                CHECK(isfinite(quad.corners[k]), "quad corner is finite");
            }

            /* perspective preview/apply */
            memset(&preview, 0, sizeof(preview));
            preview.struct_size = sizeof(preview);
            status = qw_pdf_view_edit_scan_preview_perspective(g, 0u,
                                                              &preview,
                                                              &error);
            CHECK(status == QW_STATUS_OK && preview.pixels != NULL &&
                      preview.width == quad.rect_width &&
                      preview.height == quad.rect_height &&
                      preview.pixels_size ==
                          (size_t)preview.width * preview.height * comp &&
                      preview.source_width == 260u &&
                      preview.source_height == 220u &&
                      preview.crop_x == 0u && preview.crop_y == 0u &&
                      preview.detection_state == 2u &&
                      strcmp(preview.reason,
                             "scan.preview_perspective_ready") == 0,
                  "perspective preview returns the rectified canvas");
            copied_size = preview.pixels_size;
            copied = copied_size != 0u ? (uint8_t *)malloc(copied_size)
                                       : NULL;
            CHECK(copied != NULL && preview.pixels != NULL &&
                      memcpy(copied, preview.pixels, copied_size) != NULL,
                  "copy perspective preview pixels");
            qw_pdf_view_edit_scan_preview_destroy(&preview);
            CHECK(qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                &error) == QW_STATUS_OK &&
                      bytes_size == base_size &&
                      memcmp(bytes, base, base_size) == 0,
                  "perspective preview does not mutate bytes");
            free(bytes); bytes = NULL; bytes_size = 0u;
            memset(&apply_info, 0, sizeof(apply_info));
            apply_info.struct_size = sizeof(apply_info);
            status = qw_pdf_view_edit_scan_apply_perspective(g, 0u,
                                                             &apply_info,
                                                             &error);
            CHECK(status == QW_STATUS_OK &&
                      apply_info.width == quad.rect_width &&
                      apply_info.height == quad.rect_height &&
                      apply_info.detection_state == 2u &&
                      apply_info.draw_instance_id == gdraw.instance_id,
                  "perspective apply commits the rectified canvas");
            CHECK(qw_pdf_view_edit_read_pixels(g, gdraw.instance_id, &pixels,
                                               &pixel_size, &error) ==
                      QW_STATUS_OK &&
                      pixel_size == copied_size && pixels != NULL &&
                      memcmp(pixels, copied, copied_size) == 0,
                  "perspective apply readback equals preview");
            CHECK(qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                &error) == QW_STATUS_OK &&
                      view_opens(bytes, bytes_size, 1u),
                  "perspective-applied PDF opens in view");
            {
                QwPdfViewEdit *re = open_edit(bytes, bytes_size);
                const uint8_t *rp = NULL;
                size_t rs = 0u;
                CHECK(re != NULL &&
                          qw_pdf_view_edit_read_pixels(re, gdraw.instance_id,
                                                       &rp, &rs,
                                                       &error) ==
                              QW_STATUS_OK &&
                          rs == copied_size && rp != NULL &&
                          memcmp(rp, copied, copied_size) == 0,
                      "reopened perspective pixels equal the preview");
                qw_pdf_view_edit_close(re);
            }
            free(bytes); bytes = NULL; bytes_size = 0u;
            CHECK(qw_pdf_view_edit_undo(g, &error) == QW_STATUS_OK,
                  "undo perspective apply");
            CHECK(qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                &error) == QW_STATUS_OK &&
                      bytes_size == base_size &&
                      memcmp(bytes, base, base_size) == 0,
                  "undo perspective restores baseline bytes");
            free(bytes); bytes = NULL; bytes_size = 0u;
            free(copied); copied = NULL; copied_size = 0u;

            /* dewarp preview/apply */
            memset(&preview, 0, sizeof(preview));
            preview.struct_size = sizeof(preview);
            status = qw_pdf_view_edit_scan_preview_dewarp(g, 0u, &preview,
                                                          &error);
            CHECK(status == QW_STATUS_OK && preview.pixels != NULL &&
                      preview.width == 260u && preview.height == 220u &&
                      preview.pixels_size == 260u * 220u * comp &&
                      preview.detection_state == 2u &&
                      preview.confidence > 0.0 &&
                      strcmp(preview.reason,
                             "scan.preview_dewarp_ready") == 0,
                  "dewarp preview returns the remapped page");
            copied_size = preview.pixels_size;
            copied = copied_size != 0u ? (uint8_t *)malloc(copied_size)
                                       : NULL;
            CHECK(copied != NULL && preview.pixels != NULL &&
                      memcpy(copied, preview.pixels, copied_size) != NULL,
                  "copy dewarp preview pixels");
            qw_pdf_view_edit_scan_preview_destroy(&preview);
            memset(&apply_info, 0, sizeof(apply_info));
            apply_info.struct_size = sizeof(apply_info);
            status = qw_pdf_view_edit_scan_apply_dewarp(g, 0u, &apply_info,
                                                        &error);
            CHECK(status == QW_STATUS_OK && apply_info.width == 260u &&
                      apply_info.height == 220u &&
                      apply_info.detection_state == 2u,
                  "dewarp apply commits the remapped page");
            CHECK(qw_pdf_view_edit_read_pixels(g, gdraw.instance_id, &pixels,
                                               &pixel_size, &error) ==
                      QW_STATUS_OK &&
                      pixel_size == copied_size && pixels != NULL &&
                      memcmp(pixels, copied, copied_size) == 0,
                  "dewarp apply readback equals preview");
            CHECK(qw_pdf_view_edit_undo(g, &error) == QW_STATUS_OK &&
                      qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                    &error) == QW_STATUS_OK &&
                      bytes_size == base_size &&
                      memcmp(bytes, base, base_size) == 0,
                  "dewarp apply undo restores baseline bytes");
            free(bytes); bytes = NULL; bytes_size = 0u;
            free(copied); copied = NULL; copied_size = 0u;

            /* crop preview/apply and rejection */
            memset(&preview, 0, sizeof(preview));
            preview.struct_size = sizeof(preview);
            status = qw_pdf_view_edit_scan_preview_crop(g, 0u, 10u, 20u, 64u,
                                                        48u, &preview,
                                                        &error);
            CHECK(status == QW_STATUS_OK && preview.pixels != NULL &&
                      preview.width == 64u && preview.height == 48u &&
                      preview.pixels_size == 64u * 48u * comp &&
                      preview.crop_x == 10u && preview.crop_y == 20u &&
                      preview.source_width == 260u &&
                      preview.source_height == 220u &&
                      preview.detection_state == 0u &&
                      strcmp(preview.reason,
                             "scan.preview_crop_ready") == 0,
                  "crop preview returns the requested rectangle");
            copied_size = preview.pixels_size;
            copied = copied_size != 0u ? (uint8_t *)malloc(copied_size)
                                       : NULL;
            CHECK(copied != NULL && preview.pixels != NULL &&
                      memcpy(copied, preview.pixels, copied_size) != NULL,
                  "copy crop preview pixels");
            qw_pdf_view_edit_scan_preview_destroy(&preview);
            memset(&preview, 0, sizeof(preview));
            preview.struct_size = sizeof(preview);
            status = qw_pdf_view_edit_scan_preview_crop(g, 0u, 200u, 20u,
                                                        64u, 48u, &preview,
                                                        &error);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT &&
                      strcmp(error.code, "pdf/scan_crop_out_of_range") == 0 &&
                      preview.pixels == NULL && preview.pixels_size == 0u &&
                      preview.width == 0u && preview.height == 0u &&
                      preview.reason[0] == '\0',
                  "out-of-range crop is refused and zeros the output");
            memset(&preview, 0, sizeof(preview));
            preview.struct_size = sizeof(preview);
            status = qw_pdf_view_edit_scan_preview_crop(g, 0u, 0u, 0u, 0u, 10u,
                                                        &preview, &error);
            CHECK(status == QW_STATUS_ERR_INVALID_ARGUMENT &&
                      strcmp(error.code, "pdf/edit_invalid_argument") == 0 &&
                      preview.pixels == NULL && preview.pixels_size == 0u,
                  "zero-width crop is refused");
            memset(&apply_info, 0, sizeof(apply_info));
            apply_info.struct_size = sizeof(apply_info);
            status = qw_pdf_view_edit_scan_apply_crop(g, 0u, 10u, 20u, 64u,
                                                      48u, &apply_info,
                                                      &error);
            CHECK(status == QW_STATUS_OK && apply_info.width == 64u &&
                      apply_info.height == 48u &&
                      apply_info.draw_instance_id == gdraw.instance_id,
                  "crop apply commits the rectangle");
            CHECK(qw_pdf_view_edit_read_pixels(g, gdraw.instance_id, &pixels,
                                               &pixel_size, &error) ==
                      QW_STATUS_OK &&
                      pixel_size == copied_size && pixels != NULL &&
                      memcmp(pixels, copied, copied_size) == 0,
                  "crop apply readback equals preview");
            CHECK(qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                &error) == QW_STATUS_OK &&
                      view_opens(bytes, bytes_size, 1u),
                  "crop-applied PDF opens in view");
            free(bytes); bytes = NULL; bytes_size = 0u;
            CHECK(qw_pdf_view_edit_undo(g, &error) == QW_STATUS_OK &&
                      qw_pdf_view_edit_write_memory(g, &bytes, &bytes_size,
                                                    &error) == QW_STATUS_OK &&
                      bytes_size == base_size &&
                      memcmp(bytes, base, base_size) == 0,
                  "undo crop restores baseline bytes");
            free(bytes); bytes = NULL; bytes_size = 0u;
            free(copied); copied = NULL; copied_size = 0u;

            memset(&quad, 0, sizeof(quad));
            quad.struct_size = sizeof(quad);
            CHECK(qw_pdf_view_edit_scan_detect_quad(NULL, 0u, &quad,
                                                    &error) ==
                          QW_STATUS_ERR_INVALID_ARGUMENT &&
                      strcmp(error.code, "pdf/view/edit_invalid_argument") ==
                          0,
                  "detect_quad rejects a NULL handle");
            CHECK(qw_pdf_view_edit_scan_preview_dewarp(g, 0u, NULL,
                                                       &error) ==
                          QW_STATUS_ERR_INVALID_ARGUMENT,
                  "dewarp preview requires an output struct");
            free(in);
            free(base);
            qw_pdf_view_edit_close(g);
        }
    }

    /* Dewarp-NONE page: strict FOUND gate refuses without mutation. */
    CHECK(read_file(QW_PDF_VIEW_EDIT_SCAN_DEWARP_GRAY, &input, &input_size),
          "read dewarp-NONE fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open dewarp-NONE editor");
    if (edit != NULL) {
        QwPdfViewEditScanQuadInfo quad;
        uint8_t *base = NULL, *bytes = NULL;
        size_t base_size = 0u, bytes_size = 0u;
        CHECK(qw_pdf_view_edit_write_memory(edit, &base, &base_size,
                                            &error) == QW_STATUS_OK,
              "dewarp-NONE baseline bytes");
        memset(&quad, 0, sizeof(quad));
        quad.struct_size = sizeof(quad);
        CHECK(qw_pdf_view_edit_scan_detect_quad(edit, 0u, &quad, &error) ==
                      QW_STATUS_OK &&
                  quad.eligible == 1 && quad.detected == 0 &&
                  quad.detection_state == 1u &&
                  strcmp(quad.reason, "scan.quad_low_confidence") == 0,
              "wave page quad detection is LOW_CONFIDENCE");
        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        CHECK(qw_pdf_view_edit_scan_preview_perspective(edit, 0u, &preview,
                                                        &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_quad_low_confidence") == 0 &&
                  preview.pixels == NULL && preview.pixels_size == 0u &&
                  preview.width == 0u && preview.height == 0u &&
                  preview.reason[0] == '\0',
              "LOW_CONFIDENCE quad refuses perspective preview");
        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        CHECK(qw_pdf_view_edit_scan_preview_dewarp(edit, 0u, &preview,
                                                   &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_dewarp_not_detected") == 0 &&
                  preview.pixels == NULL && preview.pixels_size == 0u &&
                  preview.width == 0u && preview.height == 0u,
              "dewarp NONE refuses preview");
        memset(&apply_info, 0, sizeof(apply_info));
        apply_info.struct_size = sizeof(apply_info);
        CHECK(qw_pdf_view_edit_scan_apply_dewarp(edit, 0u, &apply_info,
                                                 &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_dewarp_not_detected") == 0 &&
                  apply_info.width == 0u && apply_info.height == 0u &&
                  apply_info.detection_state == 0u,
              "dewarp NONE refuses apply and zeros the output");
        CHECK(qw_pdf_view_edit_write_memory(edit, &bytes, &bytes_size,
                                            &error) == QW_STATUS_OK &&
                  bytes_size == base_size &&
                  memcmp(bytes, base, base_size) == 0,
              "refused geometry leaves the bytes unchanged");
        free(base);
        free(bytes);
        qw_pdf_view_edit_close(edit);
    }
    free(input); input = NULL; input_size = 0u;

    /* Multi-draw page: geometry consumers refuse as ineligible. */
    CHECK(read_file(QW_PDF_VIEW_EDIT_RGB_GRAY, &input, &input_size),
          "read multi-draw fixture");
    edit = open_edit(input, input_size);
    CHECK(edit != NULL, "open multi-draw editor");
    if (edit != NULL) {
        QwPdfViewEditScanQuadInfo quad;
        uint8_t *base = NULL, *bytes = NULL;
        size_t base_size = 0u, bytes_size = 0u;
        CHECK(qw_pdf_view_edit_write_memory(edit, &base, &base_size,
                                            &error) == QW_STATUS_OK,
              "multi-draw baseline bytes");
        memset(&quad, 0, sizeof(quad));
        quad.struct_size = sizeof(quad);
        CHECK(qw_pdf_view_edit_scan_detect_quad(edit, 0u, &quad, &error) ==
                      QW_STATUS_OK &&
                  quad.eligible == 0 && quad.detected == 0,
              "multi-draw page detect_quad is ineligible");
        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        CHECK(qw_pdf_view_edit_scan_preview_perspective(edit, 0u, &preview,
                                                        &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_not_eligible") == 0 &&
                  preview.pixels == NULL && preview.pixels_size == 0u &&
                  preview.width == 0u && preview.height == 0u &&
                  preview.reason[0] == '\0',
              "multi-draw perspective preview refused");
        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        CHECK(qw_pdf_view_edit_scan_preview_dewarp(edit, 0u, &preview,
                                                   &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_not_eligible") == 0 &&
                  preview.pixels == NULL && preview.width == 0u,
              "multi-draw dewarp preview refused");
        memset(&preview, 0, sizeof(preview));
        preview.struct_size = sizeof(preview);
        CHECK(qw_pdf_view_edit_scan_preview_crop(edit, 0u, 0u, 0u, 8u, 8u,
                                                 &preview, &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_not_eligible") == 0 &&
                  preview.pixels == NULL && preview.width == 0u,
              "multi-draw crop preview refused");
        memset(&apply_info, 0, sizeof(apply_info));
        apply_info.struct_size = sizeof(apply_info);
        CHECK(qw_pdf_view_edit_scan_apply_crop(edit, 0u, 0u, 0u, 8u, 8u,
                                               &apply_info, &error) ==
                      QW_STATUS_ERR_UNSUPPORTED &&
                  strcmp(error.code, "pdf/scan_not_eligible") == 0 &&
                  apply_info.width == 0u && apply_info.height == 0u,
              "multi-draw crop apply refused");
        CHECK(qw_pdf_view_edit_write_memory(edit, &bytes, &bytes_size,
                                            &error) == QW_STATUS_OK &&
                  bytes_size == base_size &&
                  memcmp(bytes, base, base_size) == 0,
              "multi-draw refusals leave the bytes unchanged");
        free(base);
        free(bytes);
        qw_pdf_view_edit_close(edit);
    }
    free(input); input = NULL; input_size = 0u;

    qw_pdf_view_edit_scan_preview_destroy(NULL);
    qw_pdf_view_edit_close(NULL);
    qw_pdf_view_edit_free(NULL);
    if (failures != 0) {
        fprintf(stderr, "pdf_view_edit_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_view_edit_test passed\n");
    return 0;
}
