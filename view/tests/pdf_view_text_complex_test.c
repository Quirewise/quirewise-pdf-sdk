/*
 * K4 complex-text reader interaction tests: ligature/combining clusters,
 * /ActualText (including glyphless SEMANTIC_ONLY cells), RTL logical order,
 * four-byte scalars and the unmapped-code page.
 */

#include "pdf_view_text_test_util.h"

/* ----------------------------------------------------- complex text --- */

static void expect_copy_case(const QwPdfViewTextSnapshot *snap,
                             const char *label, size_t start, size_t end,
                             const uint32_t *ids, size_t count,
                             const char *text) {
    expect_selection_both(snap, label, start, end, ids, count, text);
}

static void test_complex(void) {
    QwPdfViewDoc *doc;
    QwPdfViewTextSnapshot *snap;
    QwPdfViewTextSnapshotInfo info;
    size_t bytes = 0u;
    size_t start = 0u;
    size_t end = 0u;

    /* Latin ligatures: partial ranges expand to the whole ligature cluster */
    doc = open_fixture("interaction", "t10_ligature_latin.pdf");
    CHECK(doc != NULL, "complex-ligature opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-ligature snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 4u, "ligature 4 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "fiffififfi") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 10u,
                  "ligature source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "fiffififfi") == 0,
                  "ligature normalized");
            expect_copy_case(snap, "ligature [1,2)", 1u, 2u, IDS(0u), 1u, "fi");
            expect_copy_case(snap, "ligature [2,5)", 2u, 5u, IDS(1u), 1u,
                             "ffi");
            expect_copy_case(snap, "ligature [0,5)", 0u, 5u, IDS(0u, 1u), 2u,
                             "fiffi");
            expect_copy_case(snap, "ligature [5,10)", 5u, 10u, IDS(2u, 3u),
                             2u, "fiffi");
            expect_hit(snap, "ligature c0 center", 13.6, 56.0, 0u, 2u, 1, 0);
            expect_hit(snap, "ligature c1 center", 22.6, 56.0, 1u, 5u, 1, 0);
            expect_search(snap, "ligature search fi", "fi", 0u, 1, 0u, 2u);
            expect_search(snap, "ligature search fi next", "fi", 2u, 1, 3u,
                          5u);
            expect_norm_selection(snap, "ligature norm fi", 0u, 2u, IDS(0u),
                                  1u, "fi", 0u, 2u);
            expect_norm_selection(snap, "ligature norm ffi", 2u, 5u, IDS(1u),
                                  1u, "ffi", 2u, 5u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* combining marks: base + marks are one cluster, marks fold away in search */
    doc = open_fixture("interaction", "t10_combining_acute.pdf");
    CHECK(doc != NULL, "complex-combining opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-combining snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 2u, "combining 2 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "e\xCC\x81\xCC\xA7x") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 4u,
                  "combining source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "ex") == 0 &&
                      qw_pdf_view_text_normalized_utf16_units(snap) == 2u,
                  "combining normalized");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 0u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 0u && end == 3u,
                  "combining c0 range");
            expect_copy_case(snap, "combining [1,2)", 1u, 2u, IDS(0u), 1u,
                             "e\xCC\x81\xCC\xA7");
            expect_copy_case(snap, "combining [0,3)", 0u, 3u, IDS(0u), 1u,
                             "e\xCC\x81\xCC\xA7");
            expect_copy_case(snap, "combining [3,4)", 3u, 4u, IDS(1u), 1u,
                             "x");
            expect_copy_case(snap, "combining [0,4)", 0u, 4u, IDS(0u, 1u), 2u,
                             "e\xCC\x81\xCC\xA7x");
            expect_hit(snap, "combining c0 center", 13.0, 66.0, 0u, 3u, 1, 0);
            expect_hit(snap, "combining c1 center", 19.0, 66.0, 1u, 4u, 1, 0);
            expect_search(snap, "combining search ex", "ex", 0u, 1, 0u, 2u);
            expect_search(snap, "combining search e", "e", 0u, 1, 0u, 1u);
            expect_norm_selection(snap, "combining norm ex", 0u, 2u,
                                  IDS(0u, 1u), 2u, "e\xCC\x81\xCC\xA7x", 0u,
                                  4u);
            expect_norm_selection(snap, "combining norm e", 0u, 1u, IDS(0u),
                                  1u, "e\xCC\x81\xCC\xA7", 0u, 3u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* Arabic RTL: logical order, RTL caret sides, harakat stripped in search */
    doc = open_fixture("interaction", "t10_arabic_rtl.pdf");
    CHECK(doc != NULL, "complex-arabic opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-arabic snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 5u, "arabic 5 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "سَلام ب") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 7u,
                  "arabic source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "سلام ب") == 0 &&
                      qw_pdf_view_text_normalized_utf16_units(snap) == 6u,
                  "arabic normalized");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 4u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 0u && end == 2u,
                  "arabic c4 range");
            expect_copy_case(snap, "arabic [0,2)", 0u, 2u, IDS(4u), 1u,
                             "سَ");
            expect_copy_case(snap, "arabic [0,7)", 0u, 7u,
                             IDS(4u, 3u, 2u, 1u, 0u), 5u, "سَلام ب");
            expect_copy_case(snap, "arabic [2,4)", 2u, 4u, IDS(3u), 1u, "لا");
            expect_copy_case(snap, "arabic space [5,6)", 5u, 6u, IDS(1u), 1u,
                             " ");
            expect_copy_case(snap, "arabic [6,7)", 6u, 7u, IDS(0u), 1u, "ب");
            expect_copy_case(snap, "arabic [0,1)", 0u, 1u, IDS(4u), 1u,
                             "سَ");
            expect_hit(snap, "arabic c4 center (RTL)", 51.196, 56.0, 4u, 0u,
                       0, 1);
            expect_hit(snap, "arabic c0 center (RTL)", 13.6, 56.0, 0u, 6u, 0,
                       1);
            expect_hit(snap, "arabic space center (RTL)", 19.198, 56.0, 1u,
                       5u, 0, 1);
            expect_hit(snap, "arabic c4 left half", 48.196, 56.0, 4u, 2u, 1,
                       1);
            expect_hit(snap, "arabic c4 right half", 54.196, 56.0, 4u, 0u, 0,
                       1);
            /* visual c0/c1 boundary: the cluster starting at the caret wins */
            expect_hit(snap, "arabic c0/c1 boundary", 17.2, 56.0, 0u, 6u, 0,
                       1);
            expect_hit(snap, "arabic c3/c4 boundary", 45.196, 56.0, 3u, 2u,
                       0, 1);
            expect_search(snap, "arabic search سلام", "سلام", 0u, 1, 0u, 4u);
            expect_search(snap, "arabic search سَلام", "سَلام", 0u, 1, 0u, 4u);
            expect_norm_selection(snap, "arabic norm سلام", 0u, 4u,
                                  IDS(4u, 3u, 2u), 3u, "سَلام", 0u, 5u);
            expect_norm_selection(snap, "arabic norm ب", 5u, 6u, IDS(0u), 1u,
                                  "ب", 6u, 7u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* Hebrew + digits: digits stay LTR inside the RTL run */
    doc = open_fixture("interaction", "t10_hebrew_digits.pdf");
    CHECK(doc != NULL, "complex-hebrew opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-hebrew snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 8u, "hebrew 8 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "שלום 123") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 8u,
                  "hebrew source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "שלום 123") == 0,
                  "hebrew normalized");
            expect_copy_case(snap, "hebrew [0,4)", 0u, 4u,
                             IDS(7u, 6u, 5u, 4u), 4u, "שלום");
            expect_copy_case(snap, "hebrew [5,8)", 5u, 8u, IDS(0u, 1u, 2u), 3u,
                             "123");
            expect_copy_case(snap, "hebrew [4,5)", 4u, 5u, IDS(3u), 1u, " ");
            expect_copy_case(snap, "hebrew [0,8)", 0u, 8u,
                             IDS(7u, 6u, 5u, 4u, 3u, 0u, 1u, 2u), 8u,
                             "שלום 123");
            expect_copy_case(snap, "hebrew [6,7)", 6u, 7u, IDS(1u), 1u, "2");
            expect_hit(snap, "hebrew digit c0 center", 13.0, 56.0, 0u, 6u, 1,
                       0);
            expect_hit(snap, "hebrew c7 center (RTL)", 57.196, 56.0, 7u, 0u,
                       0, 1);
            expect_search(snap, "hebrew search 123", "123", 0u, 1, 5u, 8u);
            expect_search(snap, "hebrew search שלום", "שלום", 0u, 1, 0u, 4u);
            expect_norm_selection(snap, "hebrew norm 123", 5u, 8u,
                                  IDS(0u, 1u, 2u), 3u, "123", 5u, 8u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* Latin + Hebrew island */
    doc = open_fixture("interaction", "t10_latin_hebrew.pdf");
    CHECK(doc != NULL, "complex-latin-hebrew opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-latin-hebrew snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 8u, "latin-hebrew 8 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "abc שלום") == 0,
                  "latin-hebrew source");
            expect_copy_case(snap, "latin-hebrew [0,4)", 0u, 4u,
                             IDS(0u, 1u, 2u, 3u), 4u, "abc ");
            expect_copy_case(snap, "latin-hebrew [4,8)", 4u, 8u,
                             IDS(7u, 6u, 5u, 4u), 4u, "שלום");
            expect_copy_case(snap, "latin-hebrew [0,8)", 0u, 8u,
                             IDS(0u, 1u, 2u, 3u, 7u, 6u, 5u, 4u), 8u,
                             "abc שלום");
            expect_copy_case(snap, "latin-hebrew [5,7)", 5u, 7u, IDS(6u, 5u),
                             2u, "לו");
            expect_copy_case(snap, "latin-hebrew [3,4)", 3u, 4u, IDS(3u), 1u,
                             " ");
            expect_search(snap, "latin-hebrew search abc", "abc", 0u, 1, 0u,
                          3u);
            expect_search(snap, "latin-hebrew search שלום", "שלום", 0u, 1,
                          4u, 8u);
            expect_norm_selection(snap, "latin-hebrew norm abc", 0u, 3u,
                                  IDS(0u, 1u, 2u), 3u, "abc", 0u, 3u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* Devanagari: pre-base vowel reordered logically, kept in search */
    doc = open_fixture("interaction", "t10_devanagari.pdf");
    CHECK(doc != NULL, "complex-devanagari opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-devanagari snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 3u, "devanagari 3 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "किता") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 4u,
                  "devanagari source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "किता") == 0 &&
                      qw_pdf_view_text_normalized_utf16_units(snap) == 4u,
                  "devanagari normalized");
            expect_copy_case(snap, "devanagari [0,2)", 0u, 2u, IDS(1u, 0u),
                             2u, "कि");
            expect_copy_case(snap, "devanagari [1,2)", 1u, 2u, IDS(0u), 1u,
                             "ि");
            expect_copy_case(snap, "devanagari [2,4)", 2u, 4u, IDS(2u), 1u,
                             "ता");
            expect_copy_case(snap, "devanagari [0,4)", 0u, 4u,
                             IDS(1u, 0u, 2u), 3u, "किता");
            expect_hit(snap, "devanagari c0 center", 11.8, 56.0, 0u, 2u, 1,
                       0);
            expect_hit(snap, "devanagari c1 center", 17.2, 56.0, 1u, 1u, 1,
                       0);
            expect_hit(snap, "devanagari c2 center", 26.8, 56.0, 2u, 4u, 1,
                       0);
            expect_search(snap, "devanagari search कि", "कि", 0u, 1, 0u, 2u);
            expect_norm_selection(snap, "devanagari norm कि", 0u, 2u,
                                  IDS(1u, 0u), 2u, "कि", 0u, 2u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* four-byte scalars + variation selector + surrogate pairs */
    doc = open_fixture("interaction", "t10_extb_nobmp.pdf");
    CHECK(doc != NULL, "complex-extb opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-extb snapshot");
        if (snap != NULL) {
            static const char *full = "A\xF0\xA0\x80\x80\xEF\xB8\x81"
                                      "B\xF0\x9F\x98\x80";
            static const char *c1text = "\xF0\xA0\x80\x80\xEF\xB8\x81";
            static const char *emoji = "\xF0\x9F\x98\x80";
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 4u, "extb 4 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), full) ==
                          0 &&
                      bytes == 13u &&
                      qw_pdf_view_text_source_utf16_units(snap) == 7u,
                  "extb source bytes/units");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "a\xF0\xA0\x80\x80" "b\xF0\x9F\x98\x80") == 0 &&
                      bytes == 10u &&
                      qw_pdf_view_text_normalized_utf16_units(snap) == 6u,
                  "extb normalized");
            CHECK(qw_pdf_view_text_cluster_u16_range(snap, 1u, &start, &end) ==
                          QW_STATUS_OK &&
                      start == 1u && end == 4u,
                  "extb c1 range spans a surrogate pair");
            CHECK(qw_pdf_view_text_cluster_byte_range(snap, 1u, &start,
                                                      &end) == QW_STATUS_OK &&
                      start == 1u && end == 8u,
                  "extb c1 byte range");
            expect_copy_case(snap, "extb [0,1)", 0u, 1u, IDS(0u), 1u, "A");
            expect_copy_case(snap, "extb [1,4)", 1u, 4u, IDS(1u), 1u, c1text);
            expect_copy_case(snap, "extb [2,4)", 2u, 4u, IDS(1u), 1u, c1text);
            expect_copy_case(snap, "extb [5,7)", 5u, 7u, IDS(3u), 1u, emoji);
            expect_copy_case(snap, "extb [6,7)", 6u, 7u, IDS(3u), 1u, emoji);
            expect_copy_case(snap, "extb [0,7)", 0u, 7u,
                             IDS(0u, 1u, 2u, 3u), 4u, full);
            expect_hit(snap, "extb c1 center", 23.2, 56.0, 1u, 4u, 1, 0);
            expect_hit(snap, "extb c3 center", 42.4, 56.0, 3u, 7u, 1, 0);
            CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 4u, &start) ==
                          QW_STATUS_OK &&
                      start == 8u,
                  "extb u16 4 -> byte 8");
            CHECK(qw_pdf_view_text_source_u16_to_byte(snap, 2u, &start) ==
                          QW_STATUS_OK &&
                      start == 1u,
                  "extb u16 inside surrogate -> scalar start byte");
            CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 9u, &start) ==
                          QW_STATUS_OK &&
                      start == 5u,
                  "extb byte 9 -> u16 5 (emoji starts)");
            CHECK(qw_pdf_view_text_source_byte_to_u16(snap, 10u, &start) ==
                          QW_STATUS_OK &&
                      start == 5u,
                  "extb byte 10 inside emoji -> u16 5");
            expect_search(snap, "extb search b", "b", 0u, 1, 3u, 4u);
            expect_search(snap, "extb search emoji", emoji, 0u, 1, 4u, 6u);
            expect_search(snap, "extb search A", "A", 0u, 1, 0u, 1u);
            expect_norm_selection(snap, "extb norm b", 3u, 4u, IDS(2u), 1u,
                                  "B", 4u, 5u);
            expect_norm_selection(snap, "extb norm emoji", 4u, 6u, IDS(3u),
                                  1u, emoji, 5u, 7u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* /ActualText: multi-scalar clusters and a glyphless SEMANTIC_ONLY cell */
    doc = open_fixture("interaction", "t10_actualtext.pdf");
    CHECK(doc != NULL, "complex-actualtext opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-actualtext snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 6u, "actualtext 6 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes),
                         "AlphatwoHiNamedCD") == 0 &&
                      qw_pdf_view_text_source_utf16_units(snap) == 17u,
                  "actualtext source");
            CHECK(strcmp(qw_pdf_view_text_normalized_text(snap, &bytes),
                         "alphatwohinamedcd") == 0,
                  "actualtext normalized");
            expect_copy_case(snap, "actualtext [0,5)", 0u, 5u, IDS(0u), 1u,
                             "Alpha");
            expect_copy_case(snap, "actualtext [5,8)", 5u, 8u, IDS(1u), 1u,
                             "two");
            expect_copy_case(snap, "actualtext [8,9)", 8u, 9u, IDS(2u), 1u,
                             "Hi");
            expect_copy_case(snap, "actualtext [9,10)", 9u, 10u, IDS(2u), 1u,
                             "Hi");
            expect_copy_case(snap, "actualtext [10,15)", 10u, 15u, IDS(3u),
                             1u, "Named");
            expect_copy_case(snap, "actualtext [15,17)", 15u, 17u,
                             IDS(4u, 5u), 2u, "CD");
            expect_hit(snap, "actualtext semantic-only c2 center", 38.014,
                       66.0, 2u, 10u, 1, 0);
            expect_hit(snap, "actualtext semantic-only c2 left half", 36.0,
                       66.0, 2u, 8u, 0, 0);
            expect_hit(snap, "actualtext c0 center", 14.002, 66.0, 0u, 5u, 1,
                       0);
            expect_hit(snap, "actualtext c4 center", 55.012, 66.0, 4u, 16u,
                       1, 0);
            expect_search(snap, "actualtext search alpha", "alpha", 0u, 1, 0u,
                          5u);
            expect_search(snap, "actualtext search hi", "hi", 0u, 1, 8u, 10u);
            expect_search(snap, "actualtext search two", "two", 0u, 1, 5u,
                          8u);
            expect_norm_selection(snap, "actualtext norm alpha", 0u, 5u,
                                  IDS(0u), 1u, "Alpha", 0u, 5u);
            expect_norm_selection(snap, "actualtext norm hi", 8u, 10u,
                                  IDS(2u), 1u, "Hi", 8u, 10u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }

    /* unmapped codes: no invented text, clusters still hit */
    doc = open_fixture("interaction", "t10_unmapped.pdf");
    CHECK(doc != NULL, "complex-unmapped opens");
    if (doc != NULL) {
        snap = snapshot_of(doc);
        CHECK(snap != NULL, "complex-unmapped snapshot");
        if (snap != NULL) {
            qw_pdf_view_text_snapshot_info(snap, &info);
            CHECK(info.cluster_count == 2u, "unmapped 2 clusters");
            CHECK(strcmp(qw_pdf_view_text_source_text(snap, &bytes), "") ==
                          0 &&
                      bytes == 0u &&
                      qw_pdf_view_text_source_utf16_units(snap) == 0u &&
                      qw_pdf_view_text_normalized_utf16_units(snap) == 0u,
                  "unmapped empty text");
            expect_hit(snap, "unmapped c0 center", 16.0, 106.0, 0u, 0u, 1, 0);
            expect_selection(snap, "unmapped [0,0)", 0u, 0u, NULL, 0u, "");
            expect_search(snap, "unmapped search", "x", 0u, 0, 0u, 0u);
            qw_pdf_view_page_text_snapshot_free(snap);
        }
        qw_pdf_view_release(doc);
    }
}

int main(void) {
    test_complex();
    printf("view text complex interaction: %d checks, %d failures\n", g_checks,
           g_failures);
    return g_failures == 0 ? 0 : 1;
}
