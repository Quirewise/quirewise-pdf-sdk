/*
 * SDK view reading-order tests.
 *
 * Covers the reading-order snapshot mode on top of the existing interaction
 * contract: ordered copy text and line view, hit-test caret mapping, logical
 * and normalized selection, search, table cells, structure-tree order,
 * MCID-conflict fallback, vertical/RTL order, formula lines and cross-page
 * continuation. The default visual-order snapshot (legacy semantics) is checked
 * to stay unchanged.
 *
 * Fixtures are the self-made minimal PDFs in tests/data/pdf/reading.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/core/core.h"
#include "quirewise/pdf/pdf.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/pdf_view/pdf_view_semantic.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, message)                                               \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) {                                                     \
            g_failures++;                                                  \
            fprintf(stderr, "FAIL(%s:%d): %s\n", __FILE__, __LINE__,       \
                    (message));                                            \
        }                                                                  \
    } while (0)

static const char *SRC_SINGLE_COLUMN_0 =
    "Journal of Reading Order 12\n"
    "Reading Order in Academic Papers\n"
    "Ada Lovelace and Alan Turing\n"
    "Abstract\n"
    "We study reading order for multi-column documents and the way producers paint\n"
    "content. Our method preserves geometry, content order and uncertainty for tagged and\n"
    "untagged pages, and it never invents text for a formula.\n"
    "1 Introduction\n"
    "Reading order determines how a reader traverses a page. It is not the same as the\n"
    "content stream order, which is only the order in which a producer painted the marks on the\n"
    "page, and a paper may need a different order for its columns and footnotes.\n"
    "When a formula has no reliable text mapping at all we must never ever fabri-\n"
    "cate LaTeX from glyph shapes; we keep the geometry intact.\n"
    "The relation x2 + yi = 0 shows scripts.\n"
    "2 Notes\n"
    "\xE2\x80\xA2 First note about reading order.\n"
    "\xE2\x80\xA2 Second note about spans and gaps.\n"
    "References\n"
    "[1] A. Author. Reading Order. 2020.\n"
    "1 This footnote explains the ordering rules.\n"
    "Page 1 of 1";

static const char *SRC_TWO_COLUMN_0 =
    "Two Column Journal 7\n"
    "Columns and Reading Order\n"
    "Grace Hopper and Donald Knuth\n"
    "Abstract. We compare geometric and structural reading order on a two-column page\n"
    "with an untagged producer, and we keep the uncertainty visible on the page.\n"
    "1 Method\n"
    "The left column is read before the\n"
    "right column. Its lines carry the first part\n"
    "of the argument and end on a short last\n"
    "line.\n"
    "A second left paragraph follows with\n"
    "indentation and a short end.\n"
    "2 Results\n"
    "The right column comes after the\n"
    "whole left column. Its heading and\n"
    "paragraphs follow the same rules.\n"
    "A second right paragraph closes the\n"
    "page with a short last line.\n"
    "7";

static const char *SRC_SPANNING_FIGURE_0 =
    "Reading Order with a Spanning Figure\n"
    "Ada Lovelace\n"
    "1 Setup\n"
    "The left top block belongs to the\n"
    "same band as the right top block.\n"
    "2 Data\n"
    "The right top block belongs to the\n"
    "band above the figure.\n"
    "Figure 1: A wide spanning figure that sits between the two column blocks.\n"
    "The left bottom block follows the\n"
    "figure and its caption in reading order.\n"
    "The right bottom block is read after\n"
    "the left bottom block.";

static const char *SRC_FORMULA_TABLE_0 =
    "3 Formulas and Tables\n"
    "The inline relation  appears in the text.\n"
    "E = mc^2\n"
    "Table 1: Example values.\n"
    "Name\n"
    "Value\n"
    "Alpha\n"
    "10\n"
    "Beta\n"
    "20\n"
    "Table 1 lists the values above.";

static const char *SRC_AMBIGUOUS_COLUMNS_0 =
    "The right column is painted first in this\n"
    "ambiguous page.\n"
    "A second right line sits below the first right\n"
    "line.\n"
    "The left column begins here with\n"
    "two normal lines.\n"
    "A second normal left line sits under\n"
    "the first left line.\n"
    "Long left narrow line crosses the central gutter right here";

static const char *SRC_MULTIPAGE_0 =
    "1 Introduction\n"
    "Cross-page paragraphs are common in papers.\n"
    "This paragraph starts on the first page and contin-\n"
    "ues onto the next page where it";

static const char *SRC_MULTIPAGE_1 =
    "finishes on the second page.\n"
    "Another paragraph follows with a normal ending.";

static const char *SRC_RTL_MIXED_0 =
    "Mixed Direction Text\n"
    "abc \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D\n"
    "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D 123\n"
    "\xD8\xB3\xD9\x8E\xD9\x84\xD8\xA7\xD9\x85 \xD8\xA8";

static const char *SRC_VERTICAL_0 =
    "\xE7\xAC\xAC\xE4\xB8\x80\xE5\x88\x97\xE6\x96\x87\xE5\xAD\x97\n"
    "\xE7\xAC\xAC\xE4\xBA\x8C\xE5\x88\x97\n"
    "\xE7\xAC\xAC\xE4\xB8\x80\xE5\x88\x97\xE4\xB8\x89\xE5\x88\x97";

static const char *SRC_TAGGED_STRUCTURE_0 =
    "A Structure-Aware Heading\nFIRST-IN-STRUCTURE\nSECOND-IN-STRUCTURE";

static const char *SRC_TAGGED_CONFLICT_0 =
    "Top geometry line.\nBottom geometry line.";

static const char *SRC_UNTAGGED_WRONG_ORDER_0 =
    "The left column starts the article\n"
    "here. It must be read before the right\n"
    "column even though it was painted\n"
    "later.\n"
    "A second left paragraph follows\n"
    "below the first one.\n"
    "The right column is painted first. It\n"
    "carries the third and fourth paragraphs\n"
    "of the page.\n"
    "The second right paragraph closes\n"
    "the right column.";

static const char *LEGACY_UNTAGGED_WRONG_ORDER =
    "The right column is painted first. ItThe left column starts the article\n"
    "carries the third and fourth paragraphshere. It must be read before the right\n"
    "of the page.column even though it was painted\n"
    "The second right paragraph closes\n"
    "the right column.A second left paragraph follows\n"
    "later.\n"
    "below the first one.";

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    QwError error;
    QwPdfViewDoc *doc = NULL;
    if (dir == NULL || dir[0] == '\0') {
        dir = "view/tests/data/pdf";
    }
    snprintf(path, sizeof(path), "%s/reading/%s", dir, name);
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(path, NULL, &doc, &error) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static QwPdfViewTextSnapshot *make_snapshot(QwPdfViewDoc *doc, size_t page,
                                            unsigned flags) {
    QwError error;
    QwPdfViewTextSnapshot *snap = NULL;
    qw_error_clear(&error);
    if (qw_pdf_view_page_text_snapshot(doc, page, flags, &snap, &error) !=
        QW_STATUS_OK) {
        return NULL;
    }
    return snap;
}

static void expect_source(const QwPdfViewTextSnapshot *snap,
                          const char *expected, const char *label) {
    size_t bytes = 0u;
    const char *text = qw_pdf_view_text_source_text(snap, &bytes);
    CHECK(text != NULL && strcmp(text, expected) == 0, label);
    CHECK(bytes == strlen(expected), label);
}

static void expect_copy(const QwPdfViewTextSnapshot *snap, size_t anchor,
                        size_t focus, const char *expected,
                        const char *label) {
    QwPdfViewTextSelection *sel = NULL;
    QwError error;
    size_t bytes = 0u;
    const char *text;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_select_logical(snap, anchor, focus, &sel, &error) ==
              QW_STATUS_OK &&
              sel != NULL,
          label);
    if (sel == NULL) return;
    text = qw_pdf_view_text_selection_text(sel, &bytes);
    CHECK(text != NULL && strcmp(text, expected) == 0, label);
    CHECK(qw_pdf_view_text_selection_utf16_units(sel) ==
              strlen(expected),
          label);
    qw_pdf_view_text_selection_free(sel);
}

static void expect_line_clusters(const QwPdfViewTextSnapshot *snap,
                                 size_t line, const uint32_t *ids,
                                 size_t count, const char *label) {
    const QwPdfViewTextLine *record = qw_pdf_view_text_line(snap, line);
    size_t i;
    CHECK(record != NULL && record->cluster_count == count, label);
    if (record == NULL) return;
    for (i = 0u; i < count; ++i) {
        CHECK(qw_pdf_view_text_line_cluster(snap, line, i) == ids[i], label);
    }
}

/* Search `query`, require a hit, return the normalized selection range. */
static int search_range(const QwPdfViewTextSnapshot *snap, const char *query,
                        size_t *out_start, size_t *out_end,
                        const char *label) {
    int found = 0;
    size_t start = 0u, end = 0u;
    QwError error;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_search(snap, query, 0u, &found, &start, &end,
                                  &error) == QW_STATUS_OK,
          label);
    CHECK(found == 1, label);
    *out_start = start;
    *out_end = end;
    return found;
}

/* Selects the normalized range of `query` and checks the copied text. */
static QwPdfViewTextSelection *search_and_select(
    const QwPdfViewTextSnapshot *snap, const char *query,
    const char *expected_text, size_t *out_start, size_t *out_end,
    const char *label) {
    QwPdfViewTextSelection *sel = NULL;
    QwError error;
    size_t start = 0u, end = 0u;
    size_t bytes = 0u;
    const char *text;
    if (!search_range(snap, query, &start, &end, label)) return NULL;
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_select_normalized(snap, start, end, &sel, &error) ==
              QW_STATUS_OK &&
              sel != NULL,
          label);
    if (sel == NULL) return NULL;
    text = qw_pdf_view_text_selection_text(sel, &bytes);
    CHECK(text != NULL && strcmp(text, expected_text) == 0, label);
    if (out_start != NULL) *out_start = qw_pdf_view_text_selection_start_u16(sel);
    if (out_end != NULL) *out_end = qw_pdf_view_text_selection_end_u16(sel);
    return sel;
}

/* Clicks the centre of a cluster's selection quad and checks the hit maps to
 * the ordered caret/line. `caret` is checked against the ordered cluster
 * range depending on the caret side. */
static void expect_center_hit(const QwPdfViewTextSnapshot *snap,
                              uint32_t cluster, const char *label) {
    QwPdfLayoutQuad quad;
    QwPdfViewTextHit hit;
    QwError error;
    double cx, cy;
    size_t start = 0u, end = 0u;
    CHECK(qw_pdf_view_text_cluster_quad(snap, cluster, &quad) ==
              QW_STATUS_OK,
          label);
    CHECK(qw_pdf_view_text_cluster_u16_range(snap, cluster, &start, &end) ==
              QW_STATUS_OK,
          label);
    cx = 0.25 * (quad.corner[0].x + quad.corner[1].x + quad.corner[2].x +
                 quad.corner[3].x);
    cy = 0.25 * (quad.corner[0].y + quad.corner[1].y + quad.corner[2].y +
                 quad.corner[3].y);
    qw_error_clear(&error);
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    CHECK(qw_pdf_view_text_hit_test(snap, cx, cy, &hit, &error) ==
              QW_STATUS_OK,
          label);
    CHECK(hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER && hit.cluster == cluster,
          label);
    CHECK(hit.caret_u16 == (hit.caret_after ? end : start), label);
    CHECK(hit.caret_u16 == start || hit.caret_u16 == end, label);
}

static void test_contract(void) {
    QwPdfViewDoc *doc = open_fixture("t14_untagged_wrong_order.pdf");
    QwPdfViewTextSnapshot *snap = NULL;
    QwError error;
    QwPdfViewTextSnapshotInfo info;

    CHECK(doc != NULL, "contract fixture opens");
    if (doc == NULL) return;

    CHECK(qw_pdf_view_text_reading_order_mode(NULL) == 0,
          "mode NULL snapshot");
    CHECK(qw_pdf_view_text_reading_order_flags(NULL) == 0u,
          "flags NULL snapshot");
    qw_pdf_view_page_text_snapshot_free(NULL);

    snap = make_snapshot(doc, 0u, 0u);
    CHECK(snap != NULL, "default snapshot builds");
    if (snap != NULL) {
        memset(&info, 0, sizeof(info));
        info.struct_size = sizeof(info);
        CHECK(qw_pdf_view_text_snapshot_info(snap, &info) == QW_STATUS_OK,
              "default info");
        CHECK(qw_pdf_view_text_reading_order_mode(snap) == 0,
              "default mode 0");
        CHECK(qw_pdf_view_text_reading_order_flags(snap) == 0u,
              "default order flags 0");
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    snap = make_snapshot(doc, 0u,
                         QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(snap != NULL, "ordered snapshot builds");
    if (snap != NULL) {
        CHECK(qw_pdf_view_text_reading_order_mode(snap) == 1,
              "ordered mode 1");
        CHECK(qw_pdf_view_text_reading_order_flags(snap) != 0u,
              "ordered flags non-zero");
        CHECK((qw_pdf_view_text_reading_order_flags(snap) &
               QW_PDF_READING_ORDER_FLAG_REORDERED) != 0u,
              "ordered flags report reordering");
        qw_pdf_view_page_text_snapshot_free(snap);
    }

    /* The skip-glyph flag combines with the reading-order flag. */
    snap = make_snapshot(doc, 0u,
                         QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER |
                             (unsigned)QW_PDF_TEXT_SKIP_GLYPH_IMAGES);
    CHECK(snap != NULL && qw_pdf_view_text_reading_order_mode(snap) == 1,
          "ordered + skip glyph images");
    qw_pdf_view_page_text_snapshot_free(snap);

    /* Unknown-flag rejection is preserved (bit 1 is unknown). */
    qw_error_clear(&error);
    snap = (QwPdfViewTextSnapshot *)(uintptr_t)1;
    CHECK(qw_pdf_view_page_text_snapshot(doc, 0u, 2u, &snap, &error) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT &&
              snap == NULL,
          "unknown snapshot flag still rejected");
    qw_error_clear(&error);
    CHECK(qw_pdf_view_page_text_snapshot(
              doc, 9u, QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER, &snap,
              &error) == QW_STATUS_ERR_INVALID_ARGUMENT &&
              snap == NULL,
          "ordered snapshot rejects out-of-range page");
    qw_pdf_view_release(doc);
}

static void test_untagged_wrong_order(void) {
    QwPdfViewDoc *doc = open_fixture("t14_untagged_wrong_order.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel;
    size_t bytes = 0u;
    const char *text;
    const QwPdfViewTextSelection *full;
    QwPdfViewTextSelection *full_sel = NULL;
    QwError error;

    CHECK(doc != NULL, "untagged fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "untagged snapshots");
    if (legacy != NULL && ordered != NULL) {
        expect_source(legacy, LEGACY_UNTAGGED_WRONG_ORDER,
                      "untagged legacy paint/visual order unchanged");
        expect_source(ordered, SRC_UNTAGGED_WRONG_ORDER_0,
                      "untagged ordered copy text (left column first)");
        CHECK(strcmp(qw_pdf_view_text_source_text(legacy, &bytes),
                     qw_pdf_view_text_source_text(ordered, &bytes)) != 0,
              "ordered source differs from legacy");

        /* Search hits and selection copy the ordered left column first. */
        sel = search_and_select(ordered, "The left column starts",
                                "The left column starts", NULL, NULL,
                                "untagged left search");
        CHECK(sel != NULL && qw_pdf_view_text_selection_start_u16(sel) == 0u,
              "untagged left search at reading-order start");
        qw_pdf_view_text_selection_free(sel);

        sel = search_and_select(ordered, "painted first", "painted first",
                                NULL, NULL, "untagged right search");
        if (sel != NULL) {
            const uint32_t first =
                qw_pdf_view_text_selection_cluster(sel, 0u);
            CHECK(qw_pdf_view_text_selection_start_u16(sel) == 188u &&
                      first == 20u,
                  "untagged right search maps to ordered caret 188");
            expect_center_hit(ordered, first, "untagged right center hit");
            {
                QwPdfViewTextHit hit;
                double cx, cy;
                QwPdfLayoutQuad quad;
                CHECK(qw_pdf_view_text_cluster_quad(ordered, first, &quad) ==
                          QW_STATUS_OK,
                      "untagged hit quad");
                cx = 0.25 * (quad.corner[0].x + quad.corner[1].x +
                             quad.corner[2].x + quad.corner[3].x);
                cy = 0.25 * (quad.corner[0].y + quad.corner[1].y +
                             quad.corner[2].y + quad.corner[3].y);
                qw_error_clear(&error);
                memset(&hit, 0, sizeof(hit));
                hit.struct_size = sizeof(hit);
                CHECK(qw_pdf_view_text_hit_test(ordered, cx, cy, &hit,
                                                &error) == QW_STATUS_OK &&
                          hit.cluster == 20u && hit.line == 6u &&
                          hit.caret_u16 == 189u,
                      "untagged hit maps to reading-order line/caret");
            }
            qw_pdf_view_text_selection_free(sel);
        }

        /* Left column copy range [0, 168) excludes the newline before the
         * right column. */
        expect_copy(ordered, 0u, 168u,
                    "The left column starts the article\n"
                    "here. It must be read before the right\n"
                    "column even though it was painted\n"
                    "later.\n"
                    "A second left paragraph follows\n"
                    "below the first one.",
                    "untagged left column copy");
        qw_error_clear(&error);
        CHECK(qw_pdf_view_text_select_logical(ordered, 0u,
                                              qw_pdf_view_text_source_utf16_units(
                                                  ordered),
                                              &full_sel, &error) ==
                  QW_STATUS_OK,
              "untagged full selection");
        full = full_sel;
        if (full != NULL) {
            text = qw_pdf_view_text_selection_text(full, &bytes);
            CHECK(text != NULL && strcmp(text, SRC_UNTAGGED_WRONG_ORDER_0) ==
                                      0,
                  "untagged full selection copy");
            CHECK(qw_pdf_view_text_selection_cluster_count(full) == 300u,
                  "untagged full selection clusters");
            CHECK(qw_pdf_view_text_selection_cluster(full, 0u) == 138u &&
                      qw_pdf_view_text_selection_cluster(full, 299u) == 137u,
                  "untagged full selection cluster order");
            qw_pdf_view_text_selection_free(full_sel);
        }
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_two_column_copy_search_hit(void) {
    QwPdfViewDoc *doc = open_fixture("t14_two_column.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel;
    QwPdfViewTextHit hit;
    QwPdfLayoutQuad quad;
    QwError error;
    size_t start = 0u, end = 0u;
    double cx, cy;
    uint32_t first;

    CHECK(doc != NULL, "two-column fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "two-column snapshots");
    if (legacy != NULL && ordered != NULL) {
        expect_source(ordered, SRC_TWO_COLUMN_0,
                      "two-column ordered copy text");
        CHECK(strcmp(qw_pdf_view_text_source_text(legacy, NULL),
                     SRC_TWO_COLUMN_0) != 0,
              "two-column legacy visual order differs");
        CHECK(qw_pdf_view_text_reading_order_mode(legacy) == 0 &&
                  qw_pdf_view_text_reading_order_flags(legacy) == 0u,
              "two-column legacy mode/flags");

        /* Left column [234, 434), right column [435, 612) in reading order. */
        expect_copy(ordered, 234u, 434u,
                    "1 Method\n"
                    "The left column is read before the\n"
                    "right column. Its lines carry the first part\n"
                    "of the argument and end on a short last\n"
                    "line.\n"
                    "A second left paragraph follows with\n"
                    "indentation and a short end.",
                    "two-column left column copy");

        /* Search for the right column heading: hit and copy in order. */
        sel = search_and_select(ordered, "2 Results", "2 Results", &start,
                                &end, "two-column right heading search");
        CHECK(start == 435u && end == 444u, "two-column 2 Results offsets");
        if (sel != NULL) {
            first = qw_pdf_view_text_selection_cluster(sel, 0u);
            CHECK(first == 423u, "two-column 2 Results cluster");
            qw_pdf_view_text_selection_free(sel);
            CHECK(qw_pdf_view_text_cluster_quad(ordered, first, &quad) ==
                      QW_STATUS_OK,
                  "two-column 2 Results quad");
            cx = 0.25 * (quad.corner[0].x + quad.corner[1].x +
                         quad.corner[2].x + quad.corner[3].x);
            cy = 0.25 * (quad.corner[0].y + quad.corner[1].y +
                         quad.corner[2].y + quad.corner[3].y);
            qw_error_clear(&error);
            memset(&hit, 0, sizeof(hit));
            hit.struct_size = sizeof(hit);
            CHECK(qw_pdf_view_text_hit_test(ordered, cx, cy, &hit, &error) ==
                          QW_STATUS_OK &&
                      hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER &&
                      hit.cluster == first && hit.line == 12u &&
                      hit.caret_u16 == 436u,
                  "two-column right heading hit maps after left column");
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_select_logical(ordered, 435u, 444u, &sel,
                                                  &error) == QW_STATUS_OK,
                  "two-column select 2 Results");
            if (sel != NULL) {
                size_t bytes = 0u;
                CHECK(strcmp(qw_pdf_view_text_selection_text(sel, &bytes),
                             "2 Results") == 0,
                      "two-column copied heading text");
                qw_pdf_view_text_selection_free(sel);
            }
        }

        /* Copy the whole right column across its paragraphs. */
        expect_copy(ordered, 435u, 612u,
                    "2 Results\n"
                    "The right column comes after the\n"
                    "whole left column. Its heading and\n"
                    "paragraphs follow the same rules.\n"
                    "A second right paragraph closes the\n"
                    "page with a short last line.",
                    "two-column right column copy");
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_spanning_figure(void) {
    QwPdfViewDoc *doc = open_fixture("t14_spanning_figure.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    size_t start = 0u, end = 0u;

    CHECK(doc != NULL, "spanning figure fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "spanning figure snapshots");
    if (legacy != NULL && ordered != NULL) {
        const char *src = qw_pdf_view_text_source_text(ordered, NULL);
        expect_source(ordered, SRC_SPANNING_FIGURE_0,
                      "spanning figure ordered copy text");
        CHECK(strcmp(qw_pdf_view_text_source_text(legacy, NULL),
                     SRC_SPANNING_FIGURE_0) != 0,
              "spanning figure legacy differs");
        /* Title < author < top band < caption < bottom band. */
        CHECK(strstr(src, "Reading Order with a Spanning Figure") <
                  strstr(src, "Ada Lovelace"),
              "spanning figure title before author");
        CHECK(strstr(src, "Ada Lovelace") < strstr(src, "1 Setup"),
              "spanning figure author before columns");
        CHECK(strstr(src, "2 Data") < strstr(src, "Figure 1:"),
              "spanning figure top band before caption");
        CHECK(strstr(src, "Figure 1:") <
                  strstr(src, "The left bottom block follows"),
              "spanning figure caption before bottom band");
        CHECK(strstr(src, "The left bottom block follows") <
                  strstr(src, "The right bottom block is read after"),
              "spanning figure bottom left before right");
        CHECK(search_range(ordered, "2 Data", &start, &end,
                           "spanning figure 2 Data search") &&
                  start == 126u,
              "spanning figure 2 Data ordered offset");
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_vertical(void) {
    QwPdfViewDoc *doc = open_fixture("t14_vertical.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel;
    static const uint32_t line0[] = {8u, 9u, 10u, 11u, 12u};
    static const uint32_t line1[] = {5u, 6u, 7u};
    static const uint32_t line2[] = {0u, 1u, 2u, 3u, 4u};

    CHECK(doc != NULL, "vertical fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "vertical snapshots");
    if (legacy != NULL && ordered != NULL) {
        expect_source(ordered, SRC_VERTICAL_0,
                      "vertical right-to-left column copy");
        expect_source(legacy,
                      "\xE7\xAC\xAC\xE4\xB8\x80\xE5\x88\x97\xE4\xB8\x89\xE5\x88\x97\n"
                      "\xE7\xAC\xAC\xE4\xBA\x8C\xE5\x88\x97\n"
                      "\xE7\xAC\xAC\xE4\xB8\x80\xE5\x88\x97\xE6\x96\x87\xE5\xAD\x97",
                      "vertical legacy paint order unchanged");
        CHECK(qw_pdf_view_text_line_count(ordered) == 3u &&
                  qw_pdf_view_text_line_count(legacy) == 3u,
              "vertical line counts");
        expect_line_clusters(ordered, 0u, line0, 5u,
                             "vertical rightmost column first");
        expect_line_clusters(ordered, 1u, line1, 3u,
                             "vertical middle column second");
        expect_line_clusters(ordered, 2u, line2, 5u,
                             "vertical left column last");
        sel = search_and_select(ordered, "\xE7\xAC\xAC\xE4\xBA\x8C\xE5\x88\x97",
                                "\xE7\xAC\xAC\xE4\xBA\x8C\xE5\x88\x97", NULL,
                                NULL, "vertical middle column search");
        if (sel != NULL) {
            CHECK(qw_pdf_view_text_selection_start_u16(sel) == 6u &&
                      qw_pdf_view_text_selection_cluster(sel, 0u) == 5u,
                  "vertical search maps to ordered offsets");
            qw_pdf_view_text_selection_free(sel);
        }
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_rtl_mixed(void) {
    QwPdfViewDoc *doc = open_fixture("t14_rtl_mixed.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel;
    size_t start = 0u, end = 0u;

    CHECK(doc != NULL, "rtl fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "rtl snapshots");
    if (legacy != NULL && ordered != NULL) {
        expect_source(ordered, SRC_RTL_MIXED_0,
                      "rtl mixed ordered logical copy");
        expect_source(legacy,
                      "\xD8\xB3\xD9\x8E\xD9\x84\xD8\xA7\xD9\x85 \xD8\xA8\n"
                      "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D 123\n"
                      "abc \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D\n"
                      "Mixed Direction Text",
                      "rtl legacy paint order unchanged");
        sel = search_and_select(ordered,
                                "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D",
                                "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", &start,
                                &end, "rtl hebrew search");
        if (sel != NULL) {
            static const uint32_t expected_ids[] = {20u, 19u, 18u, 17u};
            size_t i;
            CHECK(start == 25u && end == 29u, "rtl hebrew ordered offset");
            CHECK(qw_pdf_view_text_selection_cluster_count(sel) == 4u,
                  "rtl hebrew search clusters");
            for (i = 0u; i < 4u; ++i) {
                CHECK(qw_pdf_view_text_selection_cluster(sel, i) ==
                          expected_ids[i],
                      "rtl hebrew logical cluster order");
            }
            qw_pdf_view_text_selection_free(sel);
            expect_center_hit(ordered, 20u, "rtl hebrew center hit");
        }
        sel = search_and_select(ordered,
                                "\xD8\xB3\xD9\x8E\xD9\x84\xD8\xA7\xD9\x85",
                                "\xD8\xB3\xD9\x8E\xD9\x84\xD8\xA7\xD9\x85",
                                &start, &end, "rtl arabic search");
        if (sel != NULL) {
            CHECK(start == 39u && end == 44u,
                  "rtl arabic ordered offset");
            qw_pdf_view_text_selection_free(sel);
        }
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_formula_table(void) {
    QwPdfViewDoc *doc = open_fixture("t14_formula_table.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel = NULL;
    QwPdfViewTextSnapshotInfo info;
    size_t start = 0u, end = 0u;

    CHECK(doc != NULL, "formula table fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "formula table snapshots");
    if (legacy != NULL && ordered != NULL) {
        const char *src = qw_pdf_view_text_source_text(ordered, NULL);
        memset(&info, 0, sizeof(info));
        info.struct_size = sizeof(info);
        qw_pdf_view_text_snapshot_info(ordered, &info);
        CHECK(info.line_count == 12u, "formula table ordered line count");
        CHECK(qw_pdf_view_text_line_count(legacy) != 12u,
              "formula table legacy line count differs (visual grouping)");
        expect_source(ordered, SRC_FORMULA_TABLE_0,
                      "formula table ordered copy text");
        CHECK(strstr(src, "\n\nE = mc^2") == NULL &&
                  strstr(src, "\nE = mc^2\n") != NULL,
              "geometry-only formula contributes no blank line");
        CHECK(strstr(src, "expression") == NULL,
              "formula text is never fabricated");
        /* The display formula ActualText is copied exactly once. */
        CHECK(strstr(src, "E = mc^2") != NULL &&
                  strstr(strstr(src, "E = mc^2") + 1, "E = mc^2") == NULL,
              "formula table actualtext appears once");
        sel = search_and_select(ordered, "E = mc^2", "E = mc^2", &start, &end,
                                "formula actualtext search");
        if (sel != NULL) {
            QwPdfViewTextHit hit;
            QwPdfLayoutQuad quad;
            QwError error;
            double cx, cy;
            CHECK(start == 64u && end == 72u,
                  "formula actualtext ordered offset");
            CHECK(qw_pdf_view_text_selection_cluster_count(sel) == 1u &&
                      qw_pdf_view_text_selection_cluster(sel, 0u) == 70u,
                  "formula actualtext cluster");
            CHECK(qw_pdf_view_text_cluster_quad(ordered, 70u, &quad) ==
                      QW_STATUS_OK,
                  "formula actualtext quad");
            cx = 0.25 * (quad.corner[0].x + quad.corner[1].x +
                         quad.corner[2].x + quad.corner[3].x);
            cy = 0.25 * (quad.corner[0].y + quad.corner[1].y +
                         quad.corner[2].y + quad.corner[3].y);
            qw_error_clear(&error);
            memset(&hit, 0, sizeof(hit));
            hit.struct_size = sizeof(hit);
            CHECK(qw_pdf_view_text_hit_test(ordered, cx, cy, &hit, &error) ==
                          QW_STATUS_OK &&
                      hit.cluster == 70u && hit.line == 3u &&
                      hit.caret_u16 == 72u,
                  "formula actualtext hit maps to ordered line 3");
            qw_pdf_view_text_selection_free(sel);
        }
        /* Table cells are separate reading-order lines; the geometry-only
         * formula line (line 2) is empty. */
        CHECK(strcmp(qw_pdf_view_text_line(ordered, 2u)->text, "") == 0 &&
                  strcmp(qw_pdf_view_text_line(ordered, 5u)->text, "Name") ==
                      0 &&
                  strcmp(qw_pdf_view_text_line(ordered, 6u)->text, "Value") ==
                      0 &&
                  strcmp(qw_pdf_view_text_line(ordered, 7u)->text, "Alpha") ==
                      0 &&
                  strcmp(qw_pdf_view_text_line(ordered, 8u)->text, "10") == 0,
              "formula table ordered cell lines");
        {
            QwError error;
            qw_error_clear(&error);
            CHECK(qw_pdf_view_text_select_logical(ordered, 0u, 12u, &sel,
                                                  &error) == QW_STATUS_OK,
                  "formula table select prologue");
        }
        if (sel != NULL) {
            size_t bytes = 0u;
            /* "3 Formulas and Tables" is 21 UTF-16 units; selecting [0,12)
             * yields the first 12 characters. */
            CHECK(strcmp(qw_pdf_view_text_selection_text(sel, &bytes),
                         "3 Formulas a") == 0,
                  "formula table prologue selection");
            qw_pdf_view_text_selection_free(sel);
        }
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_tagged_structure_and_conflict(void) {
    QwPdfViewDoc *doc = open_fixture("t14_tagged_structure.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    QwPdfViewTextSelection *sel;
    size_t start = 0u, end = 0u;
    uint32_t flags;

    CHECK(doc != NULL, "tagged structure fixture opens");
    if (doc != NULL) {
        legacy = make_snapshot(doc, 0u, 0u);
        ordered = make_snapshot(doc, 0u,
                                QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
        CHECK(legacy != NULL && ordered != NULL, "tagged structure snapshots");
        if (legacy != NULL && ordered != NULL) {
            expect_source(ordered, SRC_TAGGED_STRUCTURE_0,
                          "tagged structure ordered copy");
            expect_source(legacy,
                          "SECOND-IN-STRUCTURE\nFIRST-IN-STRUCTURE\n"
                          "A Structure-Aware Heading",
                          "tagged structure legacy paint order unchanged");
            flags = qw_pdf_view_text_reading_order_flags(ordered);
            CHECK((flags & QW_PDF_READING_ORDER_FLAG_STRUCTURE_VERIFIED) != 0u &&
                      (flags & QW_PDF_READING_ORDER_FLAG_REORDERED) != 0u &&
                      (flags & QW_PDF_READING_ORDER_FLAG_UNTAGGED) == 0u,
                  "tagged structure flags");
            sel = search_and_select(ordered, "FIRST-IN-STRUCTURE",
                                    "FIRST-IN-STRUCTURE", &start, &end,
                                    "tagged structure FIRST search");
            if (sel != NULL) {
                CHECK(start == 26u && end == 44u,
                      "tagged structure FIRST ordered offset");
                CHECK(qw_pdf_view_text_selection_cluster(sel, 0u) == 19u &&
                          qw_pdf_view_text_selection_cluster(sel, 17u) == 36u,
                      "tagged structure FIRST clusters");
                qw_pdf_view_text_selection_free(sel);
            }
        }
        qw_pdf_view_page_text_snapshot_free(legacy);
        qw_pdf_view_page_text_snapshot_free(ordered);
        qw_pdf_view_release(doc);
    }

    doc = open_fixture("t14_tagged_conflict.pdf");
    CHECK(doc != NULL, "tagged conflict fixture opens");
    if (doc != NULL) {
        ordered = make_snapshot(doc, 0u,
                                QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
        CHECK(ordered != NULL, "tagged conflict snapshot");
        if (ordered != NULL) {
            expect_source(ordered, SRC_TAGGED_CONFLICT_0,
                          "tagged conflict geometric fallback copy");
            flags = qw_pdf_view_text_reading_order_flags(ordered);
            CHECK((flags & QW_PDF_READING_ORDER_FLAG_STRUCTURE_CONFLICT) != 0u &&
                      (flags & QW_PDF_READING_ORDER_FLAG_GEOMETRY_FALLBACK) !=
                          0u &&
                      (flags & QW_PDF_READING_ORDER_FLAG_ORDER_UNCERTAIN) != 0u,
                  "tagged conflict uncertainty flags");
            CHECK(qw_pdf_view_text_line_count(ordered) == 2u,
                  "tagged conflict ordered lines");
            qw_pdf_view_page_text_snapshot_free(ordered);
        }
        qw_pdf_view_release(doc);
    }
}

static void test_ambiguous_columns(void) {
    QwPdfViewDoc *doc = open_fixture("t14_ambiguous_columns.pdf");
    QwPdfViewTextSnapshot *ordered = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    uint32_t flags;
    size_t start = 0u, end = 0u;

    CHECK(doc != NULL, "ambiguous fixture opens");
    if (doc == NULL) return;
    legacy = make_snapshot(doc, 0u, 0u);
    ordered = make_snapshot(doc, 0u,
                            QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
    CHECK(legacy != NULL && ordered != NULL, "ambiguous snapshots");
    if (legacy != NULL && ordered != NULL) {
        expect_source(ordered, SRC_AMBIGUOUS_COLUMNS_0,
                      "ambiguous paint order preserved as ordered copy");
        CHECK(strcmp(qw_pdf_view_text_source_text(legacy, NULL),
                     SRC_AMBIGUOUS_COLUMNS_0) != 0,
              "ambiguous ordered differs from visual-line legacy");
        flags = qw_pdf_view_text_reading_order_flags(ordered);
        CHECK((flags & QW_PDF_READING_ORDER_FLAG_AMBIGUOUS_COLUMNS) != 0u &&
                  (flags & QW_PDF_READING_ORDER_FLAG_ORDER_UNCERTAIN) != 0u &&
                  (flags & QW_PDF_READING_ORDER_FLAG_UNTAGGED) != 0u &&
                  (flags & QW_PDF_READING_ORDER_FLAG_REORDERED) == 0u,
              "ambiguous uncertainty flags");
        CHECK(search_range(ordered, "right column", &start, &end,
                           "ambiguous right search") &&
                  start == 4u && end == 16u,
              "ambiguous right paint-first offset");
        CHECK(search_range(ordered, "left column", &start, &end,
                           "ambiguous left search") &&
                  start == 115u && end == 126u,
              "ambiguous left paint-later offset");
    }
    qw_pdf_view_page_text_snapshot_free(legacy);
    qw_pdf_view_page_text_snapshot_free(ordered);
    qw_pdf_view_release(doc);
}

static void test_multipage_and_single_column(void) {
    QwPdfViewDoc *doc = open_fixture("t14_multipage.pdf");
    QwPdfViewTextSnapshot *p0 = NULL;
    QwPdfViewTextSnapshot *p1 = NULL;
    QwPdfViewTextSnapshot *legacy = NULL;
    size_t start = 0u, end = 0u;

    CHECK(doc != NULL, "multipage fixture opens");
    if (doc != NULL) {
        p0 = make_snapshot(doc, 0u,
                           QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
        p1 = make_snapshot(doc, 1u,
                           QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
        legacy = make_snapshot(doc, 0u, 0u);
        CHECK(p0 != NULL && p1 != NULL && legacy != NULL,
              "multipage snapshots");
        if (p0 != NULL && p1 != NULL && legacy != NULL) {
            expect_source(p0, SRC_MULTIPAGE_0,
                          "multipage page 0 ordered copy");
            expect_source(p1, SRC_MULTIPAGE_1,
                          "multipage page 1 ordered copy");
            CHECK((qw_pdf_view_text_reading_order_flags(p0) &
                   QW_PDF_READING_ORDER_FLAG_PAGE_CONTINUATION) != 0u &&
                      (qw_pdf_view_text_reading_order_flags(p1) &
                       QW_PDF_READING_ORDER_FLAG_PAGE_CONTINUATION) != 0u,
                  "multipage continuation flags both pages");
            CHECK(strcmp(qw_pdf_view_text_source_text(p0, NULL),
                         qw_pdf_view_text_source_text(legacy, NULL)) == 0,
                  "multipage single-column legacy order unchanged");
            {
                QwPdfViewTextSelection *sel = search_and_select(
                    p0, "next page where", "next page where", &start, &end,
                    "multipage p0 search");
                CHECK(sel != NULL && start == 124u,
                      "multipage page 0 ordered search offset");
                qw_pdf_view_text_selection_free(sel);
            }
            {
                QwPdfViewTextSelection *sel = search_and_select(
                    p1, "normal ending", "normal ending", &start, &end,
                    "multipage p1 search");
                CHECK(sel != NULL && start == 62u,
                      "multipage page 1 ordered search offset");
                qw_pdf_view_text_selection_free(sel);
            }
        }
        qw_pdf_view_page_text_snapshot_free(p0);
        qw_pdf_view_page_text_snapshot_free(p1);
        qw_pdf_view_page_text_snapshot_free(legacy);
        qw_pdf_view_release(doc);
    }

    doc = open_fixture("t14_single_column.pdf");
    CHECK(doc != NULL, "single column fixture opens");
    if (doc != NULL) {
        QwPdfViewTextSnapshot *ordered =
            make_snapshot(doc, 0u,
                          QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER);
        QwPdfViewTextSnapshot *legacy_snap = make_snapshot(doc, 0u, 0u);
        CHECK(ordered != NULL && legacy_snap != NULL,
              "single column snapshots");
        if (ordered != NULL && legacy_snap != NULL) {
            QwPdfViewTextSnapshotInfo info;
            expect_source(ordered, SRC_SINGLE_COLUMN_0,
                          "single column ordered copy");
            CHECK(strcmp(qw_pdf_view_text_source_text(ordered, NULL),
                         qw_pdf_view_text_source_text(legacy_snap, NULL)) == 0,
                  "single column legacy copy unchanged");
            memset(&info, 0, sizeof(info));
            info.struct_size = sizeof(info);
            qw_pdf_view_text_snapshot_info(ordered, &info);
            CHECK(info.line_count == 21u && info.cluster_count == 920u,
                  "single column ordered line/cluster counts");
            {
                QwPdfViewTextSelection *sel = search_and_select(
                    ordered, "1 This footnote explains",
                    "1 This footnote explains", &start, &end,
                    "single column footnote search");
                CHECK(sel != NULL && start == 884u,
                      "single column footnote ordered offset");
                qw_pdf_view_text_selection_free(sel);
            }
            {
                QwPdfViewTextSelection *sel = search_and_select(
                    ordered, "Page 1 of 1", "Page 1 of 1", &start, &end,
                    "single column footer search");
                CHECK(sel != NULL && start == 929u,
                      "single column footer ordered offset");
                qw_pdf_view_text_selection_free(sel);
            }
            {
                QwPdfViewTextSelection *sel = search_and_select(
                    ordered, "never ever fabricate",
                    "never ever fabri-\ncate", &start, &end,
                    "single column hyphen search");
                CHECK(sel != NULL && start == 642u && end == 664u,
                      "single column hyphenate search spans lines");
                qw_pdf_view_text_selection_free(sel);
            }
        }
        qw_pdf_view_page_text_snapshot_free(ordered);
        qw_pdf_view_page_text_snapshot_free(legacy_snap);
        qw_pdf_view_release(doc);
    }
}

int main(void) {
    test_contract();
    test_untagged_wrong_order();
    test_two_column_copy_search_hit();
    test_spanning_figure();
    test_vertical();
    test_rtl_mixed();
    test_formula_table();
    test_tagged_structure_and_conflict();
    test_ambiguous_columns();
    test_multipage_and_single_column();
    printf("pdf_view_reading_order_test: %d checks, %d failures\n", g_checks,
           g_failures);
    return g_failures == 0 ? 0 : 1;
}
