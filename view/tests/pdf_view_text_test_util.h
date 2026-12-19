#ifndef QUIREWISE_PDF_VIEW_TEXT_TEST_UTIL_H
#define QUIREWISE_PDF_VIEW_TEXT_TEST_UTIL_H

/* Shared helpers for the K4 reader interaction tests. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view_semantic.h"

#define IDS(...) (const uint32_t[]){__VA_ARGS__}

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, message)                                               \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) {                                                     \
            g_failures++;                                                  \
            fprintf(stderr, "FAIL(%s:%d): %s\n", __FILE__, __LINE__,       \
                    message);                                              \
        }                                                                  \
    } while (0)

#define S02_LINE \
    "阅读体验与字形轮廓的关系，中文字体抗锯齿。国家图书馆"

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : "tests/data/pdf";
}

static inline void fixture_path(char *out, size_t capacity, const char *group,
                         const char *name) {
    snprintf(out, capacity, "%s/%s/%s", data_dir(), group, name);
}

static QwPdfViewDoc *open_fixture(const char *group, const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwError error;

    fixture_path(path, sizeof(path), group, name);
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(path, NULL, &doc, &error) != QW_STATUS_OK) {
        fprintf(stderr, "open failed: %s (%s)\n", path, error.message);
        return NULL;
    }
    return doc;
}

static QwPdfViewTextSnapshot *snapshot_of(QwPdfViewDoc *doc) {
    QwPdfViewTextSnapshot *snap = NULL;
    QwError error;

    qw_error_clear(&error);
    if (qw_pdf_view_page_text_snapshot(doc, 0u, 0u, &snap, &error) !=
        QW_STATUS_OK) {
        fprintf(stderr, "snapshot failed: %s (%s)\n", error.code,
                error.message);
        return NULL;
    }
    return snap;
}

static inline int near(double a, double b, double tolerance) {
    return fabs(a - b) <= tolerance;
}

static inline size_t utf16_len(const char *text) {
    const unsigned char *p = (const unsigned char *)text;
    size_t units = 0u;
    while (*p != '\0') {
        if ((*p & 0x80u) == 0u) {
            p += 1;
            units += 1u;
        } else if ((*p & 0xE0u) == 0xC0u) {
            p += 2;
            units += 1u;
        } else if ((*p & 0xF0u) == 0xE0u) {
            p += 3;
            units += 1u;
        } else {
            p += 4;
            units += 2u;
        }
    }
    return units;
}

static inline void expect_hit(const QwPdfViewTextSnapshot *snap, const char *label,
                       double x, double y, uint32_t cluster, size_t caret,
                       int caret_after, int reversed) {
    QwPdfViewTextHit hit;
    QwError error;
    char message[160];
    QwStatus status;

    memset(&hit, 0x5A, sizeof(hit));
    qw_error_clear(&error);
    status = qw_pdf_view_text_hit_test(snap, x, y, &hit, &error);
    snprintf(message, sizeof(message), "%s: hit status", label);
    CHECK(status == QW_STATUS_OK, message);
    snprintf(message, sizeof(message), "%s: hit kind", label);
    CHECK(hit.kind == QW_PDF_VIEW_TEXT_HIT_CLUSTER, message);
    snprintf(message, sizeof(message), "%s: hit cluster %u vs %u", label,
             (unsigned)hit.cluster, (unsigned)cluster);
    CHECK(hit.cluster == cluster, message);
    snprintf(message, sizeof(message), "%s: caret %zu vs %zu", label, hit.caret_u16,
             caret);
    CHECK(hit.caret_u16 == caret, message);
    snprintf(message, sizeof(message), "%s: caret_after", label);
    CHECK(hit.caret_after == caret_after, message);
    snprintf(message, sizeof(message), "%s: reversed_direction", label);
    CHECK(hit.reversed_direction == reversed, message);
    snprintf(message, sizeof(message), "%s: struct_size", label);
    CHECK(hit.struct_size == sizeof(hit), message);
}

static inline void expect_hit_none(const QwPdfViewTextSnapshot *snap,
                            const char *label, double x, double y) {
    QwPdfViewTextHit hit;
    QwError error;
    char message[160];

    memset(&hit, 0x5A, sizeof(hit));
    qw_error_clear(&error);
    CHECK(qw_pdf_view_text_hit_test(snap, x, y, &hit, &error) == QW_STATUS_OK,
          label);
    snprintf(message, sizeof(message), "%s: kind NONE", label);
    CHECK(hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE, message);
    snprintf(message, sizeof(message), "%s: cluster NO_INDEX", label);
    CHECK(hit.cluster == QW_PDF_LAYOUT_NO_INDEX, message);
    snprintf(message, sizeof(message), "%s: line NO_INDEX", label);
    CHECK(hit.line == QW_PDF_LAYOUT_NO_INDEX, message);
    snprintf(message, sizeof(message), "%s: caret NO_OFFSET", label);
    CHECK(hit.caret_u16 == QW_PDF_VIEW_TEXT_NO_OFFSET, message);
}

static inline void check_quads(const QwPdfViewTextSelection *selection,
                        const QwPdfViewTextSnapshot *snap, const char *label) {
    size_t count = qw_pdf_view_text_selection_cluster_count(selection);
    size_t index;
    char message[160];

    snprintf(message, sizeof(message), "%s: quad count", label);
    CHECK(qw_pdf_view_text_selection_quad_count(selection) == count, message);
    for (index = 0u; index < count; ++index) {
        uint32_t id = qw_pdf_view_text_selection_cluster(selection, index);
        QwPdfLayoutQuad expected;
        QwPdfLayoutQuad actual;
        int corner;
        CHECK(qw_pdf_view_text_cluster_quad(snap, id, &expected) ==
                  QW_STATUS_OK,
              label);
        CHECK(qw_pdf_view_text_selection_quad(selection, index, &actual) ==
                  QW_STATUS_OK,
              label);
        for (corner = 0; corner < 4; ++corner) {
            snprintf(message, sizeof(message),
                     "%s: quad corner %d of selection %zu", label, corner,
                     index);
            CHECK(near(actual.corner[corner].x, expected.corner[corner].x,
                       1e-12) &&
                      near(actual.corner[corner].y, expected.corner[corner].y,
                           1e-12),
                  message);
        }
    }
}

static inline void expect_selection(const QwPdfViewTextSnapshot *snap,
                             const char *label, size_t anchor, size_t focus,
                             const uint32_t *ids, size_t count,
                             const char *text) {
    QwPdfViewTextSelection *selection = NULL;
    QwError error;
    char message[200];
    size_t index;
    size_t bytes = 0u;
    const char *copied;

    qw_error_clear(&error);
    snprintf(message, sizeof(message), "%s: select_logical status", label);
    CHECK(qw_pdf_view_text_select_logical(snap, anchor, focus, &selection,
                                          &error) == QW_STATUS_OK,
          message);
    if (selection == NULL) {
        snprintf(message, sizeof(message), "%s: selection is NULL", label);
        CHECK(0, message);
        return;
    }
    snprintf(message, sizeof(message), "%s: cluster_count %zu vs %zu", label,
             qw_pdf_view_text_selection_cluster_count(selection), count);
    CHECK(qw_pdf_view_text_selection_cluster_count(selection) == count,
          message);
    for (index = 0u; index < count; ++index) {
        snprintf(message, sizeof(message), "%s: cluster %zu", label, index);
        CHECK(qw_pdf_view_text_selection_cluster(selection, index) ==
                  ids[index],
              message);
    }
    copied = qw_pdf_view_text_selection_text(selection, &bytes);
    snprintf(message, sizeof(message), "%s: copy text", label);
    CHECK(strcmp(copied, text) == 0, message);
    CHECK(bytes == strlen(text), label);
    CHECK(qw_pdf_view_text_selection_utf16_units(selection) == utf16_len(text),
          label);
    CHECK(qw_pdf_view_text_selection_anchor_u16(selection) == anchor, label);
    CHECK(qw_pdf_view_text_selection_focus_u16(selection) == focus, label);
    CHECK(qw_pdf_view_text_selection_reversed(selection) ==
              (anchor > focus ? 1 : 0),
          label);
    check_quads(selection, snap, label);
    qw_pdf_view_text_selection_free(selection);
}

/* Runs select_logical(anchor, focus) and its mirror image (same clusters,
 * same text, reversed flag flipped). */
static inline void expect_selection_both(const QwPdfViewTextSnapshot *snap,
                                  const char *label, size_t anchor,
                                  size_t focus, const uint32_t *ids,
                                  size_t count, const char *text) {
    char mirror[200];
    expect_selection(snap, label, anchor, focus, ids, count, text);
    snprintf(mirror, sizeof(mirror), "%s/mirror", label);
    expect_selection(snap, mirror, focus, anchor, ids, count, text);
}

static inline void expect_norm_selection(const QwPdfViewTextSnapshot *snap,
                                  const char *label, size_t norm_anchor,
                                  size_t norm_focus, const uint32_t *ids,
                                  size_t count, const char *text,
                                  size_t start, size_t end) {
    QwPdfViewTextSelection *selection = NULL;
    QwError error;
    char message[200];
    size_t index;
    size_t bytes = 0u;
    const char *copied;

    qw_error_clear(&error);
    snprintf(message, sizeof(message), "%s: select_normalized status", label);
    CHECK(qw_pdf_view_text_select_normalized(snap, norm_anchor, norm_focus,
                                             &selection, &error) ==
              QW_STATUS_OK,
          message);
    if (selection == NULL) {
        CHECK(0, label);
        return;
    }
    snprintf(message, sizeof(message), "%s: cluster_count", label);
    CHECK(qw_pdf_view_text_selection_cluster_count(selection) == count,
          message);
    for (index = 0u; index < count; ++index) {
        snprintf(message, sizeof(message), "%s: cluster %zu", label, index);
        CHECK(qw_pdf_view_text_selection_cluster(selection, index) ==
                  ids[index],
              message);
    }
    copied = qw_pdf_view_text_selection_text(selection, &bytes);
    snprintf(message, sizeof(message), "%s: copy text [%s]", label, copied);
    CHECK(strcmp(copied, text) == 0, message);
    CHECK(bytes == strlen(text), label);
    snprintf(message, sizeof(message), "%s: start/end %zu/%zu vs %zu/%zu",
             label, qw_pdf_view_text_selection_start_u16(selection),
             qw_pdf_view_text_selection_end_u16(selection), start, end);
    CHECK(qw_pdf_view_text_selection_start_u16(selection) == start &&
              qw_pdf_view_text_selection_end_u16(selection) == end,
          message);
    CHECK(qw_pdf_view_text_selection_reversed(selection) ==
              (norm_anchor > norm_focus ? 1 : 0),
          label);
    check_quads(selection, snap, label);
    qw_pdf_view_text_selection_free(selection);
}

static inline void expect_search(const QwPdfViewTextSnapshot *snap, const char *label,
                          const char *query, size_t from, int found,
                          size_t start, size_t end) {
    int got_found = -1;
    size_t got_start = 0u;
    size_t got_end = 0u;
    QwError error;
    char message[200];
    QwStatus status;

    qw_error_clear(&error);
    status = qw_pdf_view_text_search(snap, query, from, &got_found, &got_start,
                                     &got_end, &error);
    snprintf(message, sizeof(message), "%s: search status (%s)", label,
             error.code);
    CHECK(status == QW_STATUS_OK, message);
    snprintf(message, sizeof(message), "%s: found %d vs %d", label, got_found,
             found);
    CHECK(got_found == found, message);
    if (found) {
        snprintf(message, sizeof(message), "%s: range [%zu,%zu) vs [%zu,%zu)",
                 label, got_start, got_end, start, end);
        CHECK(got_start == start && got_end == end, message);
    }
}

#endif /* QUIREWISE_PDF_VIEW_TEXT_TEST_UTIL_H */
