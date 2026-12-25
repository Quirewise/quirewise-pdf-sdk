/*
 * K4 reader interaction tests: logical source text, cluster/UTF-8/UTF-16
 * mapping, hit testing, selection/copy, search normalization and offset
 * mapping, user/display/device coordinate mapping, vertical cells and the
 * empty/scan/hidden-text regression pages.
 */

#include "pdf_view_text_test_util.h"

/* ------------------------------------------------------------ S02 sample --- */

static void test_s02_equiv(void) {
    QwPdfViewDoc *doc = open_fixture("interaction", "t12_s02_equiv.pdf");
    QwPdfViewTextSnapshot *snap;
    QwPdfViewTextSnapshotInfo info;
    QwPdfViewPageInfo page_info;
    QwPdfViewTextLine line;
    QwError error;
    char expected[9 * 80 + 1];
    char expected_norm[9 * 80 + 1];
    size_t i;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;
    const char *text;
    QwPdfViewTextHit hit;

    CHECK(doc != NULL, "s02 opens");
    if (doc == NULL) {
        return;
    }
    snap = snapshot_of(doc);
    CHECK(snap != NULL, "s02 snapshot");
    if (snap == NULL) {
        qw_pdf_view_release(doc);
        return;
    }
    expect_hit(snap, "center c0", 12.75, 189.85, 0u, 1u, 1, 0);
    expect_hit(snap, "center c1", 21.75, 189.85, 1u, 2u, 1, 0);
    expect_hit(snap, "center c2", 30.75, 189.85, 2u, 3u, 1, 0);
    expect_hit(snap, "left edge c0", 8.25, 189.85, 0u, 0u, 0, 0);
    expect_hit(snap, "shared boundary c0/c1", 17.25, 189.85, 1u, 1u, 0, 0);
    expect_hit(snap, "shared boundary c1/c2", 26.25, 189.85, 2u, 2u, 0, 0);
    expect_hit(snap, "right edge c25", 242.25, 189.85, 25u, 26u, 1, 0);
    expect_hit(snap, "top edge c0", 12.75, 194.35, 0u, 1u, 1, 0);
    expect_hit(snap, "bottom edge c0", 12.75, 185.35, 0u, 1u, 1, 0);
    expect_hit(snap, "line1 c0 center", 14.25, 171.35, 26u, 28u, 1, 0);
    expect_hit(snap, "line1 boundary c0/c1", 20.25, 171.35, 27u, 28u, 0, 0);
    expect_hit_none(snap, "blank between lines", 12.75, 181.0);
    expect_hit_none(snap, "blank right of text", 400.0, 190.0);
    expect_hit_none(snap, "blank below last line", 12.75, 5.0);

    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_snapshot_info(snap, &info) == QW_STATUS_OK,
          "s02 info");
    CHECK(info.line_count == 9u, "s02 9 lines");
    CHECK(info.cluster_count == 234u, "s02 234 clusters");
    CHECK(info.char_count == 234u, "s02 234 chars");
    CHECK(qw_pdf_view_text_refinement(snap) == QW_PDF_VIEW_TEXT_REFINE_COMPLEX,
          "s02 complex refinement");
    CHECK((info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_TEXT) != 0u &&
              (info.flags & QW_PDF_VIEW_TEXT_FLAG_HAS_VISIBLE_TEXT) != 0u,
          "s02 flags");
    CHECK(qw_pdf_view_text_source_utf16_units(snap) == 242u,
          "s02 source 242 u16");
    text = qw_pdf_view_text_source_text(snap, &bytes);
    CHECK(bytes == 710u, "s02 source 710 bytes");
    expected[0] = '\0';
    expected_norm[0] = '\0';
    for (i = 0u; i < 9u; ++i) {
        if (i > 0u) {
            strcat(expected, "\n");
            strcat(expected_norm, " ");
        }
        strcat(expected, S02_LINE);
        strcat(expected_norm, S02_LINE);
#ifdef QUIREWISE_PDF_VIEW_USE_UNICODE
        {
            char *hit;
            while ((hit = strstr(expected_norm, "\xEF\xBC\x8C")) != NULL) {
                *hit = ',';
                memmove(hit + 1, hit + 3, strlen(hit + 3) + 1u);
            }
        }
#endif
    }
    CHECK(strcmp(text, expected) == 0, "s02 source text");
    text = qw_pdf_view_text_normalized_text(snap, &bytes);
    CHECK(strcmp(text, expected_norm) == 0, "s02 normalized text");
    CHECK(qw_pdf_view_text_normalized_utf16_units(snap) == 242u,
          "s02 normalized u16");
#ifdef QUIREWISE_PDF_VIEW_USE_UNICODE
    {
        int found = 0;
        size_t norm_start = 0u;
        size_t norm_end = 0u;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_search(snap, "\xEF\xBC\x8C", 0u, &found,
                                      &norm_start, &norm_end,
                                      &error) == QW_STATUS_OK &&
                  found == 1,
              "s02 unicode fullwidth comma search");
        found = 0;
        CHECK(qw_pdf_view_text_search(snap, ",", 0u, &found, &norm_start,
                                      &norm_end, &error) == QW_STATUS_OK &&
                  found == 1,
              "s02 unicode ascii comma search");
    }
#endif

    /* line geometry and cluster mapping */
    line = *qw_pdf_view_text_line(snap, 0u);
    CHECK(line.origin_x == 8.25 && line.origin_y == 185.35,
          "line0 origin");
    CHECK(line.bbox.x0 == 8.25 && line.bbox.y0 == 185.35 &&
              line.bbox.x1 == 242.25 && line.bbox.y1 == 194.35,
          "line0 bbox");
    line = *qw_pdf_view_text_line(snap, 1u);
    CHECK(line.bbox.x1 == 320.25 && line.bbox.y1 == 177.35, "line1 bbox");
    line = *qw_pdf_view_text_line(snap, 2u);
    CHECK(line.bbox.x1 == 398.25 && line.bbox.y1 == 160.35, "line2 bbox");
    CHECK(qw_pdf_view_text_cluster_u16_range(snap, 0u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 0u && end == 1u,
          "c0 u16 range");
    CHECK(qw_pdf_view_text_cluster_u16_range(snap, 26u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 27u && end == 28u,
          "c26 u16 range");
    CHECK(qw_pdf_view_text_cluster_u16_range(snap, 233u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 241u && end == 242u,
          "c233 u16 range");
    CHECK(qw_pdf_view_text_cluster_byte_range(snap, 0u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 0u && end == 3u,
          "c0 byte range");
    CHECK(qw_pdf_view_text_cluster_byte_range(snap, 233u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 707u && end == 710u,
          "c233 byte range");
    {
        QwPdfLayoutQuad quad;
        CHECK(qw_pdf_view_text_cluster_quad(snap, 0u, &quad) == QW_STATUS_OK,
              "c0 quad");
        CHECK(near(quad.corner[0].x, 8.25, 1e-9) &&
                  near(quad.corner[0].y, 185.35, 1e-9) &&
                  near(quad.corner[1].x, 17.25, 1e-9) &&
                  near(quad.corner[2].y, 194.35, 1e-9),
              "c0 quad values");
        CHECK(qw_pdf_view_text_cluster_quad(snap, 233u, &quad) ==
                  QW_STATUS_OK,
              "c233 quad");
        CHECK(near(quad.corner[0].x, 383.25, 1e-9) &&
                  near(quad.corner[0].y, 15.35, 1e-9) &&
                  near(quad.corner[1].x, 398.25, 1e-9) &&
                  near(quad.corner[3].y, 30.35, 1e-9),
              "c233 quad values");
    }
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 1u, &end) == QW_STATUS_OK &&
              end == 3u,
          "source u16 1 -> byte 3");
    CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 3u, &start) ==
                  QW_STATUS_OK &&
              start == 1u,
          "source byte 3 -> u16 1");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 242u, &end) ==
                  QW_STATUS_OK &&
              end == 710u,
          "source u16 end -> byte end");

    /* selections */
    {
        static const uint32_t first_two[] = {0u, 1u};
        static const uint32_t first_five[] = {21u, 22u, 23u, 24u, 25u};
        static const uint32_t last_two[] = {232u, 233u};
        uint32_t cross[27];
        char cross_text[9 * 80 + 1];
        QwPdfViewTextSelection *selection = NULL;
        QwPdfViewTextSelection *drag = NULL;
        static const uint32_t drag_ids[27] = {
            0u,  1u,  2u,  3u,  4u,  5u,  6u,  7u,  8u,  9u,  10u, 11u, 12u, 13u,
            14u, 15u, 16u, 17u, 18u, 19u, 20u, 21u, 22u, 23u, 24u, 25u, 26u
        };

        for (i = 0u; i < 27u; ++i) {
            cross[i] = (uint32_t)i;
        }
        snprintf(cross_text, sizeof(cross_text), "%s\n阅", S02_LINE);
        expect_selection_both(snap, "s02 [0,2)", 0u, 2u, first_two, 2u,
                              "阅读");
        expect_selection_both(snap, "s02 cross-line", 0u, 28u, cross, 27u,
                              cross_text);
        expect_selection_both(snap, "s02 [240,242]", 240u, 242u, last_two, 2u,
                              "书馆");
        expect_selection(snap, "s02 empty range", 242u, 242u, NULL, 0u, "");
        /* drag selection: left half of first char to right half of line1 c0 */
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_select_points(snap, 10.5, 189.85, 17.25, 171.35,
                                             &drag, &error) == QW_STATUS_OK,
              "s02 drag status");
        if (drag != NULL) {
            size_t idx;
            CHECK(qw_pdf_view_text_selection_cluster_count(drag) == 27u,
                  "s02 drag clusters");
            for (idx = 0u; idx < 27u; ++idx) {
                CHECK(qw_pdf_view_text_selection_cluster(drag, idx) ==
                          drag_ids[idx],
                      "s02 drag ids");
            }
            CHECK(strcmp(qw_pdf_view_text_selection_text(drag, NULL),
                         cross_text) == 0,
                  "s02 drag text");
            CHECK(qw_pdf_view_text_selection_reversed(drag) == 0,
                  "s02 drag direction");
            CHECK(qw_pdf_view_text_selection_anchor_u16(drag) == 0u &&
                      qw_pdf_view_text_selection_focus_u16(drag) == 28u,
                  "s02 drag carets");
            qw_pdf_view_text_selection_free(drag);
        }
        qw_error_clear(&error);
        drag = NULL;
        CHECK(qw_pdf_view_text_select_points(snap, 17.25, 171.35, 10.5, 189.85,
                                             &drag, &error) == QW_STATUS_OK,
              "s02 reverse drag status");
        if (drag != NULL) {
            CHECK(qw_pdf_view_text_selection_reversed(drag) == 1,
                  "s02 reverse drag flag");
            CHECK(qw_pdf_view_text_selection_anchor_u16(drag) == 28u &&
                      qw_pdf_view_text_selection_focus_u16(drag) == 0u,
                  "s02 reverse drag carets");
            CHECK(strcmp(qw_pdf_view_text_selection_text(drag, NULL),
                         cross_text) == 0,
                  "s02 reverse drag text");
            CHECK(qw_pdf_view_text_selection_cluster_count(drag) == 27u,
                  "s02 reverse drag clusters");
            qw_pdf_view_text_selection_free(drag);
        }
        qw_error_clear(&error);
        drag = (QwPdfViewTextSelection *)&info;
        CHECK(qw_pdf_view_text_select_points(snap, 400.0, 190.0, 10.5, 189.85,
                                             &drag, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "s02 drag from blank fails");
        CHECK(drag == NULL, "s02 drag from blank clears output");
        CHECK(strcmp(error.code, QW_PDF_VIEW_TEXT_ERROR_NO_HIT) == 0,
              "s02 drag from blank error token");
        /* highlight quads of a single-line selection */
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_select_logical(snap, 21u, 26u, &selection,
                                              &error) == QW_STATUS_OK,
              "s02 first_five status");
        if (selection != NULL) {
            size_t idx;
            CHECK(qw_pdf_view_text_selection_cluster_count(selection) == 5u,
                  "s02 first_five count");
            for (idx = 0u; idx < 5u; ++idx) {
                CHECK(qw_pdf_view_text_selection_cluster(selection, idx) ==
                          first_five[idx],
                      "s02 first_five ids");
            }
            CHECK(strcmp(qw_pdf_view_text_selection_text(selection, NULL),
                         "国家图书馆") == 0,
                  "s02 first_five text");
            CHECK(qw_pdf_view_text_selection_start_u16(selection) == 21u &&
                      qw_pdf_view_text_selection_end_u16(selection) == 26u,
                  "s02 first_five range");
            check_quads(selection, snap, "s02 first_five");
            qw_pdf_view_text_selection_free(selection);
        }
    }

    /* search + normalized offset mapping */
    expect_search(snap, "s02 search 国家图书馆", "国家图书馆", 0u, 1, 21u,
                  26u);
    expect_search(snap, "s02 search 国家图书馆 next", "国家图书馆", 26u, 1,
                  48u, 53u);
    expect_search(snap, "s02 search 图书馆", "图书馆", 0u, 1, 23u, 26u);
    expect_search(snap, "s02 search at end", "国家图书馆", 242u, 0, 0u, 0u);
    expect_search(snap, "s02 search missing", "不存在", 0u, 0, 0u, 0u);
    {
        static const uint32_t ids0[] = {21u, 22u, 23u, 24u, 25u};
        static const uint32_t ids1[] = {47u, 48u, 49u, 50u, 51u};
        expect_norm_selection(snap, "s02 norm sel line0", 21u, 26u, ids0, 5u,
                              "国家图书馆", 21u, 26u);
        expect_norm_selection(snap, "s02 norm sel line1", 48u, 53u, ids1, 5u,
                              "国家图书馆", 48u, 53u);
        CHECK(qw_pdf_view_text_normalized_unit_span(snap, 21u, &start, &end) ==
                      QW_STATUS_OK &&
                  start == 21u && end == 22u,
              "s02 norm unit 21 span");
        CHECK(qw_pdf_view_text_normalized_unit_span(snap, 26u, &start, &end) ==
                      QW_STATUS_OK &&
                  start == 26u && end == 27u,
              "s02 norm unit 26 span (newline)");
        CHECK(qw_pdf_view_text_normalized_range_to_logical(snap, 21u, 26u,
                                                           &start, &end) ==
                      QW_STATUS_OK &&
                  start == 21u && end == 26u,
              "s02 norm range to logical");
        CHECK(qw_pdf_view_text_logical_range_to_normalized(snap, 0u, 26u,
                                                           &start, &end) ==
                      QW_STATUS_OK &&
                  start == 0u && end == 26u,
              "s02 logical range to norm");
    }

    /* coordinate mapping: 430x200 page, scale 1 and a clipped/mirrored view */
    memset(&page_info, 0, sizeof(page_info));
    page_info.struct_size = sizeof(page_info);
    CHECK(qw_pdf_view_page_info(doc, 0u, &page_info) == QW_STATUS_OK,
          "s02 page info");
    {
        QwPdfViewTextMapping mapping;
        QwPdfLayoutQuad quad;
        QwPdfLayoutQuad back;
        QwPdfLayoutQuad sel_quad;
        QwPdfViewBox viewport;
        double x = 0.0;
        double y = 0.0;

        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_mapping_init(&page_info, NULL, 1.0, 0, 0,
                                            &mapping, &error) == QW_STATUS_OK,
              "s02 mapping init");
        CHECK(mapping.width == 430 && mapping.height == 200, "s02 map extent");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 12.75, 189.85,
                  QW_PDF_VIEW_TEXT_SPACE_DISPLAY, &x, &y) == QW_STATUS_OK &&
                  near(x, 12.75, 1e-9) && near(y, 10.15, 1e-9),
              "s02 user->display");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, 12.75, 10.15,
                  QW_PDF_VIEW_TEXT_SPACE_USER, &x, &y) == QW_STATUS_OK &&
                  near(x, 12.75, 1e-9) && near(y, 189.85, 1e-9),
              "s02 display->user");
        CHECK(qw_pdf_view_text_cluster_quad(snap, 0u, &quad) == QW_STATUS_OK,
              "s02 quad");
        CHECK(qw_pdf_view_text_mapping_quad(&mapping,
                                            QW_PDF_VIEW_TEXT_SPACE_USER, &quad,
                                            QW_PDF_VIEW_TEXT_SPACE_DEVICE,
                                            &back) == QW_STATUS_OK,
              "s02 quad->device");
        {
            QwPdfViewTextSelection *selection = NULL;
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_select_logical(snap, 0u, 2u, &selection,
                                                  &error) == QW_STATUS_OK,
                  "s02 quad selection");
            if (selection != NULL) {
                CHECK(qw_pdf_view_text_selection_quad(selection, 0u,
                                                      &sel_quad) ==
                          QW_STATUS_OK,
                      "s02 selection quad");
                CHECK(qw_pdf_view_text_mapping_quad(
                          &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, &sel_quad,
                          QW_PDF_VIEW_TEXT_SPACE_DEVICE, &back) ==
                          QW_STATUS_OK,
                      "s02 sel quad->device");
                CHECK(qw_pdf_view_text_mapping_quad(
                          &mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE, &back,
                          QW_PDF_VIEW_TEXT_SPACE_USER, &quad) == QW_STATUS_OK,
                      "s02 sel quad back");
                {
                    int corner;
                    for (corner = 0; corner < 4; ++corner) {
                        CHECK(near(quad.corner[corner].x,
                                   sel_quad.corner[corner].x, 1e-9) &&
                                  near(quad.corner[corner].y,
                                       sel_quad.corner[corner].y, 1e-9),
                              "s02 highlight quad back-projection");
                    }
                }
                qw_pdf_view_text_selection_free(selection);
            }
        }
        viewport.x0 = 10.0;
        viewport.y0 = 20.0;
        viewport.x1 = 210.0;
        viewport.y1 = 120.0;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_mapping_init(&page_info, &viewport, 2.5, 0, 0,
                                            &mapping, &error) == QW_STATUS_OK,
              "s02 fractional mapping init");
        CHECK(mapping.width == 500 && mapping.height == 250,
              "s02 fractional map extent");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 12.75, 189.85,
                  QW_PDF_VIEW_TEXT_SPACE_DEVICE, &x, &y) == QW_STATUS_OK,
              "s02 user->device");
        /* display (12.75, 10.15) is outside the viewport [10,20]-[210,120]
         * vertically, so use a point inside: user (54.25, 99.85) -> display
         * (54.25, 100.15) -> local (44.25, 80.15) -> device (110.625, 200.375) */
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 54.25, 99.85,
                  QW_PDF_VIEW_TEXT_SPACE_DEVICE, &x, &y) == QW_STATUS_OK &&
                  near(x, 110.625, 1e-9) && near(y, 200.375, 1e-9),
              "s02 viewport device");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE, 110.625, 200.375,
                  QW_PDF_VIEW_TEXT_SPACE_USER, &x, &y) == QW_STATUS_OK &&
                  near(x, 54.25, 1e-9) && near(y, 99.85, 1e-9),
              "s02 viewport back");
    }

    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_hit_test(snap, NAN, 0.0, &hit, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "hit NAN rejected");
    qw_pdf_view_page_text_snapshot_free(snap);
    qw_pdf_view_release(doc);
}

/* ------------------------------------------------------ vertical samples --- */

static void test_vertical(void) {
    QwPdfViewDoc *doc;
    QwPdfViewTextSnapshot *snap;
    QwPdfViewTextSnapshotInfo info;
    QwPdfLayoutQuad quad;
    QwError error;
    size_t start = 0u;
    size_t end = 0u;
    size_t bytes = 0u;
    QwPdfViewTextHit hit;
    QwPdfViewPageInfo page_info;
    QwPdfViewTextMapping mapping;
    double x = 0.0;
    double y = 0.0;

    /* metrics: one top-to-bottom column of six cells */
    doc = open_fixture("interaction", "t09_vertical_metrics.pdf");
    CHECK(doc != NULL, "v-metrics opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-metrics snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 1u && info.cluster_count == 6u,
                  "v-metrics lines/clusters");
            CHECK(qw_pdf_view_text_refinement(snap) ==
                      QW_PDF_VIEW_TEXT_REFINE_BASE_FALLBACK,
                  "v-metrics base fallback");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "中文一12、") == 0 &&
                      bytes == 14u &&
                      qw_pdf_view_text_source_utf16_units(snap) == 6u,
                  "v-metrics source text");
            CHECK(qw_pdf_view_text_cluster_quad(snap, 0u, &quad) ==
                          QW_STATUS_OK &&
                      near(quad.corner[0].x, 90.0, 1e-9) &&
                      near(quad.corner[0].y, 700.0, 1e-9) &&
                      near(quad.corner[1].y, 680.0, 1e-9) &&
                      near(quad.corner[2].x, 110.0, 1e-9),
                  "v-metrics c0 cell quad");
            CHECK(qw_pdf_view_text_cluster_quad(snap, 5u, &quad) ==
                          QW_STATUS_OK &&
                      near(quad.corner[0].x, 95.0, 1e-9) &&
                      near(quad.corner[0].y, 610.0, 1e-9) &&
                      near(quad.corner[1].y, 590.0, 1e-9),
                  "v-metrics c5 cell quad");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 0u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 0u && end == 1u,
                  "v-metrics c0 range");
            expect_hit(snap, "v-metrics c0 center", 100.0, 690.0, 0u, 1u, 1,
                       0);
            expect_hit(snap, "v-metrics c1 center", 100.0, 671.5, 1u, 2u, 1,
                       0);
            expect_hit(snap, "v-metrics c0/c1 boundary", 100.0, 680.0, 1u, 1u,
                       0, 0);
            expect_hit(snap, "v-metrics c3 center", 100.0, 639.0, 3u, 4u, 1,
                       0);
            expect_hit_none(snap, "v-metrics blank", 150.0, 700.0);
            {
                static const uint32_t first3[] = {0u, 1u, 2u};
                static const uint32_t last3[] = {3u, 4u, 5u};
                expect_selection_both(snap, "v-metrics [0,3)", 0u, 3u, first3,
                                      3u, "中文一");
                expect_selection_both(snap, "v-metrics [3,6)", 3u, 6u, last3,
                                      3u, "12、");
            }
            expect_search(snap, "v-metrics search 文一", "文一", 0u, 1, 1u,
                          3u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* columns: two vertical columns, reading down each column */
    doc = open_fixture("interaction", "t09_vertical_columns.pdf");
    CHECK(doc != NULL, "v-columns opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-columns snapshot");
        if (snap != NULL) {
            static const uint32_t cross_ids[] = {1u, 2u, 3u, 4u};
            static const uint32_t all_ids[] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u};
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 2u && info.cluster_count == 8u,
                  "v-columns lines/clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "中文一\n12、12") == 0,
                  "v-columns source text");
            CHECK(bytes == 17u &&
                      qw_pdf_view_text_source_utf16_units(snap) == 9u,
                  "v-columns source sizes");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 3u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 4u && end == 5u,
                  "v-columns c3 range");
            expect_hit(snap, "v-columns column boundary", 220.0, 698.0, 1u,
                       1u, 0, 0);
            expect_hit(snap, "v-columns c4 center", 120.0, 692.0, 4u, 6u, 1,
                       0);
            expect_selection_both(snap, "v-columns [1,6)", 1u, 6u, cross_ids,
                                  4u, "文一\n12");
            expect_selection_both(snap, "v-columns all", 0u, 9u, all_ids, 8u,
                                  "中文一\n12、12");
            expect_search(snap, "v-columns search 12", "12", 0u, 1, 4u, 6u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* state: four clusters on distinct baselines -> four lines */
    doc = open_fixture("interaction", "t09_vertical_state.pdf");
    CHECK(doc != NULL, "v-state opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-state snapshot");
        if (snap != NULL) {
            static const uint32_t all_ids[] = {0u, 1u, 2u, 3u};
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 4u && info.cluster_count == 4u,
                  "v-state lines/clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "中\n中\n中\n中") == 0,
                  "v-state source text");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 1u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 2u && end == 3u,
                  "v-state c1 range");
            expect_hit(snap, "v-state c2 center", 150.0, 594.5, 2u, 5u, 1, 0);
            expect_selection_both(snap, "v-state all", 0u, 7u, all_ids, 4u,
                                  "中\n中\n中\n中");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* mixed: horizontal run first, then a vertical column */
    doc = open_fixture("interaction", "t09_vertical_tj_mixed.pdf");
    CHECK(doc != NULL, "v-mixed opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-mixed snapshot");
        if (snap != NULL) {
            static const uint32_t all_ids[] = {0u, 1u, 2u, 3u, 4u, 5u};
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 2u && info.cluster_count == 6u,
                  "v-mixed lines/clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "AB\n中文一1") == 0,
                  "v-mixed source text");
            expect_hit(snap, "v-mixed horizontal c0", 46.0, 706.0, 0u, 1u, 1,
                       0);
            expect_hit(snap, "v-mixed vertical c2", 100.0, 689.0, 2u, 4u, 1,
                       0);
            expect_selection_both(snap, "v-mixed all", 0u, 7u, all_ids, 6u,
                                  "AB\n中文一1");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* no ToUnicode: vertical cells still hit, no text to copy */
    doc = open_fixture("interaction", "t09_vertical_no_tounicode.pdf");
    CHECK(doc != NULL, "v-unmapped opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-unmapped snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 2u, "v-unmapped clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), "") ==
                          0 &&
                      bytes == 0u &&
                      qw_pdf_view_text_source_utf16_units(snap) == 0u,
                  "v-unmapped empty source");
            expect_hit(snap, "v-unmapped c0 center", 100.0, 689.0, 0u, 0u, 1,
                       0);
            expect_selection(snap, "v-unmapped empty range", 0u, 0u, NULL, 0u,
                             "");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* defaults: one vertical default-width cluster; case-folded search */
    doc = open_fixture("interaction", "t09_vertical_defaults.pdf");
    CHECK(doc != NULL, "v-defaults opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-defaults snapshot");
        if (snap != NULL) {
            static const uint32_t id0[] = {0u};
            expect_hit(snap, "v-defaults center", 50.0, 95.0, 0u, 1u, 1, 0);
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "x") == 0,
                  "v-defaults normalized");
            expect_search(snap, "v-defaults search X", "X", 0u, 1, 0u, 1u);
            expect_norm_selection(snap, "v-defaults norm selection", 0u, 1u,
                                  id0, 1u, "X", 0u, 1u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* rotated vertical page: /CropBox + /Rotate 90 + /UserUnit 2 */
    doc = open_fixture("interaction", "t09_vertical_rotated.pdf");
    CHECK(doc != NULL, "v-rotated opens");
    if (doc != NULL) {
        static const uint32_t both[] = {0u, 1u};
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "v-rotated snapshot");
        if (snap != NULL) {
            memset(&page_info, 0, sizeof(page_info));
            page_info.struct_size = sizeof(page_info);
            CHECK(qw_pdf_view_page_info(doc, 0u, &page_info) == QW_STATUS_OK,
                  "v-rotated page info");
            CHECK(page_info.rotation == 90 && page_info.user_unit == 2.0 &&
                      near(page_info.width, 800.0, 1e-9) &&
                      near(page_info.height, 560.0, 1e-9),
                  "v-rotated page size");
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_mapping_init(&page_info, NULL, 1.0, 0, 0,
                                                &mapping, &error) ==
                      QW_STATUS_OK,
                  "v-rotated mapping");
            CHECK(mapping.width == 800 && mapping.height == 560,
                  "v-rotated map extent");
            CHECK(qw_pdf_view_text_mapping_point(
                      &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 140.0, 350.0,
                      QW_PDF_VIEW_TEXT_SPACE_DISPLAY, &x, &y) == QW_STATUS_OK &&
                      near(x, 640.0, 1e-9) && near(y, 240.0, 1e-9),
                  "v-rotated corner->display");
            CHECK(qw_pdf_view_text_mapping_point(
                      &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, 640.0, 240.0,
                      QW_PDF_VIEW_TEXT_SPACE_USER, &x, &y) == QW_STATUS_OK &&
                      near(x, 140.0, 1e-9) && near(y, 350.0, 1e-9),
                  "v-rotated corner->user");
            /* cell 0 centre (150, 339) -> display (618, 260) */
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_hit_test_space(
                      snap, &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, 618.0,
                      260.0, &hit, &error) == QW_STATUS_OK &&
                      hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER &&
                      hit.cluster == 0u && hit.caret_u16 == 1u,
                  "v-rotated display hit");
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_hit_test_space(
                      snap, &mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE, 618.0,
                      260.0, &hit, &error) == QW_STATUS_OK &&
                      hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER &&
                      hit.cluster == 0u,
                  "v-rotated device hit");
            expect_selection_both(snap, "v-rotated both", 0u, 2u, both, 2u,
                                  "中文");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }
}

/* ----------------------------------------- search normalization fixture --- */

static void test_search_fixture(void) {
    QwPdfViewDoc *doc = open_fixture("interaction", "t12_search.pdf");
    QwPdfViewTextSnapshot *snap;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;
    static const char *source = "Hello  WORLD\nhy-\nphen\nzero\xE2\x80\x8B"
                                "width\n"
                                "e\xCC\x81x";
    static const char *normalized = "hello world hyphen zerowidth ex";

    CHECK(doc != NULL, "search fixture opens");
    if (doc == NULL) {
        return;
    }
    snap = snapshot_of(doc);
    CHECK(snap != NULL, "search fixture snapshot");
    if (snap == NULL) {
        qw_pdf_view_release(doc);
        return;
    }
    qw_pdf_view_text_snapshot_info(snap, &info);
    CHECK(info.line_count == 5u && info.cluster_count == 31u,
          "search fixture lines/clusters");
    CHECK(qw_pdf_view_text_refinement(snap) == QW_PDF_VIEW_TEXT_REFINE_COMPLEX,
          "search fixture complex");
    CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), source) == 0 &&
              bytes == 39u &&
              qw_pdf_view_text_source_utf16_units(snap) == 36u,
          "search fixture source");
    CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes), normalized) ==
                  0 &&
              bytes == 31u &&
              qw_pdf_view_text_normalized_utf16_units(snap) == 31u,
          "search fixture normalized");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 26u, &start) ==
                  QW_STATUS_OK &&
              start == 26u,
          "search u16 26 -> byte 26");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 27u, &start) ==
                  QW_STATUS_OK &&
              start == 29u,
          "search u16 27 -> byte 29");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 35u, &start) ==
                  QW_STATUS_OK &&
              start == 38u,
          "search u16 35 -> byte 38");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 36u, &start) ==
                  QW_STATUS_OK &&
              start == 39u,
          "search u16 36 -> byte 39");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 34u, &start) ==
                  QW_STATUS_OK &&
              start == 36u,
          "search u16 34 (combining) -> byte 36");
    CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 33u, &start) ==
                  QW_STATUS_OK &&
              start == 35u,
          "search u16 33 (e) -> byte 35");
    CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 37u, &start) ==
                  QW_STATUS_OK &&
              start == 34u,
          "search byte 37 inside mark -> u16 34");
    CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 27u, &start) ==
                  QW_STATUS_OK &&
              start == 26u,
          "search byte 27 inside ZWSP -> u16 26");
    CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 39u, &start) ==
                  QW_STATUS_OK &&
              start == 36u,
          "search byte 39 -> u16 36");

    /* cluster geometry: ZWSP is a degenerate zero-advance cluster */
    {
        QwPdfLayoutQuad quad;
        CHECK(qw_pdf_view_text_cluster_quad(snap, 23u, &quad) == QW_STATUS_OK,
              "search ZWSP quad");
        CHECK(near(quad.corner[0].x, 34.0, 1e-9) &&
                  near(quad.corner[0].y, 40.0, 1e-9) &&
                  near(quad.corner[1].x, 34.0, 1e-9) &&
                  near(quad.corner[1].y, 40.0, 1e-9) &&
                  near(quad.corner[2].y, 52.0, 1e-9),
              "search ZWSP degenerate quad");
        CHECK(qw_pdf_view_text_cluster_u16_range(snap, 29u, &start, &end) ==
                      QW_STATUS_OK &&
                  start == 33u && end == 35u,
              "search e+mark range");
    }

    expect_hit(snap, "search space1 center", 43.0, 106.0, 5u, 6u, 1, 0);
    expect_hit(snap, "search space2 center", 49.0, 106.0, 6u, 7u, 1, 0);
    expect_hit(snap, "search o/space1 boundary", 40.0, 106.0, 5u, 5u, 0, 0);
    expect_hit(snap, "search space2/W boundary", 52.0, 106.0, 7u, 7u, 0, 0);
    expect_hit(snap, "search h center", 13.0, 86.0, 12u, 14u, 1, 0);
    expect_hit(snap, "search hyphen center", 25.0, 86.0, 14u, 16u, 1, 0);
    expect_hit(snap, "search ZWSP at its cell", 34.0, 46.0, 23u, 26u, 0, 0);
    expect_hit(snap, "search e+mark center", 13.0, 26.0, 29u, 35u, 1, 0);
    expect_hit(snap, "search x center", 19.0, 26.0, 30u, 36u, 1, 0);
    expect_hit_none(snap, "search blank", 200.0, 100.0);
    expect_hit_none(snap, "search blank below", 13.0, 6.0);

    {
        static const uint32_t hello_world[] = {0u, 1u, 2u, 3u, 4u, 5u, 6u,
                                               7u, 8u, 9u, 10u, 11u};
        static const uint32_t hyphen_ids[] = {12u, 13u, 14u, 15u, 16u, 17u,
                                              18u};
        static const uint32_t zero_ids[] = {19u, 20u, 21u, 22u, 23u, 24u,
                                            25u, 26u, 27u, 28u};
        static const uint32_t ex_ids[] = {29u, 30u};
        static const uint32_t world_hyphen[] = {7u,  8u,  9u,  10u, 11u, 12u,
                                                13u, 14u, 15u, 16u, 17u, 18u};
        expect_norm_selection(snap, "search norm hello world", 0u, 11u,
                              hello_world, 12u, "Hello  WORLD", 0u, 12u);
        expect_norm_selection(snap, "search norm hyphen", 12u, 18u,
                              hyphen_ids, 7u, "hy-\nphen", 13u, 21u);
        expect_norm_selection(snap, "search norm zerowidth", 19u, 28u, zero_ids,
                              10u, "zero\xE2\x80\x8Bwidth", 22u, 32u);
        expect_norm_selection(snap, "search norm ex", 29u, 31u, ex_ids, 2u,
                              "e\xCC\x81x", 33u, 36u);
        expect_norm_selection(snap, "search norm world hyphen", 6u, 18u,
                              world_hyphen, 12u, "WORLD\nhy-\nphen", 7u, 21u);
        expect_selection_both(snap, "search logical hyphen", 13u, 21u,
                              hyphen_ids, 7u, "hy-\nphen");
        expect_selection_both(snap, "search logical line1", 0u, 12u,
                              hello_world, 12u, "Hello  WORLD");
    }

    expect_search(snap, "search HELLO WORLD", "HELLO WORLD", 0u, 1, 0u, 11u);
    expect_search(snap, "search hyphen", "hyphen", 0u, 1, 12u, 18u);
    expect_search(snap, "search hyphen from 13", "hyphen", 13u, 0, 0u, 0u);
    expect_search(snap, "search zerowidth", "zerowidth", 0u, 1, 19u, 28u);
    expect_search(snap, "search zero width", "zero width", 0u, 0, 0u, 0u);
    expect_search(snap, "search ex", "ex", 0u, 1, 29u, 31u);
    expect_search(snap, "search world hyphen", "world hyphen", 0u, 1, 6u,
                  18u);
    expect_search(snap, "search hello", "hello", 0u, 1, 0u, 5u);
    expect_search(snap, "search missing", "xyz", 0u, 0, 0u, 0u);
    expect_search(snap, "search empty query", "", 0u, 0, 0u, 0u);
    expect_search(snap, "search spaces only", "   ", 0u, 0, 0u, 0u);

    /* normalized unit spans and range mapping across collapsed whitespace */
    CHECK(qw_pdf_view_text_normalized_unit_span(snap, 5u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 5u && end == 7u,
          "search norm unit 5 spans two spaces");
    CHECK(qw_pdf_view_text_normalized_unit_span(snap, 11u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 12u && end == 13u,
          "search norm unit 11 spans newline");
    CHECK(qw_pdf_view_text_normalized_unit_span(snap, 18u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 21u && end == 22u,
          "search norm unit 18 spans newline");
    CHECK(qw_pdf_view_text_normalized_unit_span(snap, 29u, &start, &end) ==
                  QW_STATUS_OK &&
              start == 33u && end == 35u,
          "search norm unit 29 spans e+mark cluster");
    CHECK(qw_pdf_view_text_normalized_range_to_logical(snap, 12u, 18u, &start,
                                                       &end) == QW_STATUS_OK &&
              start == 13u && end == 21u,
          "search norm range hyphen -> logical");
    CHECK(qw_pdf_view_text_normalized_range_to_logical(snap, 0u, 11u, &start,
                                                       &end) == QW_STATUS_OK &&
              start == 0u && end == 12u,
          "search norm range hello world -> logical");
    CHECK(qw_pdf_view_text_logical_range_to_normalized(snap, 13u, 21u, &start,
                                                       &end) == QW_STATUS_OK &&
              start == 12u && end == 18u,
          "search logical hyphen -> norm");
    CHECK(qw_pdf_view_text_logical_range_to_normalized(snap, 15u, 16u, &start,
                                                       &end) == QW_STATUS_OK &&
              start == 14u && end == 14u,
          "search removed hyphen -> empty norm range");
    CHECK(qw_pdf_view_text_logical_range_to_normalized(snap, 26u, 27u, &start,
                                                       &end) == QW_STATUS_OK &&
              start == 23u && end == 23u,
          "search removed ZWSP -> empty norm range");

    /* error paths */
    {
        QwPdfViewTextSelection *selection = (QwPdfViewTextSelection *)&info;
        int found = 1;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_search(snap, "\xFF", 0u, &found, NULL, NULL,
                                      &error) == QW_STATUS_ERR_INVALID_ARGUMENT,
              "search invalid UTF-8");
        CHECK(found == 0, "search invalid UTF-8 clears found");
        CHECK(strcmp(error.code, QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT) == 0,
              "search invalid UTF-8 token");
        CHECK(qw_pdf_view_text_search(NULL, "x", 0u, &found, NULL, NULL,
                                      &error) == QW_STATUS_ERR_INVALID_ARGUMENT,
              "search NULL snapshot");
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_select_normalized(snap, 999u, 999u, &selection,
                                                 &error) == QW_STATUS_OK,
              "norm selection out of range clamps");
        if (selection != NULL && selection != (QwPdfViewTextSelection *)&info) {
            CHECK(qw_pdf_view_text_selection_cluster_count(selection) == 0u,
                  "clamped empty norm selection");
            qw_pdf_view_text_selection_free(selection);
        }
        CHECK(qw_pdf_view_text_cluster_u16_range(snap, 99u, &start, &end) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "cluster out of range");
        CHECK(qw_pdf_view_text_normalized_unit_span(snap, 31u, &start, &end) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "norm unit out of range");
        CHECK(qw_pdf_view_text_normalized_u16_to_byte(snap, 31u, &start) ==
                  QW_STATUS_OK &&
                  start == 31u,
              "norm u16 end -> byte end");
        CHECK(qw_pdf_view_text_normalized_byte_to_u16(snap, 31u, &start) ==
                  QW_STATUS_OK &&
                  start == 31u,
              "norm byte end -> u16 end");
    }

    qw_pdf_view_page_text_snapshot_free(snap);
    qw_pdf_view_release(doc);
}

/* -------------------------------------------------- rotated page + mapping --- */

static void test_rotated(void) {
    QwPdfViewDoc *doc = open_fixture("interaction", "t12_rotated_text.pdf");
    QwPdfViewTextSnapshot *snap;
    QwPdfViewPageInfo page_info;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    size_t bytes = 0u;
    QwPdfViewTextMapping mapping;
    QwPdfViewTextHit hit;
    double x = 0.0;
    double y = 0.0;

    CHECK(doc != NULL, "rotated opens");
    if (doc == NULL) {
        return;
    }
    snap = snapshot_of(doc);
    CHECK(snap != NULL, "rotated snapshot");
    if (snap == NULL) {
        qw_pdf_view_release(doc);
        return;
    }
    qw_pdf_view_text_snapshot_info(snap, &info);
    CHECK(info.line_count == 1u && info.cluster_count == 3u,
          "rotated lines/clusters");
    CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), "ABC") == 0 &&
              bytes == 3u &&
              strcmp(qw_pdf_view_text_normalized_text(snap, &bytes), "abc") ==
                  0,
          "rotated text");
    memset(&page_info, 0, sizeof(page_info));
    page_info.struct_size = sizeof(page_info);
    CHECK(qw_pdf_view_page_info(doc, 0u, &page_info) == QW_STATUS_OK,
          "rotated page info");
    CHECK(page_info.rotation == 90 && page_info.user_unit == 2.0 &&
              near(page_info.crop_box.x0, 10.0, 1e-9) &&
              near(page_info.crop_box.y0, 20.0, 1e-9) &&
              near(page_info.crop_box.x1, 390.0, 1e-9) &&
              near(page_info.crop_box.y1, 280.0, 1e-9) &&
              near(page_info.width, 520.0, 1e-9) &&
              near(page_info.height, 760.0, 1e-9),
          "rotated page geometry");

    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_mapping_init(&page_info, NULL, 1.0, 0, 0,
                                        &mapping, &error) == QW_STATUS_OK,
          "rotated full mapping");
    CHECK(mapping.rotation == 90 && mapping.width == 520 &&
              mapping.height == 760 && near(mapping.display_width, 520.0, 1e-9) &&
              near(mapping.display_height, 760.0, 1e-9),
          "rotated full map fields");
    CHECK(qw_pdf_view_text_mapping_point(
              &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 54.002, 106.0,
              QW_PDF_VIEW_TEXT_SPACE_DISPLAY, &x, &y) == QW_STATUS_OK &&
              near(x, 172.0, 1e-9) && near(y, 88.004, 1e-9),
          "rotated A centre -> display");
    CHECK(qw_pdf_view_text_mapping_point(
              &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 54.002, 106.0,
              QW_PDF_VIEW_TEXT_SPACE_DEVICE, &x, &y) == QW_STATUS_OK &&
              near(x, 172.0, 1e-9) && near(y, 88.004, 1e-9),
          "rotated A centre -> device");
    /* display-space hit at the A centre */
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_hit_test_space(
              snap, &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, 172.0, 88.004,
              &hit, &error) == QW_STATUS_OK &&
              hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER && hit.cluster == 0u &&
              hit.caret_u16 == 1u && hit.caret_after == 1,
          "rotated display hit A");
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_hit_test_space(
              snap, &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, 172.0, 150.0,
              &hit, &error) == QW_STATUS_OK &&
              hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE,
          "rotated display blank miss");

    /* scale 2: device (344, 176) centre back-projects inside A */
    {
        QwPdfViewTextMapping scaled;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_mapping_init(&page_info, NULL, 2.0, 0, 0,
                                            &scaled, &error) == QW_STATUS_OK,
              "rotated scale-2 mapping");
        CHECK(scaled.width == 1040 && scaled.height == 1520,
              "rotated scale-2 extent");
        CHECK(qw_pdf_view_text_mapping_device_center_to_user(
                  &scaled, 344, 176, &x, &y) == QW_STATUS_OK &&
                  near(x, 54.125, 1e-9) && near(y, 106.125, 1e-9),
              "rotated device pixel centre -> user");
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_hit_test_space(
                  snap, &scaled, QW_PDF_VIEW_TEXT_SPACE_DEVICE, 344.0, 176.0,
                  &hit, &error) == QW_STATUS_OK &&
                  hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER &&
                  hit.cluster == 0u,
              "rotated device hit A");
    }

    /* fractional viewport, mirrored: mapping fields and quad round trips */
    {
        QwPdfViewBox viewport;
        QwPdfLayoutQuad quad;
        QwPdfLayoutQuad device;
        QwPdfLayoutQuad back;
        QwPdfViewTextSelection *selection = NULL;
        size_t index;
        int corner;

        viewport.x0 = 50.5;
        viewport.y0 = 60.25;
        viewport.x1 = 300.4;
        viewport.y1 = 400.75;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_mapping_init(&page_info, &viewport, 1.37, 1, 1,
                                            &mapping, &error) == QW_STATUS_OK,
              "rotated fractional mapping");
        CHECK(mapping.width == 343 && mapping.height == 467,
              "rotated fractional extent");
        CHECK(near(mapping.viewport.x0, 50.5, 1e-9) &&
                  near(mapping.viewport.y0, 60.25, 1e-9) &&
                  near(mapping.viewport.x1, 300.4, 1e-9) &&
                  near(mapping.viewport.y1, 400.75, 1e-9),
              "rotated fractional viewport");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 54.002, 106.0,
                  QW_PDF_VIEW_TEXT_SPACE_DEVICE, &x, &y) == QW_STATUS_OK,
              "rotated mirrored user->device");
        CHECK(near(x, (249.9 - (172.0 - 50.5)) * 1.37, 1e-9) &&
                  near(y, (340.5 - (88.004 - 60.25)) * 1.37, 1e-9),
              "rotated mirrored device values");
        CHECK(qw_pdf_view_text_mapping_point(
                  &mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE, x, y,
                  QW_PDF_VIEW_TEXT_SPACE_USER, &x, &y) == QW_STATUS_OK &&
                  near(x, 54.002, 1e-9) && near(y, 106.0, 1e-9),
              "rotated mirrored round trip");

        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_select_logical(snap, 0u, 2u, &selection,
                                              &error) == QW_STATUS_OK,
              "rotated selection");
        if (selection != NULL) {
            for (index = 0u;
                 index < qw_pdf_view_text_selection_quad_count(selection);
                 ++index) {
                CHECK(qw_pdf_view_text_selection_quad(selection, index,
                                                      &quad) == QW_STATUS_OK,
                      "rotated selection quad");
                CHECK(qw_pdf_view_text_mapping_quad(
                          &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, &quad,
                          QW_PDF_VIEW_TEXT_SPACE_DEVICE, &device) ==
                          QW_STATUS_OK,
                      "rotated selection quad -> device");
                CHECK(qw_pdf_view_text_mapping_quad(
                          &mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE, &device,
                          QW_PDF_VIEW_TEXT_SPACE_USER, &back) == QW_STATUS_OK,
                      "rotated selection quad device -> user");
                for (corner = 0; corner < 4; ++corner) {
                    CHECK(near(back.corner[corner].x, quad.corner[corner].x,
                               1e-9) &&
                              near(back.corner[corner].y,
                                   quad.corner[corner].y, 1e-9),
                          "rotated highlight quad back-projection");
                }
            }
            qw_pdf_view_text_selection_free(selection);
        }
        /* drag in display space: left half of A to right half of B */
        {
            double ax = 0.0;
            double ay = 0.0;
            double fx = 0.0;
            double fy = 0.0;
            QwPdfViewTextSelection *drag = NULL;
            CHECK(qw_pdf_view_text_mapping_point(
                      &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 52.0, 106.0,
                      QW_PDF_VIEW_TEXT_SPACE_DISPLAY, &ax, &ay) == QW_STATUS_OK,
                  "rotated drag anchor map");
            CHECK(qw_pdf_view_text_mapping_point(
                      &mapping, QW_PDF_VIEW_TEXT_SPACE_USER, 64.0, 106.0,
                      QW_PDF_VIEW_TEXT_SPACE_DISPLAY, &fx, &fy) == QW_STATUS_OK,
                  "rotated drag focus map");
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_select_points_space(
                      snap, &mapping, QW_PDF_VIEW_TEXT_SPACE_DISPLAY, ax, ay,
                      fx, fy, &drag, &error) == QW_STATUS_OK,
                  "rotated display drag");
            if (drag != NULL) {
                CHECK(qw_pdf_view_text_selection_cluster_count(drag) == 2u,
                      "rotated display drag clusters");
                CHECK(strcmp(qw_pdf_view_text_selection_text(drag, NULL),
                             "AB") == 0,
                      "rotated display drag text");
                qw_pdf_view_text_selection_free(drag);
            }
        }
    }
    expect_search(snap, "rotated search abc", "abc", 0u, 1, 0u, 3u);
    expect_search(snap, "rotated search bc", "bc", 0u, 1, 1u, 3u);
    expect_norm_selection(snap, "rotated norm abc", 0u, 3u, IDS(0u, 1u, 2u),
                          3u, "ABC", 0u, 3u);
    expect_hit(snap, "rotated user A centre", 54.002, 106.0, 0u, 1u, 1, 0);
    expect_hit(snap, "rotated user A/B boundary", 58.004, 106.0, 1u, 1u, 0,
               0);
    expect_hit(snap, "rotated user C centre", 70.34, 106.0, 2u, 3u, 1, 0);
    expect_hit_none(snap, "rotated user blank", 200.0, 200.0);

    /* mapping validation */
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_mapping_init(&page_info, NULL, 0.0, 0, 0,
                                        &mapping, &error) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "mapping rejects zero scale");
    CHECK(strcmp(error.code, QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT) == 0,
          "mapping error token");
    {
        QwPdfViewBox bad;
        bad.x0 = 0.0;
        bad.y0 = 0.0;
        bad.x1 = 0.0;
        bad.y1 = 0.0;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_mapping_init(&page_info, &bad, 1.0, 0, 0,
                                            &mapping, &error) == QW_STATUS_OK,
              "zero-size viewport selects the full page");
        CHECK(mapping.width == 520 && mapping.height == 760,
              "zero-size viewport full extent");
    }
    qw_pdf_view_page_text_snapshot_free(snap);
    qw_pdf_view_release(doc);
}

/* --------------------------------------------- empty/scan and regression --- */

static void test_empty_and_regression(void) {
    QwPdfViewDoc *doc;
    QwPdfViewTextSnapshot *snap;
    QwPdfViewTextSnapshotInfo info;
    QwError error;
    QwPdfViewTextHit hit;
    QwPdfViewTextSelection *selection = NULL;
    size_t bytes = 0u;
    int found = 1;
    size_t start = 0u;
    size_t end = 0u;

    /* blank page: no text, no invented hit/selection */
    doc = open_fixture("semantic", "t08_blank.pdf");
    CHECK(doc != NULL, "blank opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "blank snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 0u && info.line_count == 0u,
                  "blank counts");
            CHECK(qw_pdf_view_text_refinement(snap) ==
                      QW_PDF_VIEW_TEXT_REFINE_NONE,
                  "blank refinement");
            CHECK(qw_pdf_view_text_source_text(snap, &bytes) != NULL &&
                      bytes == 0u &&
                      qw_pdf_view_text_normalized_text(snap, &bytes) != NULL &&
                      bytes == 0u,
                  "blank empty texts");
            expect_hit_none(snap, "blank hit", 10.0, 10.0);
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_select_logical(snap, 0u, 0u, &selection,
                                                  &error) == QW_STATUS_OK &&
                      selection != NULL &&
                      qw_pdf_view_text_selection_cluster_count(selection) ==
                          0u &&
                      strcmp(qw_pdf_view_text_selection_text(selection, NULL),
                             "") == 0,
                  "blank empty selection");
            qw_pdf_view_text_selection_free(selection);
            selection = NULL;
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_search(snap, "x", 0u, &found, NULL, NULL,
                                          &error) == QW_STATUS_OK &&
                      found == 0,
                  "blank search");
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* scan-only page: images, no text clusters */
    doc = open_fixture("semantic", "t08_scan_only.pdf");
    CHECK(doc != NULL, "scan-only opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "scan-only snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 0u &&
                      (info.flags & QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY) != 0u,
                  "scan-only classification");
            expect_hit_none(snap, "scan-only hit", 50.0, 50.0);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* hidden OCR text is searchable and hit-testable (T13 consumes metadata) */
    doc = open_fixture("semantic", "t08_scan_ocr.pdf");
    CHECK(doc != NULL, "scan-ocr opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "scan-ocr snapshot");
        if (snap != NULL) {
            QwPdfLayoutQuad quad;
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "SCANNED 42") == 0 &&
                      bytes == 10u,
                  "scan-ocr source text");
            CHECK(qw_pdf_view_text_cluster_quad(snap, 0u, &quad) ==
                      QW_STATUS_OK,
                  "scan-ocr c0 quad");
            expect_hit(snap, "scan-ocr hidden c0 centre", 43.335, 60.0, 0u,
                       1u, 1, 0);
            expect_search(snap, "scan-ocr search scanned", "scanned", 0u, 1,
                          0u, 7u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* snapshot regression: S03-equivalent page keeps 9 lines / 234 chars */
    doc = open_fixture("semantic", "t08_s03_equiv.pdf");
    CHECK(doc != NULL, "s03-equiv opens");
    if (doc != NULL) {
        QwPdfViewTextLine line;
        char expected[26 * 3 + 1];
        size_t i;
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "s03-equiv snapshot");
        if (snap != NULL) {
            for (i = 0u; i < 26u; ++i) {
                expected[i * 3] = (char)0xE9;
                expected[i * 3 + 1] = (char)0x98;
                expected[i * 3 + 2] = (char)0x85;
            }
            expected[78] = '\0';
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.line_count == 9u && info.cluster_count == 234u &&
                      info.char_count == 234u,
                  "s03-equiv counts");
            CHECK(qw_pdf_view_text_refinement(snap) ==
                      QW_PDF_VIEW_TEXT_REFINE_COMPLEX,
                  "s03-equiv complex refinement");
            CHECK(qw_pdf_view_text_source_utf16_units(snap) == 242u,
                  "s03-equiv source units");
            for (i = 0u; i < 9u; ++i) {
                line = *qw_pdf_view_text_line(snap, i);
                CHECK(strcmp(line.text, expected) == 0,
                      "s03-equiv visual line text unchanged");
            }
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), "") != 0 &&
                      bytes == 710u,
                  "s03-equiv source bytes");
            expect_search(snap, "s03-equiv search", "\xE9\x98\x85", 0u, 1, 0u,
                          1u);
            expect_norm_selection(snap, "s03-equiv norm", 0u, 1u, IDS(0u), 1u,
                                  "\xE9\x98\x85", 0u, 1u);
            expect_hit(snap, "s03-equiv c0 centre", 12.75, 189.85, 0u, 1u, 1,
                       0);
            expect_hit(snap, "s03-equiv c233 centre", 390.75, 20.35, 233u,
                       242u, 1, 0);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* error paths on snapshot ownership and NULL arguments */
    {
        QwPdfViewTextSnapshot *bad = NULL;
        qw_error_clear(&error);
        CHECK(qw_pdf_view_page_text_snapshot(NULL, 0u, 0u, &bad, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "snapshot NULL doc");
        CHECK(bad == NULL, "snapshot failed output NULL");
        qw_pdf_view_page_text_snapshot_free(NULL);
        qw_pdf_view_text_selection_free(NULL);
        CHECK(qw_pdf_view_text_source_utf16_units(NULL) == 0u,
              "NULL source units");
        CHECK(strcmp(qw_pdf_view_text_source_text(NULL, &bytes), "") == 0 &&
                  bytes == 0u,
              "NULL source text");
        CHECK(qw_pdf_view_text_refinement(NULL) == QW_PDF_VIEW_TEXT_REFINE_NONE,
              "NULL refinement");
        CHECK(qw_pdf_view_text_hit_test(NULL, 0.0, 0.0, &hit, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL hit snapshot");
        CHECK(qw_pdf_view_text_normalized_unit_span(NULL, 0u, &start, &end) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "NULL unit span");
    }
}

int main(void) {
    test_s02_equiv();
    test_vertical();
    test_search_fixture();
    test_rotated();
    test_empty_and_regression();
    printf("view text interaction: %d checks, %d failures\n", g_checks,
           g_failures);
    return g_failures == 0 ? 0 : 1;
}
