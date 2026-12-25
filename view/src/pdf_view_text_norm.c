/*
 * Search normalization for the K4 text snapshot: whitespace collapse,
 * optional diacritic folding, zero-width removal, compatibility ligature
 * expansion, simple case folding and line-break hyphen joining, with a
 * logical UTF-16 span for every produced unit. See pdf_view_semantic.h for
 * the published rules.
 */

#include "pdf_view_text_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct T12Emit {
    uint16_t *units;
    size_t count;
    size_t capacity;
    size_t *span_start;
    size_t *span_end;
} T12Emit;

static int t12_emit_reserve(T12Emit *emit, size_t extra, int with_spans) {
    size_t needed = emit->count + extra;
    size_t capacity = emit->capacity;
    uint16_t *units;
    size_t *start = NULL;
    size_t *end = NULL;
    if (needed <= capacity) {
        return 1;
    }
    if (capacity == 0u) {
        capacity = 32u;
    }
    while (capacity < needed) {
        if (capacity > ((size_t)-1) / 2u) {
            return 0;
        }
        capacity *= 2u;
    }
    units = (uint16_t *)realloc(emit->units, capacity * sizeof(*units));
    if (units == NULL) {
        return 0;
    }
    emit->units = units;
    if (with_spans) {
        start = (size_t *)realloc(emit->span_start,
                                  capacity * sizeof(*start));
        if (start == NULL) {
            return 0;
        }
        emit->span_start = start;
        end = (size_t *)realloc(emit->span_end, capacity * sizeof(*end));
        if (end == NULL) {
            return 0;
        }
        emit->span_end = end;
    }
    emit->capacity = capacity;
    return 1;
}

static int t12_emit_scalar(T12Emit *emit, uint32_t scalar, size_t span_start,
                           size_t span_end, int with_spans) {
    size_t needed = scalar > 0xFFFFu ? 2u : 1u;
    if (!t12_emit_reserve(emit, needed, with_spans)) {
        return 0;
    }
    if (scalar > 0xFFFFu) {
        uint32_t value = scalar - 0x10000u;
        emit->units[emit->count] = (uint16_t)(0xD800u + (value >> 10));
        emit->units[emit->count + 1u] = (uint16_t)(0xDC00u + (value & 0x3FFu));
    } else {
        emit->units[emit->count] = (uint16_t)scalar;
    }
    if (with_spans) {
        emit->span_start[emit->count] = span_start;
        emit->span_end[emit->count] = span_end;
        if (needed == 2u) {
            emit->span_start[emit->count + 1u] = span_start;
            emit->span_end[emit->count + 1u] = span_end;
        }
    }
    emit->count += needed;
    return 1;
}

static int t12_in_ranges(uint32_t scalar, const uint32_t *ranges,
                         size_t count) {
    size_t index;
    for (index = 0u; index < count; ++index) {
        if (scalar >= ranges[index * 2u] && scalar <= ranges[index * 2u + 1u]) {
            return 1;
        }
    }
    return 0;
}

static int t12_is_whitespace(uint32_t scalar) {
    static const uint32_t ranges[] = {
        0x0009u, 0x000Du, 0x0020u, 0x0020u, 0x0085u, 0x0085u, 0x00A0u, 0x00A0u,
        0x1680u, 0x1680u, 0x2000u, 0x200Au, 0x2028u, 0x2029u, 0x202Fu, 0x202Fu,
        0x205Fu, 0x205Fu, 0x3000u, 0x3000u
    };
    return t12_in_ranges(scalar, ranges,
                         sizeof(ranges) / (2u * sizeof(ranges[0])));
}

/* Optional diacritics, zero-width formatting characters and variation
 * selectors: removed from the search form. Indic vowel signs and other
 * script-significant marks are deliberately not listed. */
static int t12_is_ignorable(uint32_t scalar) {
    static const uint32_t ranges[] = {
        0x00ADu, 0x00ADu, /* soft hyphen */
        0x034Fu, 0x034Fu, /* combining grapheme joiner */
        0x180Eu, 0x180Eu, /* Mongolian vowel separator */
        0x200Bu, 0x200Du, /* ZWSP, ZWNJ, ZWJ */
        0x2060u, 0x2060u, /* word joiner */
        0xFEFFu, 0xFEFFu, /* zero width no-break space / BOM */
        0x0300u, 0x036Fu, /* combining diacritical marks */
        0x0483u, 0x0489u, /* Cyrillic combining marks */
        0x0591u, 0x05BDu, 0x05BFu, 0x05BFu, 0x05C1u, 0x05C2u,
        0x05C4u, 0x05C5u, 0x05C7u, 0x05C7u, /* Hebrew points */
        0x0610u, 0x061Au, 0x064Bu, 0x065Fu, 0x0670u, 0x0670u,
        0x06D6u, 0x06DCu, 0x06DFu, 0x06E4u, 0x06E7u, 0x06E8u,
        0x06EAu, 0x06EDu, 0x0711u, 0x0711u, 0x0730u, 0x074Au,
        0x07A6u, 0x07B0u, 0x07EBu, 0x07F3u, 0x0816u, 0x0819u,
        0x081Bu, 0x0823u, 0x0825u, 0x0827u, 0x0829u, 0x082Du,
        0x0859u, 0x085Bu, 0x08D3u, 0x08E1u, 0x08E3u, 0x08FFu,
        0x1AB0u, 0x1AFFu, 0x1DC0u, 0x1DFFu, 0x20D0u, 0x20FFu,
        0xFE00u, 0xFE0Fu, 0xFE20u, 0xFE2Fu, 0xE0100u, 0xE01EFu
    };
    return t12_in_ranges(scalar, ranges,
                         sizeof(ranges) / (2u * sizeof(ranges[0])));
}

static uint32_t t12_fold_case(uint32_t scalar) {
    if (scalar >= 'A' && scalar <= 'Z') {
        return scalar + 0x20u;
    }
    if (scalar >= 0x00C0u && scalar <= 0x00DEu && scalar != 0x00D7u) {
        return scalar + 0x20u;
    }
    if (scalar >= 0x0391u && scalar <= 0x03A9u && scalar != 0x03A2u) {
        return scalar + 0x20u;
    }
    if (scalar == 0x03C2u) {
        return 0x03C3u;
    }
    if (scalar >= 0x0410u && scalar <= 0x042Fu) {
        return scalar + 0x20u;
    }
    if (scalar >= 0x0400u && scalar <= 0x040Fu) {
        return scalar + 0x50u;
    }
    return scalar;
}

/* Expands compatibility ligatures, folds common precomposed Latin-1 letters
 * to their base letter and applies simple case folding. Returns 1..4
 * scalars. */
static size_t t12_fold(uint32_t scalar, uint32_t out[4]) {
    switch (scalar) {
    case 0xFB00u: out[0] = 'f'; out[1] = 'f'; return 2u;
    case 0xFB01u: out[0] = 'f'; out[1] = 'i'; return 2u;
    case 0xFB02u: out[0] = 'f'; out[1] = 'l'; return 2u;
    case 0xFB03u: out[0] = 'f'; out[1] = 'f'; out[2] = 'i'; return 3u;
    case 0xFB04u: out[0] = 'f'; out[1] = 'f'; out[2] = 'l'; return 3u;
    case 0xFB05u: out[0] = 's'; out[1] = 't'; return 2u;
    case 0xFB06u: out[0] = 's'; out[1] = 't'; return 2u;
    case 0x0132u:
    case 0x0133u: out[0] = 'i'; out[1] = 'j'; return 2u;
    default:
        break;
    }
    if (scalar >= 0x00C0u && scalar <= 0x00C5u) { out[0] = 'a'; return 1u; }
    if (scalar == 0x00C7u) { out[0] = 'c'; return 1u; }
    if (scalar >= 0x00C8u && scalar <= 0x00CBu) { out[0] = 'e'; return 1u; }
    if (scalar >= 0x00CCu && scalar <= 0x00CFu) { out[0] = 'i'; return 1u; }
    if (scalar == 0x00D1u) { out[0] = 'n'; return 1u; }
    if (scalar >= 0x00D2u && scalar <= 0x00D6u) { out[0] = 'o'; return 1u; }
    if (scalar >= 0x00D9u && scalar <= 0x00DCu) { out[0] = 'u'; return 1u; }
    if (scalar == 0x00DDu) { out[0] = 'y'; return 1u; }
    if (scalar >= 0x00E0u && scalar <= 0x00E5u) { out[0] = 'a'; return 1u; }
    if (scalar == 0x00E7u) { out[0] = 'c'; return 1u; }
    if (scalar >= 0x00E8u && scalar <= 0x00EBu) { out[0] = 'e'; return 1u; }
    if (scalar >= 0x00ECu && scalar <= 0x00EFu) { out[0] = 'i'; return 1u; }
    if (scalar == 0x00F1u) { out[0] = 'n'; return 1u; }
    if (scalar >= 0x00F2u && scalar <= 0x00F6u) { out[0] = 'o'; return 1u; }
    if (scalar >= 0x00F9u && scalar <= 0x00FCu) { out[0] = 'u'; return 1u; }
    if (scalar == 0x00FDu || scalar == 0x00FFu) { out[0] = 'y'; return 1u; }
    out[0] = t12_fold_case(scalar);
    return 1u;
}

static int t12_emit_space(T12Emit *emit, int with_spans, int *pending,
                          size_t *pending_start, size_t *pending_end) {
    if (!*pending) {
        return 1;
    }
    if (!t12_emit_scalar(emit, 0x20u, *pending_start, *pending_end,
                         with_spans)) {
        return 0;
    }
    *pending = 0;
    return 1;
}

static int t12_normalize_atoms(const QwPdfViewTextAtom *atoms,
                               size_t atom_count, uint16_t **out_units,
                               size_t *out_u16, size_t **out_span_start,
                               size_t **out_span_end) {
    T12Emit emit;
    int with_spans = out_span_start != NULL && out_span_end != NULL;
    int pending = 0;
    int remove_next_line_break = 0;
    size_t pending_start = 0u;
    size_t pending_end = 0u;
    size_t index;

    memset(&emit, 0, sizeof(emit));
    for (index = 0u; index < atom_count; ++index) {
        const QwPdfViewTextAtom *atom = &atoms[index];
        uint32_t folded[4];
        size_t folded_count;
        size_t part;

        if (atom->is_line_break) {
            if (remove_next_line_break) {
                remove_next_line_break = 0;
                continue;
            }
            if (!pending) {
                pending = 1;
                pending_start = atom->span_start;
                pending_end = atom->span_end;
            } else {
                pending_end = atom->span_end;
            }
            continue;
        }
        if ((atom->scalar == 0x002Du || atom->scalar == 0x2010u) &&
            index + 1u < atom_count && atoms[index + 1u].is_line_break) {
            remove_next_line_break = 1;
            continue;
        }
        if (t12_is_ignorable(atom->scalar)) {
            continue;
        }
        if (t12_is_whitespace(atom->scalar)) {
            if (!pending) {
                pending = 1;
                pending_start = atom->span_start;
                pending_end = atom->span_end;
            } else {
                pending_end = atom->span_end;
            }
            continue;
        }
        if (!t12_emit_space(&emit, with_spans, &pending, &pending_start,
                            &pending_end)) {
            goto fail;
        }
        folded_count = t12_fold(atom->scalar, folded);
        for (part = 0u; part < folded_count; ++part) {
            if (!t12_emit_scalar(&emit, folded[part], atom->span_start,
                                 atom->span_end, with_spans)) {
                goto fail;
            }
        }
    }
    /* Trailing whitespace is dropped. */
    *out_units = emit.units;
    *out_u16 = emit.count;
    if (with_spans) {
        *out_span_start = emit.span_start;
        *out_span_end = emit.span_end;
    } else {
        if (out_span_start != NULL) {
            *out_span_start = NULL;
        }
        if (out_span_end != NULL) {
            *out_span_end = NULL;
        }
    }
    return 1;

fail:
    free(emit.units);
    free(emit.span_start);
    free(emit.span_end);
    return 0;
}

int qw_pdf_view_text_norm_atoms(const QwPdfViewTextAtom *atoms,
                                size_t atom_count, uint16_t **out_units,
                                size_t *out_u16, size_t **out_span_start,
                                size_t **out_span_end) {
    *out_units = NULL;
    *out_u16 = 0u;
    if (out_span_start != NULL) {
        *out_span_start = NULL;
    }
    if (out_span_end != NULL) {
        *out_span_end = NULL;
    }
    if (atom_count == 0u) {
        return 1;
    }
    return t12_normalize_atoms(atoms, atom_count, out_units, out_u16,
                               out_span_start, out_span_end);
}

/* Strict UTF-8 decoder: returns the scalar and advances *offset, or returns 0
 * for an invalid, overlong, surrogate or truncated sequence. */
static int t12_utf8_next(const uint8_t *bytes, size_t size, size_t *offset,
                         uint32_t *out_scalar) {
    size_t pos = *offset;
    uint8_t first;
    uint32_t scalar;
    size_t extra;
    size_t index;

    if (pos >= size) {
        return 0;
    }
    first = bytes[pos];
    if (first < 0x80u) {
        *out_scalar = first;
        *offset = pos + 1u;
        return 1;
    }
    if ((first & 0xE0u) == 0xC0u) {
        scalar = (uint32_t)(first & 0x1Fu);
        extra = 1u;
        if (scalar < 2u) {
            return 0;
        }
    } else if ((first & 0xF0u) == 0xE0u) {
        scalar = (uint32_t)(first & 0x0Fu);
        extra = 2u;
    } else if ((first & 0xF8u) == 0xF0u) {
        scalar = (uint32_t)(first & 0x07u);
        extra = 3u;
    } else {
        return 0;
    }
    if (pos + extra >= size) {
        return 0;
    }
    for (index = 1u; index <= extra; ++index) {
        uint8_t byte = bytes[pos + index];
        if ((byte & 0xC0u) != 0x80u) {
            return 0;
        }
        scalar = (scalar << 6) | (uint32_t)(byte & 0x3Fu);
    }
    if ((extra == 2u && scalar < 0x800u) ||
        (extra == 3u && scalar < 0x10000u) || scalar > 0x10FFFFu ||
        (scalar >= 0xD800u && scalar <= 0xDFFFu)) {
        return 0;
    }
    *out_scalar = scalar;
    *offset = pos + extra + 1u;
    return 1;
}

int qw_pdf_view_text_norm_query(const char *query, uint16_t **out_units,
                                size_t *out_u16) {
    QwPdfViewTextAtom *atoms = NULL;
    size_t length;
    size_t offset = 0u;
    size_t count = 0u;
    int status;

    *out_units = NULL;
    *out_u16 = 0u;
    if (query == NULL) {
        return -1;
    }
    length = strlen(query);
    if (length == 0u) {
        return 1;
    }
    atoms = (QwPdfViewTextAtom *)malloc(length * sizeof(*atoms));
    if (atoms == NULL) {
        return 0;
    }
    while (offset < length) {
        uint32_t scalar = 0u;
        if (!t12_utf8_next((const uint8_t *)query, length, &offset, &scalar)) {
            free(atoms);
            return -1;
        }
        if (count >= length) {
            free(atoms);
            return -1;
        }
        memset(&atoms[count], 0, sizeof(atoms[count]));
        atoms[count].scalar = scalar;
        count++;
    }
    status = t12_normalize_atoms(atoms, count, out_units, out_u16, NULL, NULL);
    free(atoms);
    return status;
}
