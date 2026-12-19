#ifndef QUIREWISE_PDF_VIEW_TEXT_INTERNAL_H
#define QUIREWISE_PDF_VIEW_TEXT_INTERNAL_H

/*
 * Private K4 text snapshot and reader-interaction state shared by
 * pdf_view_semantic.c (snapshot construction), pdf_view_text.c (logical text,
 * selection, search) and pdf_view_text_map.c (coordinate mapping).
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf_view/pdf_view_semantic.h"

struct QwPdfViewTextSnapshot {
    /* K4 foundation (see pdf_view_semantic.h). */
    QwPdfViewDoc *owner;
    size_t reserved;
    QwPdfSemanticResult *semantic;
    QwPdfViewTextLine *lines;
    size_t line_count;
    size_t *cluster_line;       /* [cluster_count] -> visual line id */
    uint32_t *line_clusters;    /* per line, clusters in baseline order */
    size_t *line_cluster_first; /* [line_count] start into line_clusters */
    char *text_buffer;
    QwPdfViewTextSnapshotInfo info;

    /* Reader interaction: logical source text, cluster ranges, normalized
     * text and offset maps. Empty (NULL/0) when the page has no text. */
    uint32_t refinement;
    int reading_order;          /* built with SNAPSHOT_FLAG_READING_ORDER */
    uint32_t reading_order_flags; /* QW_PDF_READING_ORDER_FLAG_* when ordered */
    uint8_t *line_skip;         /* [line_count] 1: geometry-only formula line */
    char *source_text;
    size_t source_bytes;
    size_t source_u16;
    size_t *cluster_u16_start;
    size_t *cluster_u16_end;
    size_t *cluster_byte_start;
    size_t *cluster_byte_end;
    uint32_t *logical_clusters;
    size_t logical_count;
    uint16_t *norm_units;
    size_t norm_u16;
    char *norm_text;
    size_t norm_bytes;
    size_t *norm_span_start;
    size_t *norm_span_end;
    size_t text_reserved;
};

struct QwPdfViewTextSelection {
    size_t anchor;
    size_t focus;
    size_t start;
    size_t end;
    uint32_t *clusters;         /* selected clusters in logical order */
    size_t cluster_count;
    QwPdfLayoutQuad *quads;     /* selection_quad per selected cluster */
    char *text;                 /* copied logical source text (NUL-terminated) */
    size_t text_bytes;
    size_t utf16_units;
    int reversed;
    int normalized_input;
};

/* Normalization atoms (pdf_view_text_norm.c): one scalar of the logical text
 * or a line break, with the logical UTF-16 range it occupies. */
typedef struct QwPdfViewTextAtom {
    uint32_t scalar;
    size_t span_start;
    size_t span_end;
    uint8_t is_line_break;
} QwPdfViewTextAtom;

/*
 * Normalizes atoms into UTF-16 units. When out_span_start/out_span_end are
 * non-NULL the per-unit logical spans are produced as well. The caller owns
 * the returned arrays (free()). Returns 0 on allocation failure.
 */
int qw_pdf_view_text_norm_atoms(const QwPdfViewTextAtom *atoms,
                                size_t atom_count, uint16_t **out_units,
                                size_t *out_u16, size_t **out_span_start,
                                size_t **out_span_end);

/* Normalizes a UTF-8 query with the same rules. Returns 1 on success, 0 on
 * allocation failure, -1 when the query is not valid UTF-8. */
int qw_pdf_view_text_norm_query(const char *query, uint16_t **out_units,
                                size_t *out_u16);

/* Builds the interaction state of a snapshot. `layout` is the K1 snapshot
 * owned by snapshot->semantic (NULL when the page has no text). On failure
 * the partially built arrays are released and an error token is set. */
QwStatus qw_pdf_view_text_prepare(QwPdfViewTextSnapshot *snapshot,
                                  const QwPdfLayoutSnapshot *layout,
                                  QwError *error);

/*
 * Builds the page reading order from the snapshot's K1 layout and the
 * page analysis, then replaces the snapshot's line view with the ordered
 * lines (reading order; one line per K1 run/table cell/vertical column) and
 * marks the snapshot as ordered. `reading_order_flags` receives the page
 * flags. Does nothing for a snapshot that is already ordered. The caller
 * owns the snapshot's existing line arrays until this succeeds.
 */
QwStatus qw_pdf_view_text_apply_reading_order(
    QwPdfViewTextSnapshot *snapshot, QwPdfViewDoc *doc, size_t page_index,
    unsigned semantic_flags, QwError *error);

/* Releases every interaction array of a snapshot (NULL-safe fields). */
void qw_pdf_view_text_release(QwPdfViewTextSnapshot *snapshot);

#endif /* QUIREWISE_PDF_VIEW_TEXT_INTERNAL_H */
