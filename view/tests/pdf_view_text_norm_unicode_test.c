/*
 * Direct tests for the opt-in Unicode NFKC case-fold search normalization.
 * Compiled together with src/pdf_view_text_norm.c and linked to the standalone
 * Quirewise::Unicode package; the normal public snapshot tests exercise the
 * end-to-end search path.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_view_text_internal.h"

static int g_checks;
static int g_failures;

#define CHECK(condition, label)                                               \
    do {                                                                      \
        g_checks++;                                                           \
        if (!(condition)) {                                                   \
            g_failures++;                                                     \
            fprintf(stderr, "FAIL(%s:%d): %s\n", __FILE__, __LINE__, label); \
        }                                                                     \
    } while (0)

static size_t utf16_to_utf8(const uint16_t *units, size_t count,
                            char *out, size_t capacity) {
    size_t index;
    size_t used = 0u;
    for (index = 0u; index < count; index++) {
        uint32_t scalar = units[index];
        if (scalar >= 0xD800u && scalar <= 0xDBFFu &&
            index + 1u < count && units[index + 1u] >= 0xDC00u &&
            units[index + 1u] <= 0xDFFFu) {
            scalar = 0x10000u + ((scalar - 0xD800u) << 10) +
                     (uint32_t)(units[index + 1u] - 0xDC00u);
            index++;
        }
        if (scalar < 0x80u && used + 1u < capacity) {
            out[used++] = (char)scalar;
        } else if (scalar < 0x800u && used + 2u < capacity) {
            out[used++] = (char)(0xC0u | (scalar >> 6));
            out[used++] = (char)(0x80u | (scalar & 0x3Fu));
        } else if (scalar < 0x10000u && used + 3u < capacity) {
            out[used++] = (char)(0xE0u | (scalar >> 12));
            out[used++] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
            out[used++] = (char)(0x80u | (scalar & 0x3Fu));
        } else if (used + 4u < capacity) {
            out[used++] = (char)(0xF0u | (scalar >> 18));
            out[used++] = (char)(0x80u | ((scalar >> 12) & 0x3Fu));
            out[used++] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
            out[used++] = (char)(0x80u | (scalar & 0x3Fu));
        }
    }
    if (used < capacity) {
        out[used] = '\0';
    }
    return used;
}

static void expect_query(const char *input, const char *expected,
                         const char *label) {
    uint16_t *units = NULL;
    size_t count = 0u;
    char actual[128];
    int status = qw_pdf_view_text_norm_query(input, &units, &count);
    CHECK(status == 1, label);
    if (status != 1) {
        free(units);
        return;
    }
    utf16_to_utf8(units, count, actual, sizeof(actual));
    if (strcmp(actual, expected) != 0) {
        fprintf(stderr, "FAIL(%s): got [%s] expected [%s]\n", label,
                actual, expected);
        g_failures++;
    }
    g_checks++;
    free(units);
}

static size_t atoms_of(const QwPdfViewTextAtom *atoms, size_t atom_count,
                       uint16_t *units, size_t units_capacity,
                       size_t *span_start, size_t *span_end) {
    uint16_t *out_units = NULL;
    size_t out_count = 0u;
    size_t *start = NULL;
    size_t *end = NULL;
    int ok = qw_pdf_view_text_norm_atoms(
        atoms, atom_count, &out_units, &out_count, &start, &end);
    CHECK(ok == 1, "atoms normalize succeeds");
    if (ok == 1 && out_count <= units_capacity) {
        memcpy(units, out_units, out_count * sizeof(uint16_t));
        memcpy(span_start, start, out_count * sizeof(size_t));
        memcpy(span_end, end, out_count * sizeof(size_t));
    }
    free(out_units);
    free(start);
    free(end);
    return ok == 1 ? out_count : 0u;
}

static void test_case_and_compat(void) {
    expect_query("Stra\xC3\x9F" "e", "strasse", "sharp s full casefold");
    expect_query("STRASSE", "strasse", "uppercase sharp s equivalent");
    expect_query("\xC3\x9F", "ss", "sharp s maps to two scalars");
    expect_query("\xEF\xBC\xA1\xEF\xBC\xA2\xEF\xBC\xA3\xEF\xBC\x91\xEF\xBC\x92",
                 "abc12", "fullwidth compatibility casefold");
    expect_query("\xEF\xAC\x83", "ffi", "compatibility ligature ffi");
    expect_query("\xC2\xB2", "2", "superscript two compatibility");
    expect_query("\xE2\x84\xAA", "k", "Kelvin sign compatibility");
    expect_query("\xE2\x84\xAB", "a", "Angstrom sign compatibility/diacritic");
    expect_query("\xEF\xB7\xBA",
                 "\xD8\xB5\xD9\x84\xD9\x89 \xD8\xA7\xD9\x84\xD9\x84\xD9\x87 "
                 "\xD8\xB9\xD9\x84\xD9\x8A\xD9\x87 \xD9\x88\xD8\xB3\xD9\x84"
                 "\xD9\x85",
                 "Arabic ligature expands with internal spaces");
    expect_query("\xC4\xB0", "i", "Turkish dotted I folds to i");
    expect_query("\xCE\x86\xCE\xBB\xCE\xBB\xCE\xBF", "\xCE\xAC\xCE\xBB\xCE\xBB\xCE\xBF",
                 "Greek accented uppercase casefold");
    expect_query("\xD0\x99", "\xD0\xB9", "Cyrillic short I casefold");

    /* Legacy optional-diacritic folding still applies to Latin-1 and marks. */
    expect_query("e\xCC\x81", "e", "combining acute removed");
    expect_query("\xC3\xA9", "e", "precomposed e acute folds to e");
    expect_query("\xC3\x89", "e", "uppercase E acute folds to e");
    expect_query("\xC3\x9C" "ber", "uber", "precomposed U diaeresis folds to u");
    expect_query("\xCE\xAC", "\xCE\xAC", "Greek precomposed accent kept");
}

static void test_whitespace_and_ignorables(void) {
    expect_query("A\xC2\xA0\xE2\x80\x83" "B ", "a b",
                 "Unicode whitespace collapses and trims trailing");
    expect_query("a\xE2\x80\x8B" "b", "ab", "ZWSP removed");
    expect_query("a\xC2\xAD" "b", "ab", "soft hyphen removed");
    expect_query("a\xCC\xB8" "b", "ab", "CGJ removed");
    expect_query("a\xEF\xB8\x8F" "b", "ab", "variation selector removed");
    {
        uint16_t *bad_units = NULL;
        size_t bad_count = 0u;
        CHECK(qw_pdf_view_text_norm_query("a\xFF", &bad_units,
                                          &bad_count) == -1,
              "invalid UTF-8 query rejected");
        CHECK(bad_units == NULL && bad_count == 0u,
              "invalid query leaves outputs empty");
        free(bad_units);
    }
}

static void test_spans(void) {
    static const QwPdfViewTextAtom fold_atoms[] = {
        {'s', 0u, 1u, 0u},
        {0x00DFu, 1u, 2u, 0u},
        {'s', 2u, 3u, 0u},
    };
    static const QwPdfViewTextAtom ligature_atoms[] = {
        {0xFB03u, 5u, 6u, 0u},
    };
    static const QwPdfViewTextAtom mark_atoms[] = {
        {'e', 0u, 1u, 0u},
        {0x0301u, 1u, 2u, 0u},
    };
    static const QwPdfViewTextAtom space_atoms[] = {
        {'a', 0u, 1u, 0u},
        {0x00A0u, 1u, 2u, 0u},
        {0x2003u, 2u, 3u, 0u},
        {'b', 3u, 4u, 0u},
    };
    static const QwPdfViewTextAtom hyphen_atoms[] = {
        {'-', 0u, 1u, 0u},
        {0u, 1u, 2u, 1u},
        {'x', 2u, 3u, 0u},
    };
    uint16_t units[16];
    size_t start[16];
    size_t end[16];
    size_t count;

    count = atoms_of(fold_atoms, 3u, units, 16u, start, end);
    CHECK(count == 4u && units[0] == 's' && units[1] == 's' &&
              units[2] == 's' && units[3] == 's',
          "sharp s expands to two s units");
    CHECK(count == 4u && start[0] == 0u && end[0] == 1u &&
              start[1] == 1u && end[1] == 2u &&
              start[2] == 1u && end[2] == 2u &&
              start[3] == 2u && end[3] == 3u,
          "expanded units keep source spans");

    count = atoms_of(ligature_atoms, 1u, units, 16u, start, end);
    CHECK(count == 3u && units[0] == 'f' && units[1] == 'f' &&
              units[2] == 'i',
          "ligature expands to ffi");
    CHECK(count == 3u && start[0] == 5u && end[0] == 6u &&
              start[1] == 5u && end[1] == 6u &&
              start[2] == 5u && end[2] == 6u,
          "ligature unit spans cover source cluster");

    count = atoms_of(mark_atoms, 2u, units, 16u, start, end);
    CHECK(count == 1u && units[0] == 'e' && start[0] == 0u && end[0] == 1u,
          "combining mark dropped without widening remaining span");

    count = atoms_of(space_atoms, 4u, units, 16u, start, end);
    CHECK(count == 3u && units[0] == 'a' && units[1] == ' ' &&
              units[2] == 'b',
          "whitespace run collapses to one space");
    CHECK(count == 3u && start[1] == 1u && end[1] == 3u,
          "collapsed space spans whole whitespace run");

    count = atoms_of(hyphen_atoms, 3u, units, 16u, start, end);
    CHECK(count == 1u && units[0] == 'x' && start[0] == 2u && end[0] == 3u,
          "line-final hyphen and break removed");
}

int main(void) {
    test_case_and_compat();
    test_whitespace_and_ignorables();
    test_spans();
    printf("view text norm unicode: %d checks, %d failures\n", g_checks,
           g_failures);
    return g_failures == 0 ? 0 : 1;
}
