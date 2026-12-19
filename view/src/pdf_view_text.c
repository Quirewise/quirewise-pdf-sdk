/*
 * K4 reader interaction: logical source text, cluster/UTF-8/UTF-16 mapping,
 * hit testing, selection/copy, search and search-normalized offset mapping.
 * The coordinate mapping helpers live in pdf_view_text_map.c; the snapshot
 * build itself is driven by pdf_view_semantic.c.
 */

#include "pdf_view_text_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define T12_POINT_EPS 1e-6
#define T12_DEGENERATE_EPS 1e-9
#define T12_DEGENERATE_TOL 0.05

typedef struct T12ClusterKey {
    uint32_t id;
    uint32_t logical;
} T12ClusterKey;

static QwStatus t12_set_error(QwError *error, QwStatus status,
                              const char *code, const char *message) {
    if (error != NULL) {
        qw_error_set(error, status, code, message);
    }
    return status;
}

static int t12_valid_scalar(uint32_t scalar) {
    return scalar != 0u && scalar <= 0x10FFFFu &&
           !(scalar >= 0xD800u && scalar <= 0xDFFFu);
}

static size_t t12_utf8_encode(uint32_t scalar, char *out) {
    if (scalar < 0x80u) {
        out[0] = (char)scalar;
        return 1u;
    }
    if (scalar < 0x800u) {
        out[0] = (char)(0xC0u | (scalar >> 6));
        out[1] = (char)(0x80u | (scalar & 0x3Fu));
        return 2u;
    }
    if (scalar < 0x10000u) {
        out[0] = (char)(0xE0u | (scalar >> 12));
        out[1] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (scalar & 0x3Fu));
        return 3u;
    }
    out[0] = (char)(0xF0u | (scalar >> 18));
    out[1] = (char)(0x80u | ((scalar >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((scalar >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (scalar & 0x3Fu));
    return 4u;
}

/* Strict UTF-8 decode of one scalar; returns bytes consumed, 0 on bad input. */
static size_t t12_utf8_decode(const char *text, size_t bytes, size_t offset,
                              uint32_t *out_scalar) {
    const uint8_t *data = (const uint8_t *)text;
    uint8_t first;
    uint32_t scalar;
    size_t extra;
    size_t index;

    if (offset >= bytes) {
        return 0u;
    }
    first = data[offset];
    if (first < 0x80u) {
        *out_scalar = first;
        return 1u;
    }
    if ((first & 0xE0u) == 0xC0u) {
        scalar = (uint32_t)(first & 0x1Fu);
        extra = 1u;
        if (scalar < 2u) {
            return 0u;
        }
    } else if ((first & 0xF0u) == 0xE0u) {
        scalar = (uint32_t)(first & 0x0Fu);
        extra = 2u;
    } else if ((first & 0xF8u) == 0xF0u) {
        scalar = (uint32_t)(first & 0x07u);
        extra = 3u;
    } else {
        return 0u;
    }
    if (offset + extra >= bytes) {
        return 0u;
    }
    for (index = 1u; index <= extra; ++index) {
        uint8_t byte = data[offset + index];
        if ((byte & 0xC0u) != 0x80u) {
            return 0u;
        }
        scalar = (scalar << 6) | (uint32_t)(byte & 0x3Fu);
    }
    if ((extra == 2u && scalar < 0x800u) ||
        (extra == 3u && scalar < 0x10000u) || scalar > 0x10FFFFu ||
        (scalar >= 0xD800u && scalar <= 0xDFFFu)) {
        return 0u;
    }
    *out_scalar = scalar;
    return extra + 1u;
}

static int t12_u16_to_byte(const char *text, size_t bytes, size_t total_u16,
                           size_t target_u16, size_t *out_byte) {
    size_t pos = 0u;
    size_t units = 0u;
    while (pos < bytes) {
        uint32_t scalar = 0u;
        size_t length = t12_utf8_decode(text, bytes, pos, &scalar);
        size_t scalar_units;
        if (length == 0u) {
            return 0;
        }
        scalar_units = scalar > 0xFFFFu ? 2u : 1u;
        if (target_u16 <= units) {
            *out_byte = pos;
            return 1;
        }
        if (target_u16 < units + scalar_units) {
            *out_byte = pos;
            return 1;
        }
        pos += length;
        units += scalar_units;
    }
    if (target_u16 == units && units == total_u16) {
        *out_byte = bytes;
        return 1;
    }
    return 0;
}

static int t12_byte_to_u16(const char *text, size_t bytes, size_t target_byte,
                           size_t *out_u16) {
    size_t pos = 0u;
    size_t units = 0u;
    while (pos < bytes) {
        uint32_t scalar = 0u;
        size_t length = t12_utf8_decode(text, bytes, pos, &scalar);
        if (length == 0u) {
            return 0;
        }
        if (target_byte < pos + length) {
            *out_u16 = units;
            return 1;
        }
        pos += length;
        units += scalar > 0xFFFFu ? 2u : 1u;
    }
    if (target_byte == bytes) {
        *out_u16 = units;
        return 1;
    }
    return 0;
}

static int t12_cluster_sort_compare(const void *left, const void *right) {
    const T12ClusterKey *a = (const T12ClusterKey *)left;
    const T12ClusterKey *b = (const T12ClusterKey *)right;
    if (a->logical != b->logical) {
        return a->logical < b->logical ? -1 : 1;
    }
    if (a->id != b->id) {
        return a->id < b->id ? -1 : 1;
    }
    return 0;
}

void qw_pdf_view_text_release(QwPdfViewTextSnapshot *snapshot) {
    if (snapshot == NULL) {
        return;
    }
    free(snapshot->source_text);
    free(snapshot->cluster_u16_start);
    free(snapshot->cluster_u16_end);
    free(snapshot->cluster_byte_start);
    free(snapshot->cluster_byte_end);
    free(snapshot->logical_clusters);
    free(snapshot->norm_units);
    free(snapshot->norm_text);
    free(snapshot->norm_span_start);
    free(snapshot->norm_span_end);
    snapshot->source_text = NULL;
    snapshot->cluster_u16_start = NULL;
    snapshot->cluster_u16_end = NULL;
    snapshot->cluster_byte_start = NULL;
    snapshot->cluster_byte_end = NULL;
    snapshot->logical_clusters = NULL;
    snapshot->norm_units = NULL;
    snapshot->norm_text = NULL;
    snapshot->norm_span_start = NULL;
    snapshot->norm_span_end = NULL;
    snapshot->source_bytes = 0u;
    snapshot->source_u16 = 0u;
    snapshot->logical_count = 0u;
    snapshot->norm_u16 = 0u;
    snapshot->norm_bytes = 0u;
    snapshot->text_reserved = 0u;
}

QwStatus qw_pdf_view_text_prepare(QwPdfViewTextSnapshot *snapshot,
                                  const QwPdfLayoutSnapshot *layout,
                                  QwError *error) {
    size_t cluster_count;
    size_t line_count;
    size_t max_source;
    size_t max_atoms;
    size_t pos_u16 = 0u;
    size_t pos_byte = 0u;
    size_t logical_used = 0u;
    size_t atom_count = 0u;
    size_t line;
    QwPdfViewTextAtom *atoms = NULL;
    T12ClusterKey *keys = NULL;
    int emitted_line = 0;
    int ok = 0;

    if (snapshot == NULL || error == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    snapshot->refinement = QW_PDF_VIEW_TEXT_REFINE_NONE;
    snapshot->text_reserved = 0u;
    if (layout == NULL || snapshot->info.cluster_count == 0u) {
        return QW_STATUS_OK;
    }
    cluster_count = snapshot->info.cluster_count;
    line_count = snapshot->line_count;
    max_source = (size_t)snapshot->info.char_count * 4u + line_count + 1u;
    max_atoms = (size_t)snapshot->info.char_count + line_count + 1u;

    snapshot->source_text = (char *)malloc(max_source);
    snapshot->cluster_u16_start =
        (size_t *)malloc(cluster_count * sizeof(size_t));
    snapshot->cluster_u16_end =
        (size_t *)malloc(cluster_count * sizeof(size_t));
    snapshot->cluster_byte_start =
        (size_t *)malloc(cluster_count * sizeof(size_t));
    snapshot->cluster_byte_end =
        (size_t *)malloc(cluster_count * sizeof(size_t));
    snapshot->logical_clusters =
        (uint32_t *)malloc(cluster_count * sizeof(uint32_t));
    keys = (T12ClusterKey *)malloc(cluster_count * sizeof(*keys));
    atoms = (QwPdfViewTextAtom *)malloc(max_atoms * sizeof(*atoms));
    if (snapshot->source_text == NULL ||
        snapshot->cluster_u16_start == NULL ||
        snapshot->cluster_u16_end == NULL ||
        snapshot->cluster_byte_start == NULL ||
        snapshot->cluster_byte_end == NULL ||
        snapshot->logical_clusters == NULL || keys == NULL || atoms == NULL) {
        goto done;
    }

    for (line = 0u; line < line_count; ++line) {
        size_t first = snapshot->line_cluster_first[line];
        size_t count = snapshot->lines[line].cluster_count;
        size_t index;
        int skip_line = snapshot->reading_order &&
                        snapshot->line_skip != NULL &&
                        snapshot->line_skip[line] != 0u;
        int emit_text = !skip_line;
        if (!snapshot->reading_order) {
            for (index = 0u; index < count; ++index) {
                uint32_t id = snapshot->line_clusters[first + index];
                const QwPdfLayoutCluster *cluster =
                    qw_pdf_layout_cluster(layout, id);
                if (cluster == NULL || id >= cluster_count) {
                    goto done;
                }
                keys[index].id = id;
                keys[index].logical = cluster->logical_index;
            }
            qsort(keys, count, sizeof(*keys), t12_cluster_sort_compare);
        }
        /* Reading-order mode separates reading-order lines (a table cell or
         * a column is its own line); geometry-only formula lines contribute
         * no characters and no line break, matching the reading-order text
         * streams. */
        if (!skip_line && (snapshot->reading_order ? emitted_line
                                                   : line > 0u)) {
            if (atom_count >= max_atoms) {
                goto done;
            }
            snapshot->source_text[pos_byte++] = '\n';
            atoms[atom_count].scalar = 0x000Au;
            atoms[atom_count].span_start = pos_u16;
            atoms[atom_count].span_end = pos_u16 + 1u;
            atoms[atom_count].is_line_break = 1u;
            atom_count++;
            pos_u16++;
        }
        if (snapshot->reading_order && !skip_line) {
            emitted_line = 1;
        }
        for (index = 0u; index < count; ++index) {
            uint32_t id = snapshot->reading_order
                              ? snapshot->line_clusters[first + index]
                              : keys[index].id;
            const QwPdfLayoutCluster *cluster =
                qw_pdf_layout_cluster(layout, id);
            const uint32_t *unicode;
            size_t scalar_index;
            size_t cluster_start_u16 = pos_u16;
            size_t cluster_start_byte = pos_byte;
            size_t atom_first = atom_count;

            if (cluster == NULL || id >= cluster_count) {
                goto done;
            }
            snapshot->logical_clusters[logical_used++] = id;
            unicode = qw_pdf_layout_unicode(layout, cluster->unicode_offset,
                                            cluster->unicode_count);
            for (scalar_index = 0u;
                 emit_text && unicode != NULL &&
                 scalar_index < cluster->unicode_count;
                 ++scalar_index) {
                char encoded[4];
                size_t written;
                uint32_t scalar = unicode[scalar_index];
                if (!t12_valid_scalar(scalar)) {
                    continue;
                }
                written = t12_utf8_encode(scalar, encoded);
                memcpy(snapshot->source_text + pos_byte, encoded, written);
                pos_byte += written;
                pos_u16 += scalar > 0xFFFFu ? 2u : 1u;
                if (atom_count >= max_atoms) {
                    goto done;
                }
                atoms[atom_count].scalar = scalar;
                atoms[atom_count].span_start = cluster_start_u16;
                atoms[atom_count].span_end = pos_u16;
                atoms[atom_count].is_line_break = 0u;
                atom_count++;
            }
            snapshot->cluster_u16_start[id] = cluster_start_u16;
            snapshot->cluster_u16_end[id] = pos_u16;
            snapshot->cluster_byte_start[id] = cluster_start_byte;
            snapshot->cluster_byte_end[id] = pos_byte;
            for (; atom_first < atom_count; ++atom_first) {
                atoms[atom_first].span_start = cluster_start_u16;
                atoms[atom_first].span_end = pos_u16;
            }
        }
    }
    if (logical_used != cluster_count) {
        goto done;
    }
    snapshot->logical_count = logical_used;
    snapshot->source_text[pos_byte] = '\0';
    snapshot->source_bytes = pos_byte;
    snapshot->source_u16 = pos_u16;

    if (!qw_pdf_view_text_norm_atoms(atoms, atom_count,
                                     &snapshot->norm_units, &snapshot->norm_u16,
                                     &snapshot->norm_span_start,
                                     &snapshot->norm_span_end)) {
        goto done;
    }
    if (snapshot->norm_u16 > 0u) {
        size_t unit;
        size_t byte = 0u;
        size_t max_norm_bytes = snapshot->norm_u16 * 4u + 1u;
        snapshot->norm_text = (char *)malloc(max_norm_bytes);
        if (snapshot->norm_text == NULL) {
            goto done;
        }
        for (unit = 0u; unit < snapshot->norm_u16; ++unit) {
            uint32_t scalar = snapshot->norm_units[unit];
            char encoded[4];
            size_t written;
            if (scalar >= 0xD800u && scalar <= 0xDBFFu &&
                unit + 1u < snapshot->norm_u16 &&
                snapshot->norm_units[unit + 1u] >= 0xDC00u &&
                snapshot->norm_units[unit + 1u] <= 0xDFFFu) {
                scalar = 0x10000u +
                         ((scalar - 0xD800u) << 10) +
                         (uint32_t)(snapshot->norm_units[unit + 1u] - 0xDC00u);
                unit++;
            } else if (scalar >= 0xD800u && scalar <= 0xDFFFu) {
                goto done;
            }
            written = t12_utf8_encode(scalar, encoded);
            memcpy(snapshot->norm_text + byte, encoded, written);
            byte += written;
        }
        snapshot->norm_text[byte] = '\0';
        snapshot->norm_bytes = byte;
    }

    snapshot->text_reserved =
        max_source + cluster_count * (4u * sizeof(size_t) + sizeof(uint32_t)) +
        snapshot->norm_u16 * (sizeof(uint16_t) + 2u * sizeof(size_t)) +
        snapshot->norm_bytes + 1u;
    /* The ordered-mode skip map has served its purpose once the source text
     * and line breaks are built. */
    free(snapshot->line_skip);
    snapshot->line_skip = NULL;
    ok = 1;

done:
    free(atoms);
    free(keys);
    if (!ok) {
        qw_pdf_view_text_release(snapshot);
        t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                      QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                      "cannot allocate the text interaction arrays");
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    return QW_STATUS_OK;
}

uint32_t qw_pdf_view_text_refinement(const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->refinement
                            : QW_PDF_VIEW_TEXT_REFINE_NONE;
}

/* ------------------------------------------------------------ accessors --- */

const char *qw_pdf_view_text_source_text(const QwPdfViewTextSnapshot *snapshot,
                                         size_t *out_bytes) {
    if (out_bytes != NULL) {
        *out_bytes = snapshot != NULL ? snapshot->source_bytes : 0u;
    }
    if (snapshot == NULL || snapshot->source_text == NULL) {
        return "";
    }
    return snapshot->source_text;
}

size_t qw_pdf_view_text_source_utf16_units(
    const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->source_u16 : 0u;
}

static const QwPdfLayoutCluster *t12_cluster(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster) {
    const QwPdfLayoutSnapshot *layout;
    if (snapshot == NULL || cluster >= snapshot->info.cluster_count) {
        return NULL;
    }
    layout = qw_pdf_view_text_layout(snapshot);
    if (layout == NULL) {
        return NULL;
    }
    return qw_pdf_layout_cluster(layout, cluster);
}

QwStatus qw_pdf_view_text_cluster_u16_range(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster,
    size_t *out_start, size_t *out_end) {
    if (t12_cluster(snapshot, cluster) == NULL || snapshot->cluster_u16_start == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out_start != NULL) {
        *out_start = snapshot->cluster_u16_start[cluster];
    }
    if (out_end != NULL) {
        *out_end = snapshot->cluster_u16_end[cluster];
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_cluster_byte_range(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster,
    size_t *out_start, size_t *out_end) {
    if (t12_cluster(snapshot, cluster) == NULL || snapshot->cluster_byte_start == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out_start != NULL) {
        *out_start = snapshot->cluster_byte_start[cluster];
    }
    if (out_end != NULL) {
        *out_end = snapshot->cluster_byte_end[cluster];
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_cluster_quad(const QwPdfViewTextSnapshot *snapshot,
                                       uint32_t cluster,
                                       QwPdfLayoutQuad *out_quad) {
    const QwPdfLayoutCluster *item = t12_cluster(snapshot, cluster);
    if (item == NULL || out_quad == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_quad = item->selection_quad;
    return QW_STATUS_OK;
}

uint32_t qw_pdf_view_text_cluster_source_count(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster) {
    const QwPdfLayoutCluster *item = t12_cluster(snapshot, cluster);
    return item != NULL ? item->source_count : 0u;
}

const QwPdfLayoutSourceChar *qw_pdf_view_text_cluster_source(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster, size_t index) {
    const QwPdfLayoutCluster *item = t12_cluster(snapshot, cluster);
    const QwPdfLayoutSnapshot *layout;
    if (item == NULL || index >= item->source_count) {
        return NULL;
    }
    layout = qw_pdf_view_text_layout(snapshot);
    return layout != NULL
               ? qw_pdf_layout_source(layout, item->source_first + (uint32_t)index)
               : NULL;
}

uint32_t qw_pdf_view_text_cluster_glyph_count(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster) {
    const QwPdfLayoutCluster *item = t12_cluster(snapshot, cluster);
    return item != NULL ? item->glyph_count : 0u;
}

const QwPdfLayoutGlyph *qw_pdf_view_text_cluster_glyph(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster, size_t index) {
    const QwPdfLayoutCluster *item = t12_cluster(snapshot, cluster);
    const QwPdfLayoutSnapshot *layout;
    if (item == NULL || index >= item->glyph_count) {
        return NULL;
    }
    layout = qw_pdf_view_text_layout(snapshot);
    return layout != NULL
               ? qw_pdf_layout_glyph(layout, item->glyph_first + (uint32_t)index)
               : NULL;
}

const char *qw_pdf_view_text_normalized_text(
    const QwPdfViewTextSnapshot *snapshot, size_t *out_bytes) {
    if (out_bytes != NULL) {
        *out_bytes = snapshot != NULL ? snapshot->norm_bytes : 0u;
    }
    if (snapshot == NULL || snapshot->norm_text == NULL) {
        return "";
    }
    return snapshot->norm_text;
}

size_t qw_pdf_view_text_normalized_utf16_units(
    const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->norm_u16 : 0u;
}

QwStatus qw_pdf_view_text_source_u16_to_byte(
    const QwPdfViewTextSnapshot *snapshot, size_t u16, size_t *out_byte) {
    if (snapshot == NULL || out_byte == NULL || u16 > snapshot->source_u16) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (snapshot->source_u16 == 0u) {
        *out_byte = 0u;
        return QW_STATUS_OK;
    }
    if (!t12_u16_to_byte(snapshot->source_text, snapshot->source_bytes,
                         snapshot->source_u16, u16, out_byte)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_source_byte_to_u16(
    const QwPdfViewTextSnapshot *snapshot, size_t byte, size_t *out_u16) {
    if (snapshot == NULL || out_u16 == NULL || byte > snapshot->source_bytes) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (snapshot->source_u16 == 0u) {
        *out_u16 = 0u;
        return QW_STATUS_OK;
    }
    if (!t12_byte_to_u16(snapshot->source_text, snapshot->source_bytes, byte,
                         out_u16)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_normalized_u16_to_byte(
    const QwPdfViewTextSnapshot *snapshot, size_t u16, size_t *out_byte) {
    if (snapshot == NULL || out_byte == NULL || u16 > snapshot->norm_u16) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (snapshot->norm_u16 == 0u) {
        *out_byte = 0u;
        return QW_STATUS_OK;
    }
    if (!t12_u16_to_byte(snapshot->norm_text, snapshot->norm_bytes,
                         snapshot->norm_u16, u16, out_byte)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_normalized_byte_to_u16(
    const QwPdfViewTextSnapshot *snapshot, size_t byte, size_t *out_u16) {
    if (snapshot == NULL || out_u16 == NULL || byte > snapshot->norm_bytes) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (snapshot->norm_u16 == 0u) {
        *out_u16 = 0u;
        return QW_STATUS_OK;
    }
    if (!t12_byte_to_u16(snapshot->norm_text, snapshot->norm_bytes, byte,
                         out_u16)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_normalized_unit_span(
    const QwPdfViewTextSnapshot *snapshot, size_t unit,
    size_t *out_logical_start, size_t *out_logical_end) {
    if (snapshot == NULL || unit >= snapshot->norm_u16 ||
        snapshot->norm_span_start == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (out_logical_start != NULL) {
        *out_logical_start = snapshot->norm_span_start[unit];
    }
    if (out_logical_end != NULL) {
        *out_logical_end = snapshot->norm_span_end[unit];
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_normalized_range_to_logical(
    const QwPdfViewTextSnapshot *snapshot, size_t norm_start,
    size_t norm_end, size_t *out_logical_start, size_t *out_logical_end) {
    size_t start;
    size_t end;
    size_t unit;
    size_t logical_start;
    size_t logical_end;

    if (snapshot == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (norm_start > snapshot->norm_u16 || norm_end > snapshot->norm_u16) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    start = norm_start < norm_end ? norm_start : norm_end;
    end = norm_start < norm_end ? norm_end : norm_start;
    if (start == end || snapshot->norm_u16 == 0u) {
        logical_start = start < snapshot->norm_u16
                            ? snapshot->norm_span_start[start]
                            : snapshot->source_u16;
        logical_end = logical_start;
    } else {
        logical_start = snapshot->norm_span_start[start];
        logical_end = snapshot->norm_span_end[start];
        for (unit = start + 1u; unit < end; ++unit) {
            if (snapshot->norm_span_start[unit] < logical_start) {
                logical_start = snapshot->norm_span_start[unit];
            }
            if (snapshot->norm_span_end[unit] > logical_end) {
                logical_end = snapshot->norm_span_end[unit];
            }
        }
    }
    if (out_logical_start != NULL) {
        *out_logical_start = logical_start;
    }
    if (out_logical_end != NULL) {
        *out_logical_end = logical_end;
    }
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_logical_range_to_normalized(
    const QwPdfViewTextSnapshot *snapshot, size_t logical_start,
    size_t logical_end, size_t *out_norm_start, size_t *out_norm_end) {
    size_t start;
    size_t end;
    size_t unit;
    size_t first = (size_t)-1;
    size_t last = 0u;
    size_t insertion = 0u;

    if (snapshot == NULL || logical_start > snapshot->source_u16 ||
        logical_end > snapshot->source_u16) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    start = logical_start < logical_end ? logical_start : logical_end;
    end = logical_start < logical_end ? logical_end : logical_start;
    for (unit = 0u; unit < snapshot->norm_u16; ++unit) {
        size_t span_start = snapshot->norm_span_start[unit];
        size_t span_end = snapshot->norm_span_end[unit];
        if (span_end <= start) {
            insertion = unit + 1u;
        }
        if (span_start < end && span_end > start) {
            if (first == (size_t)-1) {
                first = unit;
            }
            last = unit + 1u;
        }
    }
    if (first == (size_t)-1) {
        first = insertion;
        last = insertion;
    }
    if (out_norm_start != NULL) {
        *out_norm_start = first;
    }
    if (out_norm_end != NULL) {
        *out_norm_end = last;
    }
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------- hit test --- */

typedef struct T12QuadHit {
    double t;          /* position along the advance edge, clamped 0..1 */
    int candidate;
    int strict;
    int after;         /* caret at the cluster's logical end */
    double center_dist2;
} T12QuadHit;

static void t12_quad_hit(const QwPdfLayoutQuad *quad, int rtl, double x,
                         double y, T12QuadHit *out) {
    double px[4];
    double py[4];
    double area = 0.0;
    double tx;
    double ty;
    double dx;
    double dy;
    double len2;
    double center_x = 0.0;
    double center_y = 0.0;
    int inside = 1;
    int strict = 1;
    int index;

    for (index = 0; index < 4; ++index) {
        px[index] = quad->corner[index].x;
        py[index] = quad->corner[index].y;
        center_x += px[index];
        center_y += py[index];
    }
    center_x *= 0.25;
    center_y *= 0.25;
    for (index = 0; index < 4; ++index) {
        int next = (index + 1) & 3;
        area += px[index] * py[next] - px[next] * py[index];
    }
    area *= 0.5;
    tx = x - center_x;
    ty = y - center_y;
    out->center_dist2 = tx * tx + ty * ty;
    out->candidate = 0;
    out->strict = 0;
    out->after = 0;
    out->t = 0.0;

    dx = px[1] - px[0];
    dy = py[1] - py[0];
    len2 = dx * dx + dy * dy;
    if (len2 > 1e-18) {
        double t = ((x - px[0]) * dx + (y - py[0]) * dy) / len2;
        /* Snap the geometric half-way point so a click at the exact centre
         * of a cell does not flip sides because of floating-point noise. */
        if (fabs(t - 0.5) <= 1e-9) {
            t = 0.5;
        }
        out->t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    } else {
        out->t = 0.0;
    }
    out->after = rtl ? (out->t < 0.5 ? 1 : 0) : (out->t < 0.5 ? 0 : 1);

    if (fabs(area) <= T12_DEGENERATE_EPS) {
        double best = 1e300;
        for (index = 0; index < 4; ++index) {
            int next = (index + 1) & 3;
            double ex = px[next] - px[index];
            double ey = py[next] - py[index];
            double el2 = ex * ex + ey * ey;
            double t = 0.0;
            double qx;
            double qy;
            double dist2;
            if (el2 > 1e-18) {
                t = ((x - px[index]) * ex + (y - py[index]) * ey) / el2;
                t = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
            }
            qx = px[index] + ex * t;
            qy = py[index] + ey * t;
            dist2 = (x - qx) * (x - qx) + (y - qy) * (y - qy);
            if (dist2 < best) {
                best = dist2;
            }
        }
        if (best <= T12_DEGENERATE_TOL * T12_DEGENERATE_TOL) {
            out->candidate = 1;
            out->strict = 0;
            out->after = 0;
        }
        return;
    }
    {
        double sign = area > 0.0 ? 1.0 : -1.0;
        for (index = 0; index < 4; ++index) {
            int next = (index + 1) & 3;
            double ex = px[next] - px[index];
            double ey = py[next] - py[index];
            double elen = sqrt(ex * ex + ey * ey);
            double distance;
            if (!(elen > 1e-12)) {
                continue;
            }
            distance = sign * (ex * (y - py[index]) - ey * (x - px[index])) /
                       elen;
            if (distance < -T12_POINT_EPS) {
                inside = 0;
                break;
            }
            if (distance <= T12_POINT_EPS) {
                strict = 0;
            }
        }
    }
    if (inside) {
        out->candidate = 1;
        out->strict = strict;
    }
}

QwStatus qw_pdf_view_text_hit_test(const QwPdfViewTextSnapshot *snapshot,
                                   double user_x, double user_y,
                                   QwPdfViewTextHit *out_hit, QwError *error) {
    const QwPdfLayoutSnapshot *layout;
    size_t cluster_count;
    size_t index;
    int have_strict = 0;
    uint32_t strict_cluster = QW_PDF_LAYOUT_NO_INDEX;
    double strict_dist2 = 0.0;
    int have_boundary = 0;
    uint32_t boundary_cluster = QW_PDF_LAYOUT_NO_INDEX;
    int boundary_after = 0;
    double boundary_t = 0.0;
    double boundary_dist2 = 0.0;

    if (out_hit != NULL) {
        memset(out_hit, 0, sizeof(*out_hit));
        out_hit->struct_size = sizeof(*out_hit);
        out_hit->kind = QW_PDF_VIEW_TEXT_HIT_NONE;
        out_hit->cluster = QW_PDF_LAYOUT_NO_INDEX;
        out_hit->line = QW_PDF_LAYOUT_NO_INDEX;
        out_hit->caret_u16 = QW_PDF_VIEW_TEXT_NO_OFFSET;
    }
    if (snapshot == NULL || out_hit == NULL || !isfinite(user_x) ||
        !isfinite(user_y)) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "hit test requires a snapshot and a finite point");
    }
    layout = qw_pdf_view_text_layout(snapshot);
    cluster_count = snapshot->info.cluster_count;
    if (layout == NULL || cluster_count == 0u ||
        snapshot->cluster_u16_start == NULL) {
        return QW_STATUS_OK;
    }
    for (index = 0u; index < cluster_count; ++index) {
        const QwPdfLayoutCluster *cluster =
            qw_pdf_layout_cluster(layout, (uint32_t)index);
        T12QuadHit hit;
        if (cluster == NULL) {
            continue;
        }
        t12_quad_hit(&cluster->selection_quad,
                     cluster->direction == QW_PDF_LAYOUT_DIRECTION_RTL,
                     user_x, user_y, &hit);
        if (!hit.candidate) {
            continue;
        }
        if (hit.strict) {
            if (!have_strict || hit.center_dist2 < strict_dist2 - 1e-12) {
                have_strict = 1;
                strict_cluster = (uint32_t)index;
                strict_dist2 = hit.center_dist2;
            }
            continue;
        }
        if (!have_boundary ||
            (hit.after < boundary_after) ||
            (hit.after == boundary_after &&
             ((hit.after == 0 && hit.t < boundary_t - 1e-12) ||
              (hit.after == 1 && hit.t > boundary_t + 1e-12)))) {
            have_boundary = 1;
            boundary_cluster = (uint32_t)index;
            boundary_after = hit.after;
            boundary_t = hit.t;
            boundary_dist2 = hit.center_dist2;
        }
    }
    (void)boundary_dist2;
    if (have_strict) {
        const QwPdfLayoutCluster *cluster =
            qw_pdf_layout_cluster(layout, strict_cluster);
        int rtl = cluster->direction == QW_PDF_LAYOUT_DIRECTION_RTL;
        T12QuadHit hit;
        t12_quad_hit(&cluster->selection_quad, rtl, user_x, user_y, &hit);
        out_hit->kind = QW_PDF_VIEW_TEXT_HIT_CLUSTER;
        out_hit->cluster = strict_cluster;
        out_hit->line = snapshot->cluster_line[strict_cluster];
        out_hit->reversed_direction = rtl;
        out_hit->caret_after = hit.after;
        out_hit->caret_u16 = hit.after
                                 ? snapshot->cluster_u16_end[strict_cluster]
                                 : snapshot->cluster_u16_start[strict_cluster];
        return QW_STATUS_OK;
    }
    if (have_boundary) {
        const QwPdfLayoutCluster *cluster =
            qw_pdf_layout_cluster(layout, boundary_cluster);
        out_hit->kind = QW_PDF_VIEW_TEXT_HIT_CLUSTER;
        out_hit->cluster = boundary_cluster;
        out_hit->line = snapshot->cluster_line[boundary_cluster];
        out_hit->reversed_direction =
            cluster->direction == QW_PDF_LAYOUT_DIRECTION_RTL;
        out_hit->caret_after = boundary_after;
        out_hit->caret_u16 =
            boundary_after
                ? snapshot->cluster_u16_end[boundary_cluster]
                : snapshot->cluster_u16_start[boundary_cluster];
    }
    return QW_STATUS_OK;
}

/* ------------------------------------------------------------ selection --- */

static QwStatus t12_selection_build(
    const QwPdfViewTextSnapshot *snapshot, size_t anchor, size_t focus,
    size_t logical_lo, size_t logical_hi, int reversed, int normalized_input,
    QwPdfViewTextSelection **out_selection, QwError *error) {
    QwPdfViewTextSelection *selection;
    const QwPdfLayoutSnapshot *layout;
    size_t selected = 0u;
    size_t index;
    size_t k;
    size_t first_u16 = 0u;
    size_t last_u16 = 0u;
    size_t byte_start = 0u;
    size_t byte_end = 0u;

    if (out_selection == NULL) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "selection output is required");
    }
    *out_selection = NULL;
    if (snapshot == NULL) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "selection requires a snapshot");
    }
    if (logical_hi > snapshot->source_u16) {
        logical_hi = snapshot->source_u16;
    }
    if (logical_lo > logical_hi) {
        logical_lo = logical_hi;
    }
    layout = qw_pdf_view_text_layout(snapshot);
    if (snapshot->logical_clusters != NULL && snapshot->cluster_u16_start != NULL) {
        for (index = 0u; index < snapshot->logical_count; ++index) {
            uint32_t id = snapshot->logical_clusters[index];
            size_t start = snapshot->cluster_u16_start[id];
            size_t end = snapshot->cluster_u16_end[id];
            if (start < logical_hi && end > logical_lo) {
                selected++;
            }
        }
    }
    selection = (QwPdfViewTextSelection *)calloc(1u, sizeof(*selection));
    if (selection == NULL) {
        return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                             "cannot allocate the selection");
    }
    selection->anchor = anchor;
    selection->focus = focus;
    selection->reversed = reversed;
    selection->normalized_input = normalized_input;
    if (selected == 0u) {
        selection->start = normalized_input ? logical_lo : logical_lo;
        selection->end = selection->start;
        selection->text = (char *)malloc(1u);
        if (selection->text == NULL) {
            free(selection);
            return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                                 "cannot allocate the selection text");
        }
        selection->text[0] = '\0';
        *out_selection = selection;
        return QW_STATUS_OK;
    }
    selection->clusters =
        (uint32_t *)malloc(selected * sizeof(uint32_t));
    selection->quads =
        (QwPdfLayoutQuad *)malloc(selected * sizeof(QwPdfLayoutQuad));
    if (selection->clusters == NULL || selection->quads == NULL ||
        layout == NULL) {
        free(selection->clusters);
        free(selection->quads);
        free(selection);
        return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                             "cannot allocate the selection records");
    }
    k = 0u;
    for (index = 0u; index < snapshot->logical_count; ++index) {
        uint32_t id = snapshot->logical_clusters[index];
        size_t start = snapshot->cluster_u16_start[id];
        size_t end = snapshot->cluster_u16_end[id];
        const QwPdfLayoutCluster *cluster;
        if (!(start < logical_hi && end > logical_lo)) {
            continue;
        }
        cluster = qw_pdf_layout_cluster(layout, id);
        if (cluster == NULL) {
            continue;
        }
        if (k == 0u) {
            first_u16 = start;
        }
        last_u16 = end;
        selection->clusters[k] = id;
        selection->quads[k] = cluster->selection_quad;
        k++;
    }
    selection->cluster_count = k;
    if (k == 0u) {
        selection->start = logical_lo;
        selection->end = logical_lo;
        selection->text = (char *)malloc(1u);
        if (selection->text == NULL) {
            free(selection->clusters);
            free(selection->quads);
            free(selection);
            return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                                 "cannot allocate the selection text");
        }
        selection->text[0] = '\0';
        *out_selection = selection;
        return QW_STATUS_OK;
    }
    if (!t12_u16_to_byte(snapshot->source_text, snapshot->source_bytes,
                         snapshot->source_u16, first_u16, &byte_start) ||
        !t12_u16_to_byte(snapshot->source_text, snapshot->source_bytes,
                         snapshot->source_u16, last_u16, &byte_end) ||
        byte_end < byte_start) {
        free(selection->clusters);
        free(selection->quads);
        free(selection);
        return t12_set_error(error, QW_STATUS_ERR_INTERNAL,
                             "pdf/view/internal",
                             "cannot map the selection to source bytes");
    }
    selection->text = (char *)malloc(byte_end - byte_start + 1u);
    if (selection->text == NULL) {
        free(selection->clusters);
        free(selection->quads);
        free(selection);
        return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                             "cannot allocate the selection text");
    }
    memcpy(selection->text, snapshot->source_text + byte_start,
           byte_end - byte_start);
    selection->text[byte_end - byte_start] = '\0';
    selection->text_bytes = byte_end - byte_start;
    selection->start = first_u16;
    selection->end = last_u16;
    selection->utf16_units = last_u16 - first_u16;
    *out_selection = selection;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_select_logical(
    const QwPdfViewTextSnapshot *snapshot, size_t anchor_u16,
    size_t focus_u16, QwPdfViewTextSelection **out_selection, QwError *error) {
    size_t anchor;
    size_t focus;
    size_t lo;
    size_t hi;
    int reversed;

    if (snapshot == NULL || out_selection == NULL) {
        if (out_selection != NULL) {
            *out_selection = NULL;
        }
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "select_logical requires a snapshot");
    }
    anchor = anchor_u16 > snapshot->source_u16 ? snapshot->source_u16
                                               : anchor_u16;
    focus = focus_u16 > snapshot->source_u16 ? snapshot->source_u16
                                             : focus_u16;
    reversed = anchor > focus;
    lo = reversed ? focus : anchor;
    hi = reversed ? anchor : focus;
    return t12_selection_build(snapshot, anchor, focus, lo, hi, reversed, 0,
                               out_selection, error);
}

QwStatus qw_pdf_view_text_select_normalized(
    const QwPdfViewTextSnapshot *snapshot, size_t norm_anchor_u16,
    size_t norm_focus_u16, QwPdfViewTextSelection **out_selection,
    QwError *error) {
    size_t anchor;
    size_t focus;
    size_t lo;
    size_t hi;
    size_t logical_lo = 0u;
    size_t logical_hi = 0u;
    int reversed;

    if (snapshot == NULL || out_selection == NULL) {
        if (out_selection != NULL) {
            *out_selection = NULL;
        }
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "select_normalized requires a snapshot");
    }
    anchor = norm_anchor_u16 > snapshot->norm_u16 ? snapshot->norm_u16
                                                  : norm_anchor_u16;
    focus = norm_focus_u16 > snapshot->norm_u16 ? snapshot->norm_u16
                                                : norm_focus_u16;
    reversed = anchor > focus;
    lo = reversed ? focus : anchor;
    hi = reversed ? anchor : focus;
    if (qw_pdf_view_text_normalized_range_to_logical(snapshot, lo, hi,
                                                     &logical_lo,
                                                     &logical_hi) !=
        QW_STATUS_OK) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "invalid normalized selection range");
    }
    return t12_selection_build(snapshot, anchor, focus, logical_lo, logical_hi,
                               reversed, 1, out_selection, error);
}

QwStatus qw_pdf_view_text_select_points(
    const QwPdfViewTextSnapshot *snapshot, double anchor_x, double anchor_y,
    double focus_x, double focus_y, QwPdfViewTextSelection **out_selection,
    QwError *error) {
    QwPdfViewTextHit anchor_hit;
    QwPdfViewTextHit focus_hit;
    QwError local_error;
    QwStatus status;

    if (out_selection == NULL) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "selection output is required");
    }
    *out_selection = NULL;
    qw_error_clear(&local_error);
    status = qw_pdf_view_text_hit_test(snapshot, anchor_x, anchor_y,
                                       &anchor_hit, &local_error);
    if (status != QW_STATUS_OK) {
        if (error != NULL) {
            *error = local_error;
        }
        return status;
    }
    status = qw_pdf_view_text_hit_test(snapshot, focus_x, focus_y,
                                       &focus_hit, &local_error);
    if (status != QW_STATUS_OK) {
        if (error != NULL) {
            *error = local_error;
        }
        return status;
    }
    if (anchor_hit.kind != QW_PDF_VIEW_TEXT_HIT_CLUSTER ||
        focus_hit.kind != QW_PDF_VIEW_TEXT_HIT_CLUSTER) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_NO_HIT,
                             "a selection point is outside every character "
                             "quad");
    }
    return qw_pdf_view_text_select_logical(snapshot, anchor_hit.caret_u16,
                                           focus_hit.caret_u16, out_selection,
                                           error);
}

void qw_pdf_view_text_selection_free(QwPdfViewTextSelection *selection) {
    if (selection == NULL) {
        return;
    }
    free(selection->clusters);
    free(selection->quads);
    free(selection->text);
    free(selection);
}

size_t qw_pdf_view_text_selection_cluster_count(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->cluster_count : 0u;
}

uint32_t qw_pdf_view_text_selection_cluster(
    const QwPdfViewTextSelection *selection, size_t index) {
    if (selection == NULL || index >= selection->cluster_count) {
        return QW_PDF_LAYOUT_NO_INDEX;
    }
    return selection->clusters[index];
}

size_t qw_pdf_view_text_selection_quad_count(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->cluster_count : 0u;
}

QwStatus qw_pdf_view_text_selection_quad(
    const QwPdfViewTextSelection *selection, size_t index,
    QwPdfLayoutQuad *out_quad) {
    if (selection == NULL || out_quad == NULL ||
        index >= selection->cluster_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_quad = selection->quads[index];
    return QW_STATUS_OK;
}

const char *qw_pdf_view_text_selection_text(
    const QwPdfViewTextSelection *selection, size_t *out_bytes) {
    if (out_bytes != NULL) {
        *out_bytes = selection != NULL ? selection->text_bytes : 0u;
    }
    if (selection == NULL || selection->text == NULL) {
        return "";
    }
    return selection->text;
}

size_t qw_pdf_view_text_selection_utf16_units(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->utf16_units : 0u;
}

size_t qw_pdf_view_text_selection_anchor_u16(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->anchor : 0u;
}

size_t qw_pdf_view_text_selection_focus_u16(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->focus : 0u;
}

size_t qw_pdf_view_text_selection_start_u16(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->start : 0u;
}

size_t qw_pdf_view_text_selection_end_u16(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->end : 0u;
}

int qw_pdf_view_text_selection_reversed(
    const QwPdfViewTextSelection *selection) {
    return selection != NULL ? selection->reversed : 0;
}

/* ---------------------------------------------------------------- search --- */

QwStatus qw_pdf_view_text_search(const QwPdfViewTextSnapshot *snapshot,
                                 const char *query, size_t from_norm_u16,
                                 int *out_found, size_t *out_norm_start,
                                 size_t *out_norm_end, QwError *error) {
    uint16_t *units = NULL;
    size_t unit_count = 0u;
    size_t start;
    size_t index;
    int normalized;

    if (out_found != NULL) {
        *out_found = 0;
    }
    if (out_norm_start != NULL) {
        *out_norm_start = 0u;
    }
    if (out_norm_end != NULL) {
        *out_norm_end = 0u;
    }
    if (snapshot == NULL || query == NULL || out_found == NULL) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "search requires a snapshot, query and result");
    }
    normalized = qw_pdf_view_text_norm_query(query, &units, &unit_count);
    if (normalized < 0) {
        return t12_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT,
                             "search query is not valid UTF-8");
    }
    if (normalized == 0) {
        return t12_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY,
                             "cannot allocate the normalized query");
    }
    if (unit_count == 0u || snapshot->norm_u16 < unit_count ||
        from_norm_u16 >= snapshot->norm_u16 ||
        snapshot->norm_units == NULL) {
        free(units);
        return QW_STATUS_OK;
    }
    start = from_norm_u16;
    for (index = start; index + unit_count <= snapshot->norm_u16; ++index) {
        size_t part;
        for (part = 0u; part < unit_count; ++part) {
            if (snapshot->norm_units[index + part] != units[part]) {
                break;
            }
        }
        if (part == unit_count) {
            *out_found = 1;
            if (out_norm_start != NULL) {
                *out_norm_start = index;
            }
            if (out_norm_end != NULL) {
                *out_norm_end = index + unit_count;
            }
            break;
        }
    }
    free(units);
    return QW_STATUS_OK;
}
