/*
 * qwv ABI 3 native feature tests: document open, text snapshot, clusters,
 * UTF-8/UTF-16 mapping, hit/selection/search, coordinate mapping, reading
 * order, page analysis, font policy/diagnostics and real image inventory.
 * Includes only the public shared-library header and links the DLL/SO.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "quirewise/qwv.h"

static int failures;
static int checks;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "qwv_text_test: %s\n", message);
    }
}

static int qwv_near(double a, double b, double tolerance) {
    return fabs(a - b) <= tolerance;
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static const char *raster_data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : data_dir();
}

static void fixture_path(char *out, size_t capacity, const char *root,
                         const char *group, const char *name) {
    if (group != NULL && group[0] != '\0')
        snprintf(out, capacity, "%s/%s/%s", root, group, name);
    else
        snprintf(out, capacity, "%s/%s", root, name);
}

static void *open_fixture(const char *root, const char *group,
                          const char *name) {
    char path[1024];
    QwvOpenOptions options;
    void *doc = NULL;
    fixture_path(path, sizeof(path), root, group, name);
    qwv_open_options_init(&options);
    check(qwv_open_document(path, &options, &doc) == 0 && doc != NULL,
          "fixture opens");
    return doc;
}

static QwvTextSnapshot *snapshot_of(void *doc, size_t page, uint32_t flags) {
    QwvTextSnapshot *snapshot = NULL;
    check(qwv_text_snapshot_open(doc, page, flags, &snapshot) == 0 &&
              snapshot != NULL,
          "snapshot opens");
    return snapshot;
}

static void init_text_info(QwvTextInfo *info) {
    memset(info, 0, sizeof(*info));
    info->struct_size = sizeof(*info);
    info->abi_version = QWV_ABI_VERSION;
}

static void init_page_info(QwvPageInfo *info) {
    memset(info, 0, sizeof(*info));
    info->struct_size = sizeof(*info);
    info->abi_version = QWV_ABI_VERSION;
}

static void init_mapping(QwvTextMapping *mapping) {
    memset(mapping, 0, sizeof(*mapping));
    mapping->struct_size = sizeof(*mapping);
    mapping->abi_version = QWV_ABI_VERSION;
}

static void expect_hit(const QwvTextSnapshot *snap, double x, double y,
                       uint32_t cluster, size_t caret, int after,
                       const char *label) {
    QwvTextHit hit;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    hit.abi_version = QWV_ABI_VERSION;
    check(qwv_text_hit_test(snap, x, y, &hit) == 0, label);
    check(hit.kind == QWV_TEXT_HIT_CLUSTER, label);
    check(hit.cluster == cluster, label);
    check(hit.caret_u16 == caret, label);
    check(hit.caret_after == after, label);
}

static void expect_hit_none(const QwvTextSnapshot *snap, double x, double y,
                            const char *label) {
    QwvTextHit hit;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    hit.abi_version = QWV_ABI_VERSION;
    check(qwv_text_hit_test(snap, x, y, &hit) == 0, label);
    check(hit.kind == QWV_TEXT_HIT_NONE && hit.cluster == UINT32_MAX &&
              hit.line == UINT32_MAX,
          label);
}

static void expect_search(const QwvTextSnapshot *snap, const char *query,
                          size_t from, int found, size_t start, size_t end,
                          const char *label) {
    QwvTextSearchResult result;
    memset(&result, 0, sizeof(result));
    result.struct_size = sizeof(result);
    result.abi_version = QWV_ABI_VERSION;
    check(qwv_text_search(snap, query, from, &result) == 0, label);
    check(result.found == found, label);
    if (found) {
        check(result.norm_start_u16 == start, label);
        check(result.norm_end_u16 == end, label);
    }
}

/* ------------------------------------------------------------------ */

static void test_search_and_offsets(void) {
    void *doc = open_fixture(data_dir(), "interaction", "t12_search.pdf");
    QwvTextSnapshot *snap;
    QwvTextInfo info;
    QwvTextCluster cluster;
    QwvTextSearchResult result;
    QwvTextSelection *selection = NULL;
    const char *text;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;
    static const char *source = "Hello  WORLD\nhy-\nphen\nzero\xE2\x80\x8B"
                                "width\ne\xCC\x81x";
    static const char *normalized = "hello world hyphen zerowidth ex";

    if (doc == NULL)
        return;
    snap = snapshot_of(doc, 0u, 0u);
    if (snap == NULL) {
        qwv_close(doc);
        return;
    }
    init_text_info(&info);
    check(qwv_text_info(snap, &info) == 0, "search info");
    check(info.line_count == 5u && info.cluster_count == 31u,
          "search lines/clusters");
    check(info.refinement == QWV_TEXT_REFINE_COMPLEX, "search refinement");
    check((info.flags & QWV_TEXT_FLAG_HAS_TEXT) != 0u &&
              (info.flags & QWV_TEXT_FLAG_HAS_VISIBLE_TEXT) != 0u,
          "search flags");
    text = qwv_text_source_text(snap, &bytes);
    check(text != NULL && strcmp(text, source) == 0 && bytes == 39u,
          "search source");
    check(qwv_text_source_utf16_units(snap) == 36u, "search source u16");
    text = qwv_text_normalized_text(snap, &bytes);
    check(text != NULL && strcmp(text, normalized) == 0 && bytes == 31u,
          "search normalized");
    check(qwv_text_normalized_utf16_units(snap) == 31u,
          "search normalized u16");

    check(qwv_text_source_u16_to_byte(snap, 26u, &start) == 0 && start == 26u,
          "u16 26");
    check(qwv_text_source_u16_to_byte(snap, 27u, &start) == 0 && start == 29u,
          "u16 27 across ZWSP");
    check(qwv_text_source_u16_to_byte(snap, 36u, &start) == 0 && start == 39u,
          "u16 end");
    check(qwv_text_source_byte_to_u16(snap, 37u, &start) == 0 && start == 34u,
          "byte inside combining mark");
    check(qwv_text_cluster_u16_range(snap, 29u, &start, &end) == 0 &&
              start == 33u && end == 35u,
          "cluster 29 u16 range");
    check(qwv_text_cluster_line(snap, 29u) == 4u, "cluster 29 line");
    check(qwv_text_line_cluster(snap, 4u, 0u) == 29u, "line 4 first cluster");
    check(qwv_text_line_cluster(snap, 0u, 0u) == 0u, "line 0 first cluster");

    memset(&cluster, 0, sizeof(cluster));
    cluster.struct_size = sizeof(cluster);
    cluster.abi_version = QWV_ABI_VERSION;
    check(qwv_text_cluster(snap, 29u, &cluster) == 0, "cluster 29 record");
    check(cluster.cluster == 29u && cluster.line == 4u &&
              cluster.visibility == QWV_TEXT_VISIBILITY_VISIBLE &&
              cluster.writing_mode == QWV_TEXT_WRITING_HORIZONTAL &&
              cluster.direction == QWV_TEXT_DIRECTION_LTR &&
              cluster.u16_start == 33u && cluster.u16_end == 35u,
          "cluster 29 fields");

    expect_search(snap, "HELLO WORLD", 0u, 1, 0u, 11u, "search upper");
    expect_search(snap, "hyphen", 0u, 1, 12u, 18u, "search hyphen");
    expect_search(snap, "hyphen", 13u, 0, 0u, 0u, "search hyphen from 13");
    expect_search(snap, "world hyphen", 0u, 1, 6u, 18u, "search world hyphen");
    expect_search(snap, "zerowidth", 0u, 1, 19u, 28u, "search zerowidth");
    expect_search(snap, "zero width", 0u, 0, 0u, 0u, "search zero width");
    expect_search(snap, "xyz", 0u, 0, 0u, 0u, "search missing");
    expect_search(snap, "", 0u, 0, 0u, 0u, "search empty");
    expect_search(snap, "   ", 0u, 0, 0u, 0u, "search spaces only");

    check(qwv_text_normalized_unit_span(snap, 5u, &start, &end) == 0 &&
              start == 5u && end == 7u,
          "normalized unit span collapsed spaces");
    check(qwv_text_normalized_unit_span(snap, 29u, &start, &end) == 0 &&
              start == 33u && end == 35u,
          "normalized unit span combining cluster");
    check(qwv_text_normalized_range_to_logical(snap, 12u, 18u, &start,
                                               &end) == 0 &&
              start == 13u && end == 21u,
          "normalized range to logical");
    check(qwv_text_logical_range_to_normalized(snap, 13u, 21u, &start,
                                               &end) == 0 &&
              start == 12u && end == 18u,
          "logical range to normalized");

    check(qwv_text_select_normalized(snap, 0u, 11u, &selection) == 0 &&
              selection != NULL,
          "normalized selection");
    if (selection != NULL) {
        size_t text_bytes = 0u;
        check(qwv_text_selection_cluster_count(selection) == 12u,
              "normalized selection clusters");
        check(qwv_text_selection_text(selection, &text_bytes) != NULL &&
                  text_bytes == 12u &&
                  strcmp(qwv_text_selection_text(selection, NULL),
                         "Hello  WORLD") == 0,
              "normalized selection text");
        check(qwv_text_selection_start_u16(selection) == 0u &&
                  qwv_text_selection_end_u16(selection) == 12u &&
                  qwv_text_selection_reversed(selection) == 0,
              "normalized selection range");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    check(qwv_text_select_logical(snap, 21u, 13u, &selection) == 0 &&
              selection != NULL,
          "reverse logical selection");
    if (selection != NULL) {
        static const uint32_t ids[] = {12u, 13u, 14u, 15u, 16u, 17u, 18u};
        size_t i;
        check(qwv_text_selection_reversed(selection) == 1,
              "reverse selection direction");
        check(qwv_text_selection_anchor_u16(selection) == 21u &&
                  qwv_text_selection_focus_u16(selection) == 13u,
              "reverse selection carets");
        check(qwv_text_selection_cluster_count(selection) == 7u,
              "reverse selection clusters");
        for (i = 0u; i < 7u; ++i) {
            uint32_t cluster_id = UINT32_MAX;
            check(qwv_text_selection_cluster(selection, i, &cluster_id) == 0 &&
                      cluster_id == ids[i],
                  "reverse selection cluster id");
        }
        check(strcmp(qwv_text_selection_text(selection, NULL),
                     "hy-\nphen") == 0,
              "reverse selection text");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    expect_hit(snap, 43.0, 106.0, 5u, 6u, 1, "hit space");
    expect_hit(snap, 13.0, 86.0, 12u, 14u, 1, "hit hyphen");
    expect_hit(snap, 13.0, 26.0, 29u, 35u, 1, "hit combining cluster");
    expect_hit_none(snap, 200.0, 100.0, "hit blank");
    expect_hit_none(snap, 13.0, 6.0, "hit below text");

    check(qwv_text_select_points(snap, 200.0, 100.0, 13.0, 86.0,
                                 &selection) == QWV_STATUS_ERR_UNSUPPORTED &&
              selection == NULL,
          "point selection from blank is unsupported");
    memset(&result, 0, sizeof(result));
    result.struct_size = sizeof(result);
    result.abi_version = QWV_ABI_VERSION;
    check(qwv_text_search(snap, "\xFF", 0u, &result) ==
              QWV_STATUS_ERR_INVALID_ARGUMENT &&
              result.found == 0,
          "invalid UTF-8 query rejected");
    check(qwv_text_cluster_u16_range(snap, 99u, &start, &end) == -1,
          "cluster out of range");
    check(qwv_text_cluster_line(snap, 99u) == (size_t)-1,
          "cluster line out of range");

    qwv_text_snapshot_close(snap);
    qwv_close(doc);
}

/* ------------------------------------------------------------------ */

static void test_s02_geometry_and_mapping(void) {
    void *doc = open_fixture(data_dir(), "interaction", "t12_s02_equiv.pdf");
    QwvTextSnapshot *snap;
    QwvTextInfo info;
    QwvTextLine line;
    QwvTextCluster cluster;
    QwvPageInfo page;
    QwvTextMapping mapping;
    QwvTextHit hit;
    QwvTextSelection *selection = NULL;
    const char *text;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;
    static const char *line_text =
        "阅读体验与字形轮廓的关系，中文字体抗锯齿。国家图书馆";

    if (doc == NULL)
        return;
    init_page_info(&page);
    check(qwv_page_geometry(doc, 0u, &page) == 0, "s02 page geometry");
    check(page.index == 0u && page.rotation == 0 && page.has_crop_box == 0 &&
              qwv_near(page.width, 430.0, 1e-9) &&
              qwv_near(page.height, 200.0, 1e-9) &&
              qwv_near(page.user_unit, 1.0, 1e-9),
          "s02 page fields");
    snap = snapshot_of(doc, 0u, 0u);
    if (snap == NULL) {
        qwv_close(doc);
        return;
    }
    init_text_info(&info);
    check(qwv_text_info(snap, &info) == 0, "s02 info");
    check(info.line_count == 9u && info.cluster_count == 234u &&
              info.char_count == 234u && info.glyph_count == 234u,
          "s02 counts");
    check(qwv_text_source_utf16_units(snap) == 242u, "s02 u16 units");
    text = qwv_text_source_text(snap, &bytes);
    check(text != NULL && bytes == 710u, "s02 source bytes");
    check(qwv_text_normalized_utf16_units(snap) == 242u,
          "s02 normalized units");

    memset(&line, 0, sizeof(line));
    line.struct_size = sizeof(line);
    line.abi_version = QWV_ABI_VERSION;
    check(qwv_text_line(snap, 0u, &line) == 0, "s02 line 0");
    check(qwv_near(line.origin_x, 8.25, 1e-9) &&
              qwv_near(line.origin_y, 185.35, 1e-9) &&
              qwv_near(line.bbox.x0, 8.25, 1e-9) &&
              qwv_near(line.bbox.y0, 185.35, 1e-9) &&
              qwv_near(line.bbox.x1, 242.25, 1e-9) &&
              qwv_near(line.bbox.y1, 194.35, 1e-9),
          "s02 line 0 geometry");
    check(line.text != NULL && line.char_count == 26u &&
              line.text_bytes == 78u &&
              strcmp(line.text, line_text) == 0,
          "s02 line 0 text");
    check(line.cluster_count == 26u && line.visible_count == 26u &&
              line.direction_x == 1.0 && line.direction_y == 0.0,
          "s02 line 0 metadata");

    memset(&cluster, 0, sizeof(cluster));
    cluster.struct_size = sizeof(cluster);
    cluster.abi_version = QWV_ABI_VERSION;
    check(qwv_text_cluster(snap, 0u, &cluster) == 0, "s02 cluster 0");
    check(cluster.cluster == 0u && cluster.line == 0u &&
              cluster.glyph_count == 1u && cluster.source_count == 1u &&
              cluster.u16_start == 0u && cluster.u16_end == 1u &&
              cluster.byte_start == 0u && cluster.byte_end == 3u,
          "s02 cluster 0 ranges");
    check(qwv_near(cluster.origin_x, 8.25, 1e-9) &&
              qwv_near(cluster.origin_y, 185.35, 1e-9) &&
              qwv_near(cluster.quad.x[0], 8.25, 1e-9) &&
              qwv_near(cluster.quad.y[0], 185.35, 1e-9) &&
              qwv_near(cluster.quad.x[1], 17.25, 1e-9) &&
              qwv_near(cluster.quad.y[2], 194.35, 1e-9),
          "s02 cluster 0 geometry");
    check(qwv_text_cluster_u16_range(snap, 233u, &start, &end) == 0 &&
              start == 241u && end == 242u,
          "s02 cluster 233 range");
    check(qwv_text_cluster_byte_range(snap, 233u, &start, &end) == 0 &&
              start == 707u && end == 710u,
          "s02 cluster 233 bytes");
    check(qwv_text_line_cluster(snap, 1u, 0u) == 26u, "s02 line 1 c0");
    check(qwv_text_cluster_line(snap, 26u) == 1u, "s02 c26 line");

    expect_hit(snap, 12.75, 189.85, 0u, 1u, 1, "s02 c0 center");
    expect_hit(snap, 17.25, 189.85, 1u, 1u, 0, "s02 shared boundary");
    expect_hit(snap, 242.25, 189.85, 25u, 26u, 1, "s02 right edge");
    expect_hit(snap, 14.25, 171.35, 26u, 28u, 1, "s02 line 1 c0");
    expect_hit_none(snap, 12.75, 181.0, "s02 blank between lines");
    expect_hit_none(snap, 400.0, 190.0, "s02 blank right");

    check(qwv_text_select_logical(snap, 0u, 2u, &selection) == 0 &&
              selection != NULL,
          "s02 select first two");
    if (selection != NULL) {
        uint32_t cluster_id = UINT32_MAX;
        check(qwv_text_selection_cluster_count(selection) == 2u &&
                  qwv_text_selection_cluster(selection, 0u, &cluster_id) == 0 &&
                  cluster_id == 0u &&
                  qwv_text_selection_cluster(selection, 1u, &cluster_id) == 0 &&
                  cluster_id == 1u,
              "s02 first two clusters");
        check(strcmp(qwv_text_selection_text(selection, NULL), "阅读") == 0,
              "s02 first two text");
        check(qwv_text_selection_start_u16(selection) == 0u &&
                  qwv_text_selection_end_u16(selection) == 2u,
              "s02 first two range");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    check(qwv_text_select_logical(snap, 0u, 28u, &selection) == 0 &&
              selection != NULL,
          "s02 cross-line selection");
    if (selection != NULL) {
        check(qwv_text_selection_cluster_count(selection) == 27u,
              "s02 cross-line clusters");
        text = qwv_text_selection_text(selection, &bytes);
        check(text != NULL && bytes == 82u &&
                  strncmp(text, line_text, 78u) == 0 &&
                  strcmp(text + 78u, "\n阅") == 0,
              "s02 cross-line text");
        check(qwv_text_selection_anchor_u16(selection) == 0u &&
                  qwv_text_selection_focus_u16(selection) == 28u,
              "s02 cross-line carets");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    check(qwv_text_select_points(snap, 10.5, 189.85, 17.25, 171.35,
                                 &selection) == 0 &&
              selection != NULL,
          "s02 drag selection");
    if (selection != NULL) {
        check(qwv_text_selection_cluster_count(selection) == 27u &&
                  qwv_text_selection_reversed(selection) == 0,
              "s02 drag clusters");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    check(qwv_text_select_points(snap, 17.25, 171.35, 10.5, 189.85,
                                 &selection) == 0 &&
              selection != NULL,
          "s02 reverse drag selection");
    if (selection != NULL) {
        check(qwv_text_selection_reversed(selection) == 1 &&
                  qwv_text_selection_anchor_u16(selection) == 28u &&
                  qwv_text_selection_focus_u16(selection) == 0u,
              "s02 reverse drag fields");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    expect_search(snap, "国家图书馆", 0u, 1, 21u, 26u, "s02 search phrase");
    expect_search(snap, "国家图书馆", 26u, 1, 48u, 53u,
                  "s02 search phrase next");
    expect_search(snap, "图书馆", 0u, 1, 23u, 26u, "s02 search suffix");
    expect_search(snap, "不存在", 0u, 0, 0u, 0u, "s02 search missing");

    /* user/display/device mapping and hit through the mapping. */
    init_mapping(&mapping);
    check(qwv_text_mapping_init(&page, NULL, 1.0, 0, 0, &mapping) == 0,
          "s02 mapping init");
    check(mapping.width == 430 && mapping.height == 200 &&
              mapping.rotation == 0 && qwv_near(mapping.user_unit, 1.0, 1e-9),
          "s02 mapping extent");
    {
        double x = 0.0;
        double y = 0.0;
        QwvQuad quad;
        QwvQuad back;
        check(qwv_text_mapping_point(&mapping, QWV_TEXT_SPACE_USER, 12.75,
                                     189.85, QWV_TEXT_SPACE_DISPLAY, &x,
                                     &y) == 0 &&
                  qwv_near(x, 12.75, 1e-9) && qwv_near(y, 10.15, 1e-9),
              "s02 user to display");
        check(qwv_text_mapping_point(&mapping, QWV_TEXT_SPACE_DISPLAY, 12.75,
                                     10.15, QWV_TEXT_SPACE_USER, &x,
                                     &y) == 0 &&
                  qwv_near(x, 12.75, 1e-9) && qwv_near(y, 189.85, 1e-9),
              "s02 display to user");
        check(qwv_text_cluster_quad(snap, 0u, &quad) == 0 &&
                  qwv_text_mapping_quad(&mapping, QWV_TEXT_SPACE_USER, &quad,
                                        QWV_TEXT_SPACE_DEVICE, &back) == 0 &&
                  qwv_text_mapping_quad(&mapping, QWV_TEXT_SPACE_DEVICE,
                                        &back, QWV_TEXT_SPACE_USER,
                                        &quad) == 0 &&
                  qwv_near(quad.x[0], 8.25, 1e-9) &&
                  qwv_near(quad.y[2], 194.35, 1e-9),
              "s02 quad round trip");
        memset(&hit, 0, sizeof(hit));
        hit.struct_size = sizeof(hit);
        hit.abi_version = QWV_ABI_VERSION;
        check(qwv_text_hit_test_space(snap, &mapping, QWV_TEXT_SPACE_DISPLAY,
                                      12.75, 10.15, &hit) == 0 &&
                  hit.kind == QWV_TEXT_HIT_CLUSTER && hit.cluster == 0u &&
                  hit.caret_u16 == 1u,
              "s02 display hit");
    }
    {
        QwvRect viewport;
        double x = 0.0;
        double y = 0.0;
        viewport.x0 = 10.0;
        viewport.y0 = 20.0;
        viewport.x1 = 210.0;
        viewport.y1 = 120.0;
        init_mapping(&mapping);
        check(qwv_text_mapping_init(&page, &viewport, 2.5, 0, 0, &mapping) ==
                  0,
              "s02 viewport mapping init");
        check(mapping.width == 500 && mapping.height == 250,
              "s02 viewport extent");
        check(qwv_text_mapping_point(&mapping, QWV_TEXT_SPACE_USER, 54.25,
                                     99.85, QWV_TEXT_SPACE_DEVICE, &x,
                                     &y) == 0 &&
                  qwv_near(x, 110.625, 1e-9) && qwv_near(y, 200.375, 1e-9),
              "s02 user to device");
        check(qwv_text_mapping_point(&mapping, QWV_TEXT_SPACE_DEVICE, 110.625,
                                     200.375, QWV_TEXT_SPACE_USER, &x,
                                     &y) == 0 &&
                  qwv_near(x, 54.25, 1e-9) && qwv_near(y, 99.85, 1e-9),
              "s02 device to user");
        check(qwv_text_mapping_device_center_to_user(&mapping, 0, 0, &x,
                                                     &y) == 0 &&
                  qwv_near(x, 10.2, 1e-9) && qwv_near(y, 179.8, 1e-9),
              "s02 device center to user");
        memset(&hit, 0, sizeof(hit));
        hit.struct_size = sizeof(hit);
        hit.abi_version = QWV_ABI_VERSION;
        check(qwv_text_hit_test_space(snap, &mapping, QWV_TEXT_SPACE_DEVICE,
                                      10.625, 21.625, &hit) == 0 &&
                  hit.kind == QWV_TEXT_HIT_CLUSTER && hit.cluster == 26u &&
                  hit.caret_u16 == 28u,
              "s02 device hit");
        check(qwv_text_select_points_space(snap, &mapping,
                                           QWV_TEXT_SPACE_DISPLAY, 10.5,
                                           10.15, 21.75, 10.15,
                                           &selection) == 0 &&
                  selection != NULL,
              "s02 space selection");
        if (selection != NULL) {
            check(qwv_text_selection_cluster_count(selection) == 2u,
                  "s02 space selection clusters");
            qwv_text_selection_close(selection);
        }
    }
    check(qwv_text_hit_test(snap, NAN, 0.0, &hit) == -1,
          "hit NAN rejected");

    qwv_text_snapshot_close(snap);
    qwv_close(doc);
}

/* ------------------------------------------------------------------ */

static void test_unicode_and_paths(void) {
    void *doc = open_fixture(data_dir(), "interaction", "t10_extb_nobmp.pdf");
    QwvTextSnapshot *snap;
    QwvTextSelection *selection = NULL;
    const char *text;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;
    static const char *full = "A\xF0\xA0\x80\x80\xEF\xB8\x81"
                              "B\xF0\x9F\x98\x80";
    static const char *c1text = "\xF0\xA0\x80\x80\xEF\xB8\x81";
    static const char *emoji = "\xF0\x9F\x98\x80";
    static const char *normalized = "a\xF0\xA0\x80\x80" "b\xF0\x9F\x98\x80";

    if (doc == NULL)
        return;
    snap = snapshot_of(doc, 0u, 0u);
    if (snap == NULL) {
        qwv_close(doc);
        return;
    }
    check(qwv_text_source_utf16_units(snap) == 7u, "extb u16");
    text = qwv_text_source_text(snap, &bytes);
    check(text != NULL && strcmp(text, full) == 0 && bytes == 13u,
          "extb source");
    text = qwv_text_normalized_text(snap, &bytes);
    check(text != NULL && strcmp(text, normalized) == 0 && bytes == 10u,
          "extb normalized");
    check(qwv_text_normalized_utf16_units(snap) == 6u, "extb normalized u16");
    check(qwv_text_cluster_u16_range(snap, 1u, &start, &end) == 0 &&
              start == 1u && end == 4u,
          "extb surrogate-pair cluster");
    check(qwv_text_cluster_byte_range(snap, 1u, &start, &end) == 0 &&
              start == 1u && end == 8u,
          "extb byte cluster");
    check(qwv_text_source_u16_to_byte(snap, 2u, &start) == 0 && start == 1u,
          "extb interior surrogate maps to scalar start");
    check(qwv_text_source_byte_to_u16(snap, 10u, &start) == 0 && start == 5u,
          "extb interior emoji byte maps to scalar start");
    check(qwv_text_select_logical(snap, 1u, 4u, &selection) == 0 &&
              selection != NULL,
          "extb cluster selection");
    if (selection != NULL) {
        check(qwv_text_selection_cluster_count(selection) == 1u &&
                  strcmp(qwv_text_selection_text(selection, NULL), c1text) ==
                      0,
              "extb cluster text");
        qwv_text_selection_close(selection);
        selection = NULL;
    }
    check(qwv_text_select_logical(snap, 2u, 4u, &selection) == 0 &&
              selection != NULL &&
              strcmp(qwv_text_selection_text(selection, NULL), c1text) == 0,
          "extb interior anchor expands to cluster");
    qwv_text_selection_close(selection);
    expect_search(snap, emoji, 0u, 1, 4u, 6u, "extb search emoji");
    expect_search(snap, "b", 0u, 1, 3u, 4u, "extb search b");
    qwv_text_snapshot_close(snap);
    qwv_close(doc);

    /* UTF-8 path: copy the fixture to a non-ASCII file name and open it. */
    {
        char source[1024];
        char target[1024];
        char temp_root[512];
        FILE *in;
        FILE *out;
        unsigned char buffer[4096];
        size_t got;
        int opened;
        QwvOpenOptions options;

        fixture_path(source, sizeof(source), data_dir(), "interaction",
                     "t10_extb_nobmp.pdf");
        {
            const char *tmp = getenv("TEMP");
            if (tmp == NULL || tmp[0] == '\0')
                tmp = getenv("TMPDIR");
            if (tmp == NULL || tmp[0] == '\0')
                tmp = ".";
            snprintf(temp_root, sizeof(temp_root), "%s", tmp);
        }
        snprintf(target, sizeof(target), "%s/qwv_unicode_阅读_😀.pdf",
                 temp_root);
        in = fopen(source, "rb");
        out = NULL;
        if (in != NULL) {
#if defined(_WIN32)
            {
                wchar_t wide[1024];
                int needed = MultiByteToWideChar(CP_UTF8, 0, target, -1, wide,
                                                 1024);
                if (needed > 0)
                    out = _wfopen(wide, L"wb");
            }
#else
            out = fopen(target, "wb");
#endif
            if (out != NULL) {
                while ((got = fread(buffer, 1u, sizeof(buffer), in)) > 0u)
                    (void)fwrite(buffer, 1u, got, out);
                fclose(out);
            }
            fclose(in);
        }
        qwv_open_options_init(&options);
        opened = out != NULL
                     ? qwv_open_document(target, &options, &doc)
                     : -1;
        check(opened == 0 && doc != NULL, "UTF-8 path opens");
        if (opened == 0 && doc != NULL) {
            snap = snapshot_of(doc, 0u, 0u);
            if (snap != NULL) {
                text = qwv_text_source_text(snap, &bytes);
                check(text != NULL && bytes == 13u &&
                          strcmp(text, full) == 0,
                      "UTF-8 path content");
                qwv_text_snapshot_close(snap);
            }
            qwv_close(doc);
        }
#if defined(_WIN32)
        {
            wchar_t wide[1024];
            if (MultiByteToWideChar(CP_UTF8, 0, target, -1, wide, 1024) > 0)
                (void)_wremove(wide);
        }
#else
        (void)remove(target);
#endif
    }
}

/* ------------------------------------------------------------------ */

static void test_reading_order(void) {
    static const struct {
        const char *name;
        const char *ordered;
        int default_differs;
        int refined;
        uint32_t flags;
    } cases[] = {
        {"t14_two_column.pdf",
         "Two Column Journal 7\nColumns and Reading Order\n"
         "Grace Hopper and Donald Knuth\n"
         "Abstract. We compare geometric and structural reading order on a "
         "two-column page\n"
         "with an untagged producer, and we keep the uncertainty visible on "
         "the page.\n"
         "1 Method\nThe left column is read before the\n"
         "right column. Its lines carry the first part\n"
         "of the argument and end on a short last\nline.\n"
         "A second left paragraph follows with\nindentation and a short end.\n"
         "2 Results\nThe right column comes after the\n"
         "whole left column. Its heading and\n"
         "paragraphs follow the same rules.\n"
         "A second right paragraph closes the\npage with a short last line.\n7",
         1, QWV_TEXT_REFINE_COMPLEX,
         QWV_ORDER_COLUMNS_DETECTED | QWV_ORDER_SPANNING_ELEMENTS |
             QWV_ORDER_HEADER_DETECTED | QWV_ORDER_UNTAGGED |
             QWV_ORDER_ARTIFACTS_PRESENT},
        {"t14_vertical.pdf", "第一列文字\n第二列\n第一列三列", 1,
         QWV_TEXT_REFINE_BASE_FALLBACK,
         QWV_ORDER_REORDERED | QWV_ORDER_UNTAGGED},
        {"t14_rtl_mixed.pdf",
         "Mixed Direction Text\nabc שלום\nשלום 123\nسَلام ب", 1,
         QWV_TEXT_REFINE_COMPLEX,
         QWV_ORDER_REORDERED | QWV_ORDER_MIXED_DIRECTION | QWV_ORDER_UNTAGGED},
        {"t14_formula_table.pdf",
         "3 Formulas and Tables\n"
         "The inline relation  appears in the text.\nE = mc^2\n"
         "Table 1: Example values.\nName\nValue\nAlpha\n10\nBeta\n20\n"
         "Table 1 lists the values above.",
         1, QWV_TEXT_REFINE_COMPLEX,
         QWV_ORDER_TABLE_DETECTED | QWV_ORDER_FORMULA_DETECTED |
             QWV_ORDER_UNTAGGED},
        {"t14_tagged_structure.pdf",
         "A Structure-Aware Heading\nFIRST-IN-STRUCTURE\n"
         "SECOND-IN-STRUCTURE",
         1, QWV_TEXT_REFINE_COMPLEX,
         QWV_ORDER_STRUCTURE_VERIFIED | QWV_ORDER_REORDERED},
        {"t14_ambiguous_columns.pdf",
         "The right column is painted first in this\nambiguous page.\n"
         "A second right line sits below the first right\nline.\n"
         "The left column begins here with\ntwo normal lines.\n"
        "A second normal left line sits under\nthe first left line.\n"
         "Long left narrow line crosses the central gutter right here",
         0, QWV_TEXT_REFINE_COMPLEX,
         QWV_ORDER_AMBIGUOUS_COLUMNS | QWV_ORDER_UNTAGGED |
             QWV_ORDER_ORDER_UNCERTAIN},
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        void *doc = open_fixture(data_dir(), "reading", cases[i].name);
        QwvTextSnapshot *ordered;
        QwvTextSnapshot *plain;
        QwvTextInfo info;
        const char *text;
        size_t bytes = 0u;
        size_t plain_bytes = 0u;

        if (doc == NULL)
            continue;
        ordered = snapshot_of(doc, 0u, QWV_TEXT_SNAPSHOT_READING_ORDER);
        plain = snapshot_of(doc, 0u, 0u);
        if (ordered == NULL || plain == NULL) {
            qwv_text_snapshot_close(ordered);
            qwv_text_snapshot_close(plain);
            qwv_close(doc);
            continue;
        }
        init_text_info(&info);
        check(qwv_text_info(ordered, &info) == 0, "ordered info");
        check(info.reading_order_mode == 1u, "ordered mode");
        check((info.reading_order_flags & cases[i].flags) == cases[i].flags,
              "ordered flags");
        check(info.refinement == (uint32_t)cases[i].refined,
              "ordered refinement");
        text = qwv_text_source_text(ordered, &bytes);
        check(text != NULL && strcmp(text, cases[i].ordered) == 0,
              "ordered source text");
        check(qwv_text_selection_text(NULL, NULL) == NULL,
              "null selection has no text");
        init_text_info(&info);
        check(qwv_text_info(plain, &info) == 0, "plain info");
        check(info.reading_order_mode == 0u && info.reading_order_flags == 0u,
              "plain mode/flags");
        text = qwv_text_source_text(plain, &plain_bytes);
        if (cases[i].default_differs)
            check(text != NULL &&
                      !(plain_bytes == bytes &&
                        memcmp(text, cases[i].ordered, bytes) == 0),
                  "default differs from ordered");
        if (strcmp(cases[i].name, "t14_two_column.pdf") == 0) {
            check(info.line_count == 14u && info.cluster_count == 595u,
                  "two-column default counts");
            check(ordered != NULL &&
                      qwv_text_line_count(ordered) == 19u,
                  "two-column ordered lines");
        }
        if (strcmp(cases[i].name, "t14_formula_table.pdf") == 0) {
            QwvTextLine line;
            memset(&line, 0, sizeof(line));
            line.struct_size = sizeof(line);
            line.abi_version = QWV_ABI_VERSION;
            check(qwv_text_line(ordered, 2u, &line) == 0 &&
                      line.text != NULL && line.text_bytes == 0u &&
                      line.cluster_count > 0u,
                  "formula geometry-only line kept without text");
            check(info.line_count == 9u, "formula default line count");
            check(qwv_text_line_count(ordered) == 12u,
                  "formula ordered line count");
        }
        if (strcmp(cases[i].name, "t14_vertical.pdf") == 0) {
            QwvTextCluster cluster;
            memset(&cluster, 0, sizeof(cluster));
            cluster.struct_size = sizeof(cluster);
            cluster.abi_version = QWV_ABI_VERSION;
            check(qwv_text_cluster(ordered, 0u, &cluster) == 0 &&
                      cluster.writing_mode == QWV_TEXT_WRITING_VERTICAL &&
                      (cluster.direction == QWV_TEXT_DIRECTION_TTB ||
                       cluster.direction == QWV_TEXT_DIRECTION_BTT),
                  "vertical cluster writing mode");
        }
        if (strcmp(cases[i].name, "t14_rtl_mixed.pdf") == 0) {
            check(info.line_count == 4u && info.char_count == 43u,
                  "rtl default counts");
        }
        if (strcmp(cases[i].name, "t14_tagged_structure.pdf") == 0) {
            check(strcmp(qwv_text_source_text(plain, NULL),
                         "SECOND-IN-STRUCTURE\nFIRST-IN-STRUCTURE\n"
                         "A Structure-Aware Heading") == 0,
                  "tagged default paint order");
        }
        qwv_text_snapshot_close(ordered);
        qwv_text_snapshot_close(plain);
        qwv_close(doc);
    }
}

/* ------------------------------------------------------------------ */

static void test_page_analysis_and_hidden_text(void) {
    struct {
        const char *group;
        const char *name;
        QwvPageClass expected;
        uint32_t required_flags;
        size_t hidden;
        uint32_t ocr_bytes;
        uint32_t images;
        uint32_t clusters;
        const char *source;
    } cases[] = {
        {"content-flags", "01-scan-only.pdf", QWV_PAGE_CLASS_IMAGE_ONLY,
         QWV_PAGE_FLAG_HAS_REAL_IMAGES | QWV_PAGE_FLAG_UNTAGGED, 0u, 0u, 1u,
         0u, ""},
        {"content-flags", "02-hidden-ocr.pdf",
         QWV_PAGE_CLASS_HIDDEN_TEXT_AND_IMAGE,
         QWV_PAGE_FLAG_HIDDEN_OCR_LAYER | QWV_PAGE_FLAG_HAS_REAL_IMAGES |
             QWV_PAGE_FLAG_HAS_HIDDEN_TEXT,
         18u, 21u, 1u, 21u, "Hidden OCR text layer"},
        {"semantic", "t08_scan_ocr.pdf", QWV_PAGE_CLASS_HIDDEN_TEXT_AND_IMAGE,
         QWV_PAGE_FLAG_HIDDEN_OCR_LAYER | QWV_PAGE_FLAG_HAS_REAL_IMAGES |
             QWV_PAGE_FLAG_HAS_HIDDEN_TEXT,
         9u, 10u, 1u, 10u, "SCANNED 42"},
        {"content-flags", "03-normal-text.pdf",
         QWV_PAGE_CLASS_VISIBLE_TEXT_ONLY,
         QWV_PAGE_FLAG_HAS_VISIBLE_TEXT, 0u, 0u, 0u, 15u,
         "Hello Quirewise"},
    };
    size_t i;

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        void *doc = open_fixture(data_dir(), cases[i].group, cases[i].name);
        QwvPageAnalysis analysis;
        QwvTextSnapshot *snap;
        QwvTextInfo info;
        if (doc == NULL)
            continue;
        memset(&analysis, 0, sizeof(analysis));
        analysis.struct_size = sizeof(analysis);
        analysis.abi_version = QWV_ABI_VERSION;
        check(qwv_page_analysis(doc, 0u, &analysis) == 0, "page analysis");
        check(analysis.page_class == cases[i].expected, "page class");
        check((analysis.flags & cases[i].required_flags) ==
                  cases[i].required_flags,
              "page analysis flags");
        check(analysis.hidden_cluster_count == cases[i].hidden,
              "hidden cluster count");
        check(analysis.ocr_text_bytes == cases[i].ocr_bytes,
              "OCR text bytes");
        check(analysis.image_count == cases[i].images, "image count");
        if (i == 0u) {
            check(analysis.visible_text_bytes == 0u &&
                      analysis.all_text_bytes == 0u,
                  "scan only has no text bytes");
        }
        if (i == 1u || i == 2u) {
            check(analysis.hidden_text_bytes == 0u &&
                      analysis.visible_text_bytes == 0u &&
                      analysis.searchable_text_bytes == cases[i].ocr_bytes,
                  "hidden OCR byte classes");
        }
        snap = snapshot_of(doc, 0u, 0u);
        if (snap != NULL) {
            init_text_info(&info);
            check(qwv_text_info(snap, &info) == 0, "hidden snapshot info");
            if (i == 0u) {
                check(info.line_count == 0u && info.cluster_count == 0u &&
                          (info.flags & QWV_TEXT_FLAG_SCAN_ONLY) != 0u &&
                          (info.flags & QWV_TEXT_FLAG_HAS_REAL_IMAGES) != 0u,
                      "scan-only snapshot");
                check(qwv_text_image_count(snap) == 1u, "scan-only image");
                check(strcmp(qwv_text_source_text(snap, NULL), "") == 0,
                      "scan-only empty source");
            } else if (i == 1u || i == 2u) {
                check(info.line_count == 1u &&
                          info.cluster_count == cases[i].clusters &&
                          (info.flags & QWV_TEXT_FLAG_HAS_INVISIBLE_TEXT) != 0u &&
                          (info.flags & QWV_TEXT_FLAG_HAS_REAL_IMAGES) != 0u,
                      "hidden OCR snapshot");
                check(strcmp(qwv_text_source_text(snap, NULL),
                             cases[i].source) == 0,
                      "hidden OCR source");
            } else {
                check(strcmp(qwv_text_source_text(snap, NULL),
                             cases[i].source) == 0,
                      "normal text source");
            }
            qwv_text_snapshot_close(snap);
        }
        qwv_close(doc);
    }
}

/* ------------------------------------------------------------------ */

static void test_metadata_outline_and_geometry(void) {
    void *doc = open_fixture(data_dir(), NULL, "bookmarks.pdf");
    QwvPageInfo page;
    QwvMetadataInfo metadata;
    QwvViewPreferences prefs;
    QwvPageContentFlags content;
    QwvOutlineEntry *outline = NULL;
    QwvPageLabelRange *labels = NULL;
    size_t count = 0u;
    size_t page_count = 0u;

    if (doc == NULL)
        return;
    check(qwv_page_count(doc, &page_count) == 0 && page_count == 2u,
          "bookmarks page count");
    check(qwv_document_bytes(doc) > 0u, "bookmarks document bytes");
    check(qwv_repair_count(doc) == 0u, "bookmarks repair count");
    init_page_info(&page);
    check(qwv_page_geometry(doc, 0u, &page) == 0, "bookmarks page geometry");
    check(page.index == 0u && qwv_near(page.width, 200.0, 1e-9) &&
              qwv_near(page.height, 200.0, 1e-9) && page.rotation == 0 &&
              page.has_crop_box == 0 && qwv_near(page.user_unit, 1.0, 1e-9),
          "bookmarks page fields");

    memset(&metadata, 0, sizeof(metadata));
    metadata.struct_size = sizeof(metadata);
    metadata.abi_version = QWV_ABI_VERSION;
    check(qwv_metadata_info(doc, &metadata) == 0, "bookmarks metadata");
    check(metadata.info_state == QWV_METADATA_INFO_ABSENT &&
              metadata.title_state == QWV_METADATA_FIELD_ABSENT &&
              metadata.title == NULL && metadata.author == NULL,
          "bookmarks metadata absent");
    qwv_metadata_free(&metadata);
    qwv_metadata_free(&metadata);

    memset(&prefs, 0, sizeof(prefs));
    prefs.struct_size = sizeof(prefs);
    prefs.abi_version = QWV_ABI_VERSION;
    check(qwv_view_preferences(doc, &prefs) == 0, "bookmarks preferences");
    check(prefs.hide_toolbar == 0 && prefs.print_scaling_none == 0,
          "bookmarks default preferences");

    memset(&content, 0, sizeof(content));
    content.struct_size = sizeof(content);
    content.abi_version = QWV_ABI_VERSION;
    check(qwv_page_content_flags(doc, 0u, &content) == 0,
          "bookmarks content flags");
    check(content.has_text == 0 && content.has_visible_text == 0 &&
              content.has_searchable_text == 0 &&
              content.has_transparency == 0,
          "bookmarks content flags values");

    check(qwv_outline(doc, &outline, &count) == 0 && count == 2u,
          "bookmarks outline count");
    if (outline != NULL && count == 2u) {
        check(strcmp(outline[0].title, "Chapter One") == 0 &&
                  outline[0].page_index == 1u &&
                  outline[0].has_destination == 1 && outline[0].has_xy == 1 &&
                  qwv_near(outline[0].y, 100.0, 1e-9) && outline[0].depth == 0,
              "bookmarks outline entry 0");
        check(strcmp(outline[1].title, "Chapter Two") == 0 &&
                  outline[1].page_index == 0u &&
                  outline[1].has_destination == 1,
              "bookmarks outline entry 1");
    }
    qwv_outline_free(outline, count);
    qwv_outline_free(NULL, 0u);

    check(qwv_page_labels(doc, &labels, &count) == 0 && count == 0u &&
              labels == NULL,
          "bookmarks page labels empty");
    qwv_page_labels_free(labels, count);
    qwv_page_labels_free(NULL, 0u);
    qwv_close(doc);
}

static void test_font_policy_and_diagnostics(void) {
    char path[1024];
    const char *font_dir = getenv("QW_PDF_TEST_FONT_DIR");
    QwvOpenOptions open_options;
    QwvFontOptions fonts;
    QwvFontOptions query;
    void *doc = NULL;
    void *second = NULL;
    QwvFontDiagnostic *items = NULL;
    size_t count = 0u;
    size_t i;
    int saw_identified = 0;
    int saw_deterministic = 0;
    int saw_builtin = 0;
    int saw_user = 0;
    int saw_source_deterministic = 0;
    int saw_path = 0;

    fixture_path(path, sizeof(path), raster_data_dir(), "textlayout",
                 "std14-helvetica-16.pdf");
    qwv_open_options_init(&open_options);
    check(qwv_open_document(path, &open_options, &doc) == 0 && doc != NULL,
          "font fixture opens");
    if (doc == NULL)
        return;
    qwv_font_options_init(&query);
    check(qwv_font_options(doc, &query) == 0, "default font options query");
    check(query.flags == QWV_FONT_DEFAULT && query.user_dir_count == 0u &&
              query.system_dir_count == 0u && query.user_dirs == NULL,
          "default font options");
    check(qwv_font_diagnostics(doc, 0u, &items, &count) == 0,
          "default font diagnostics");
    for (i = 0u; i < count; ++i) {
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/select/identified") == 0)
            saw_identified = 1;
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/select/deterministic") == 0)
            saw_deterministic = 1;
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/select/mapped_builtin") == 0)
            saw_builtin = 1;
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/font/deterministic") == 0)
            saw_source_deterministic = 1;
        check(items[i].code != NULL && items[i].message != NULL,
              "default diagnostic strings");
    }
    check(saw_identified && saw_deterministic && saw_builtin &&
              saw_source_deterministic,
          "default deterministic font diagnostics");
    qwv_font_diagnostics_free(items, count);
    qwv_font_diagnostics_free(NULL, 0u);

    /* Invalid font options are rejected by the layout gate. */
    qwv_font_options_init(&fonts);
    fonts.user_dir_count = 1u;
    fonts.user_dirs = NULL;
    check(qwv_set_font_options(doc, &fonts) == -1,
          "missing user dirs rejected");
    qwv_font_options_init(&fonts);
    fonts.flags = 0x80u;
    check(qwv_set_font_options(doc, &fonts) == -1,
          "unknown font flag rejected");
    fonts.flags = QWV_FONT_DEFAULT;
    fonts.struct_size -= 8u;
    check(qwv_set_font_options(doc, &fonts) == -16,
          "font options wrong size rejected");
    fonts.struct_size = sizeof(fonts);
    fonts.abi_version = 2u;
    check(qwv_set_font_options(doc, &fonts) == -15,
          "font options wrong abi rejected");
    fonts.abi_version = QWV_ABI_VERSION;
    fonts.reserved = 1u;
    check(qwv_set_font_options(doc, &fonts) == -1,
          "font options reserved rejected");

    if (font_dir == NULL || font_dir[0] == '\0') {
        printf("qwv_text_test: font directory not configured; user-policy "
               "checks skipped\n");
        qwv_close(doc);
        return;
    }

    /* Open with a user font directory; the user face is selected. */
    qwv_open_options_init(&open_options);
    qwv_font_options_init(&fonts);
    fonts.flags = QWV_FONT_ALLOW_USER_DIRS;
    fonts.user_dir_count = 1u;
    fonts.user_dirs = (const char *const *)&font_dir;
    open_options.fonts = &fonts;
    check(qwv_open_document(path, &open_options, &second) == 0 &&
              second != NULL,
          "open with user font directory");
    if (second == NULL) {
        qwv_close(doc);
        return;
    }
    qwv_font_options_init(&query);
    check(qwv_font_options(second, &query) == 0, "user options query");
    check(query.flags == QWV_FONT_ALLOW_USER_DIRS &&
              query.user_dir_count == 1u && query.user_dirs != NULL &&
              strcmp(query.user_dirs[0], font_dir) == 0 &&
              query.system_dir_count == 0u,
          "user options copied");
    count = 0u;
    items = NULL;
    check(qwv_font_diagnostics(second, 0u, &items, &count) == 0,
          "user font diagnostics");
    for (i = 0u; i < count; ++i) {
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/select/mapped_user") == 0)
            saw_user = 1;
        if (items[i].path != NULL)
            saw_path = 1;
    }
    check(saw_user && saw_path, "user face and path diagnostics");
    qwv_font_diagnostics_free(items, count);

    /* Deterministic mode ignores the configured directory for this handle. */
    qwv_font_options_init(&fonts);
    fonts.flags = QWV_FONT_ALLOW_USER_DIRS | QWV_FONT_DETERMINISTIC;
    fonts.user_dir_count = 1u;
    fonts.user_dirs = (const char *const *)&font_dir;
    check(qwv_set_font_options(second, &fonts) == 0,
          "set deterministic with directory");
    count = 0u;
    items = NULL;
    check(qwv_font_diagnostics(second, 0u, &items, &count) == 0,
          "deterministic diagnostics");
    saw_user = 0;
    for (i = 0u; i < count; ++i) {
        if (items[i].code != NULL &&
            strcmp(items[i].code, "pdf/select/mapped_user") == 0)
            saw_user = 1;
    }
    check(!saw_user, "deterministic ignores user directory");
    qwv_font_diagnostics_free(items, count);

    /* The first handle keeps its default policy (per-handle isolation). */
    qwv_font_options_init(&query);
    check(qwv_font_options(doc, &query) == 0 && query.flags == QWV_FONT_DEFAULT &&
              query.user_dir_count == 0u,
          "font policy is per handle");

    check(qwv_refresh_fonts(second) == 0, "refresh fonts");
    check(qwv_set_font_options(second, NULL) == 0, "reset font options");
    qwv_font_options_init(&query);
    check(qwv_font_options(second, &query) == 0 &&
              query.flags == QWV_FONT_DEFAULT &&
              query.user_dir_count == 0u,
          "reset to default policy");

    qwv_close(second);
    qwv_close(doc);
}

int main(void) {
    test_search_and_offsets();
    test_s02_geometry_and_mapping();
    test_unicode_and_paths();
    test_reading_order();
    test_page_analysis_and_hidden_text();
    test_metadata_outline_and_geometry();
    test_font_policy_and_diagnostics();
    if (failures != 0) {
        fprintf(stderr, "qwv_text_test: %d failure(s) in %d checks\n", failures,
                checks);
        return 1;
    }
    printf("qwv_text_test: ok (%d checks)\n", checks);
    return 0;
}
