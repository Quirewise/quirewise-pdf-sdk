#ifndef QUIREWISE_PDF_VIEW_PDF_VIEW_SEMANTIC_H
#define QUIREWISE_PDF_VIEW_PDF_VIEW_SEMANTIC_H

/*
 * Quirewise::PdfView - view text snapshot and reader interaction.
 *
 * This header adds a layout based text snapshot for one page. It is the
 * foundation for hit testing / selection / copy / search / highlight quads:
 * the snapshot owns the layout snapshot, a visual-line grouping of its
 * clusters, the real-image inventory of the semantic extraction, the layout build
 * diagnostics, the logical source text with its UTF-8/UTF-16/cluster/source
 * mapping, the search-normalized text with its offset mapping, and the page
 * geometry needed to map quads and hit points between user, display and
 * device coordinates.
 *
 * The historical qw_pdf_view_page_text() (pdf_view.h) is unchanged: it keeps
 * returning the legacy text + image runs (including synthetic glyph images)
 * for the current consumers and tests. The semantic snapshot added here
 * never contains synthetic glyph images; real source images are exposed as a
 * metadata inventory (identity, count, placement, opacity) and never decoded.
 * Both paths share QW_PDF_TEXT_SKIP_GLYPH_IMAGES as the synthetic-glyph switch
 * (the semantic path always skips them; the flag is accepted for uniformity).
 *
 * Semantics
 * - Text comes from the layout snapshot (quirewise/pdf/pdf_layout.h): glyphless
 *   whitespace clusters, glyphs without Unicode (unicode_count == 0,
 *   mapping_source NONE/UNKNOWN), hidden text (visibility INVISIBLE for Tr 3/7)
 *   and unresolved-font text (visibility UNKNOWN) are all preserved. Nothing
 *   is invented and no real image is dropped because text is hidden.
 * - Visual lines group clusters whose baseline is parallel and whose
 *   selection-cell start (the baseline origin for horizontal text, the
 *   vertical writing origin for vertical text) has a perpendicular offset
 *   within a font-size-scaled tolerance. Clusters on a line are ordered along
 *   the baseline direction; lines are ordered by first paint appearance. This
 *   is a visual grouping only (not reading order; reading-order refinement
 *   and interaction are layered above it).
 * - `text` of a line is the UTF-8 concatenation of the line's mapped Unicode
 *   scalars in baseline order. Spaces appear as U+0020; clusters without a
 *   Unicode mapping contribute no invented characters (they are counted in
 *   `unmapped_count`). `char_count` counts the Unicode scalars of `text`.
 * - `bbox` is the logical selection envelope (union of cluster selection
 *   quads) in page user space, y up, before /Rotate, /CropBox and /UserUnit.
 *   `ink_bbox` is the union of known ink envelopes and falls back to `bbox`
 *   when no cluster has a known ink envelope.
 * - Real images: see QwPdfSemanticImage in quirewise/pdf/pdf_semantic.h. A
 *   scan-only page (images, no text clusters) succeeds with line_count == 0,
 *   layout == NULL and QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY.
 *
 * Ownership and lifetime
 * - The snapshot owns the layout snapshot, the semantic result (image inventory,
 *   diagnostics, strings), the line arrays and the line text buffer. It is
 *   released with qw_pdf_view_page_text_snapshot_free() (NULL is accepted).
 * - Snapshot bytes are charged to the owning view handle budget; the handle
 *   must outlive the snapshot. Accessors return borrowed pointers valid until
 *   the snapshot is freed.
 * - Failure is atomic: *out_snapshot is NULL and `error` (when given) holds a
 *   stable token. A locked handle returns QW_STATUS_ERR_SECURITY; an
 *   out-of-range page or invalid flag returns QW_STATUS_ERR_INVALID_ARGUMENT.
 *
 * Interaction additions (this revision) are additive: the existing
 * pdf_view.h declarations, QUIREWISE_PDF_VIEW_ABI_VERSION, the view snapshot
 * entry, the QwPdfViewTextLine layout and QwPdfViewTextSnapshotInfo.flags
 * (bits 0..11) keep their earlier meaning. The snapshot builds the complex
 * text refinement of layout when the page is horizontal and falls back to the
 * base layout snapshot when the refinement does not apply (for example a vertical
 * page); qw_pdf_view_text_refinement() reports which happened without
 * changing the classification flags. The interaction contract is versioned
 * by QUIREWISE_PDF_VIEW_TEXT_INTERACTION_ABI_VERSION.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"
#include "quirewise/pdf/pdf_layout.h"
#include "quirewise/pdf/pdf_reading_order.h"
#include "quirewise/pdf/pdf_semantic.h"
#include "quirewise/pdf_view/pdf_view.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_PDF_VIEW_TEXT_SNAPSHOT_ABI_VERSION 1u

/* Page classification (basic; the full hidden/scan/mixed model is layered
 * above it). */
#define QW_PDF_VIEW_TEXT_FLAG_HAS_TEXT (1u << 0)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_VISIBLE_TEXT (1u << 1)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_INVISIBLE_TEXT (1u << 2)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_UNKNOWN_VISIBILITY (1u << 3)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_GLYPHLESS_TEXT (1u << 4)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_UNMAPPED_TEXT (1u << 5)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_TYPE3_TEXT (1u << 6)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES (1u << 7)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_INLINE_IMAGES (1u << 8)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_FORM_IMAGES (1u << 9)
#define QW_PDF_VIEW_TEXT_FLAG_HAS_SOFT_MASK_IMAGES (1u << 10)
#define QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY (1u << 11) /* images, no text clusters */

/*
 * layout refinement actually used by the snapshot (see
 * qw_pdf_view_text_refinement()). These bits are separate from the
 * classification flags above so existing consumers comparing `info.flags`
 * keep seeing the same value.
 */
#define QW_PDF_VIEW_TEXT_REFINE_NONE 0u
#define QW_PDF_VIEW_TEXT_REFINE_COMPLEX (1u << 0)
#define QW_PDF_VIEW_TEXT_REFINE_BASE_FALLBACK (1u << 1)

/* Stable error tokens for the interaction entry points. */
#define QW_PDF_VIEW_TEXT_ERROR_INVALID_ARGUMENT "pdf/view/invalid_argument"
#define QW_PDF_VIEW_TEXT_ERROR_NO_HIT "pdf/view/no_hit"
#define QW_PDF_VIEW_TEXT_ERROR_OUT_OF_MEMORY "pdf/view/out_of_memory"

/* One visual line of the page text snapshot. */
typedef struct QwPdfViewTextLine {
    size_t line_id;           /* line id in the snapshot line view */
    const char *text;         /* UTF-8, NUL-terminated, owned by the snapshot */
    size_t text_bytes;        /* strlen(text) */
    size_t char_count;        /* Unicode scalars in text */
    QwPdfViewBox bbox;        /* logical selection envelope, page user space */
    QwPdfViewBox ink_bbox;    /* known ink envelope; equals bbox when unknown */
    double origin_x;          /* first cluster selection-quad start, y up */
    double origin_y;
    double direction_x;       /* unit baseline direction */
    double direction_y;
    size_t cluster_count;     /* clusters on the line */
    size_t char_quad_count;   /* clusters with glyph_count > 0 */
    size_t visible_count;     /* clusters with visibility VISIBLE */
    size_t invisible_count;   /* clusters with visibility INVISIBLE */
    size_t blank_count;       /* clusters with visibility BLANK */
    size_t unknown_visibility_count; /* clusters with visibility UNKNOWN */
    size_t glyphless_count;   /* clusters with glyph_count == 0 */
    size_t unmapped_count;    /* clusters without a Unicode mapping */
    size_t type3_count;       /* clusters whose font is Type 3 */
    size_t paint_first;       /* first paint index on the line */
    size_t paint_last;        /* last paint index on the line */
} QwPdfViewTextLine;

/* Summary of one page text snapshot. */
typedef struct QwPdfViewTextSnapshotInfo {
    size_t struct_size;       /* input: sizeof(QwPdfViewTextSnapshotInfo) */
    size_t page_index;
    size_t page_count;
    size_t line_count;
    size_t cluster_count;
    size_t char_count;
    size_t glyph_count;
    size_t source_count;
    size_t blank_cluster_count;
    size_t invisible_cluster_count;
    size_t unknown_visibility_count;
    size_t glyphless_cluster_count;
    size_t unmapped_cluster_count;
    size_t type3_cluster_count;
    size_t real_image_count;
    size_t xobject_image_count;
    size_t inline_image_count;
    size_t form_image_count;
    size_t smask_image_count;
    size_t synthetic_glyph_image_count; /* always 0 */
    size_t diagnostic_count;
    uint32_t flags;           /* QW_PDF_VIEW_TEXT_FLAG_* */
} QwPdfViewTextSnapshotInfo;

typedef struct QwPdfViewTextSnapshot QwPdfViewTextSnapshot;

/*
 * Snapshot creation flag (additive; the default 0 mode is unchanged).
 *
 * With QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER the snapshot builds the
 * page's logical reading order from the layout snapshot and the page analysis
 * (structure tree/MCID order when it maps, geometric multi-column/vertical/
 * table/formula inference otherwise, with uncertainty preserved on structure
 * conflicts and ambiguous gutters) and rebuilds the line view, logical
 * source text, normalized text, hit testing, selection, copy and search in
 * that order. The line view then has one line per reading-order line (a table
 * cell, a vertical column or a wrapper of a horizontal run), and geometry-only
 * formula lines contribute neither characters nor a line break to the text
 * streams. The visual-line view, including its paint-based line order, is
 * kept by the default mode.
 */
#define QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER (1u << 2)

/*
 * Builds the semantic text snapshot of page `page_index`.
 * `flags` accepts 0, QW_PDF_TEXT_SKIP_GLYPH_IMAGES and
 * QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER; other bits are rejected.
 */
QW_API QwStatus qw_pdf_view_page_text_snapshot(
    QwPdfViewDoc *doc, size_t page_index, unsigned flags,
    QwPdfViewTextSnapshot **out_snapshot, QwError *error);

/* Releases a snapshot and releases its budget charge. NULL is accepted. */
QW_API void qw_pdf_view_page_text_snapshot_free(
    QwPdfViewTextSnapshot *snapshot);

/* Fills *out_info. Returns QW_STATUS_ERR_INVALID_ARGUMENT for NULL input. */
QW_API QwStatus qw_pdf_view_text_snapshot_info(
    const QwPdfViewTextSnapshot *snapshot,
    QwPdfViewTextSnapshotInfo *out_info);

/* Borrowed layout snapshot; NULL when the page has no text clusters. */
QW_API const QwPdfLayoutSnapshot *qw_pdf_view_text_layout(
    const QwPdfViewTextSnapshot *snapshot);

QW_API size_t qw_pdf_view_text_line_count(
    const QwPdfViewTextSnapshot *snapshot);
QW_API const QwPdfViewTextLine *qw_pdf_view_text_line(
    const QwPdfViewTextSnapshot *snapshot, size_t line);

/* Line id of cluster `cluster` (layout cluster id) in the snapshot's line view:
 * the visual line by default, the reading-order line in reading-order mode;
 * (size_t)-1 when the snapshot is NULL or the cluster is out of range. */
QW_API size_t qw_pdf_view_text_cluster_line(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster);

/* Cluster id at position `ordinal` of `line` in the snapshot's line view
 * (baseline order by default, reading order in reading-order mode); returns
 * QW_PDF_LAYOUT_NO_INDEX when the snapshot, line or ordinal is out of range. */
QW_API uint32_t qw_pdf_view_text_line_cluster(
    const QwPdfViewTextSnapshot *snapshot, size_t line, size_t ordinal);

/* 1 when the snapshot was built with QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER,
 * 0 for the default visual-order snapshot or NULL. */
QW_API int qw_pdf_view_text_reading_order_mode(
    const QwPdfViewTextSnapshot *snapshot);

/* Page flags of the reading order (QW_PDF_READING_ORDER_FLAG_*): structure
 * verified/conflict/untagged, columns, spanning elements, formula/table,
 * ambiguity, page continuation, reordering. 0 when the snapshot is NULL or
 * was not built in reading-order mode. */
QW_API uint32_t qw_pdf_view_text_reading_order_flags(
    const QwPdfViewTextSnapshot *snapshot);

/* Real source images in paint order (borrowed from the semantic result). */
QW_API size_t qw_pdf_view_text_image_count(
    const QwPdfViewTextSnapshot *snapshot);
QW_API const QwPdfSemanticImage *qw_pdf_view_text_image(
    const QwPdfViewTextSnapshot *snapshot, size_t index);

/* Diagnostics copied from the layout build warnings, in emission order. */
QW_API size_t qw_pdf_view_text_diagnostic_count(
    const QwPdfViewTextSnapshot *snapshot);
QW_API const QwWarning *qw_pdf_view_text_diagnostic(
    const QwPdfViewTextSnapshot *snapshot, size_t index);

/* ------------------------------------------------------------------------ */

/* Interaction ABI version (additive; independent of the snapshot symbol
 * version above and of QUIREWISE_PDF_VIEW_ABI_VERSION). */
#define QUIREWISE_PDF_VIEW_TEXT_INTERACTION_ABI_VERSION 1u

/* Which layout refinement the snapshot carries: QW_PDF_VIEW_TEXT_REFINE_*. */
QW_API uint32_t qw_pdf_view_text_refinement(
    const QwPdfViewTextSnapshot *snapshot);

/*
 * Text model
 * ----------
 * `source` is the page's logical text: the snapshot's visual lines in line
 * order (line id), clusters inside a line in ascending layout logical_index, and
 * one U+000A between consecutive lines. Clusters keep their layout Unicode scalars
 * in order. This is the text a reader copies; it preserves spaces, line
 * breaks, zero-width and combining characters. `line.text` above remains the
 * visual (baseline-order) concatenation it always was; for left-to-right and
 * top-to-bottom text the two agree, while RTL runs differ.
 *
 * `normalized` is the search form of the page source text:
 *   - compatibility ligatures expand (U+FB00..U+FB06, U+0132/U+0133);
 *   - optional diacritics are dropped: combining marks in the Latin/Greek/
 *     Cyrillic combining blocks, Hebrew points, Arabic harakat and variation
 *     selectors, plus common precomposed Latin-1 vowels/consonants folded to
 *     their base letter; Indic and other script vowel signs are kept;
 *   - zero-width/ignorable characters are removed (U+00AD, U+200B..U+200D,
 *     U+2060, U+FEFF, U+180E, U+034F);
 *   - simple case folding for ASCII, Latin-1, Greek and Cyrillic;
 *   - a run of whitespace (spaces, tabs, line breaks, U+00A0, Unicode spaces)
 *     becomes one U+0020; leading/trailing whitespace is trimmed;
 *   - a hyphen (U+002D or U+2010) immediately before a line break is dropped
 *     together with that line break, joining the two lines without a space.
 * Every normalized UTF-16 unit maps to the logical UTF-16 range of the
 * cluster(s) that produced it (for an expansion, each produced letter maps to
 * the whole source cluster; for a collapsed space run, the range covers the
 * whole run). A query is normalized with the same rules before matching.
 *
 * Offsets are UTF-16 code units, never split a surrogate pair: byte<->UTF-16
 * conversions round an interior offset down to the start of its scalar.
 * Cluster ranges are half-open [start, end) and may be empty (unmapped or
 * glyphless clusters).
 */
#define QW_PDF_VIEW_TEXT_NO_OFFSET ((size_t)-1)

/* Logical source text (UTF-8, NUL-terminated, borrowed from the snapshot). */
QW_API const char *qw_pdf_view_text_source_text(
    const QwPdfViewTextSnapshot *snapshot, size_t *out_bytes);
QW_API size_t qw_pdf_view_text_source_utf16_units(
    const QwPdfViewTextSnapshot *snapshot);

/* UTF-16 offset <-> UTF-8 byte offset in the logical source text. An offset
 * past the end is an invalid argument; an offset in the middle of a scalar
 * maps to the start of that scalar. */
QW_API QwStatus qw_pdf_view_text_source_u16_to_byte(
    const QwPdfViewTextSnapshot *snapshot, size_t u16, size_t *out_byte);
QW_API QwStatus qw_pdf_view_text_source_byte_to_u16(
    const QwPdfViewTextSnapshot *snapshot, size_t byte, size_t *out_u16);

/* Half-open logical UTF-16 and UTF-8 ranges that produced cluster `cluster`.
 * Returns QW_STATUS_ERR_INVALID_ARGUMENT when the cluster is out of range. */
QW_API QwStatus qw_pdf_view_text_cluster_u16_range(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster,
    size_t *out_start, size_t *out_end);
QW_API QwStatus qw_pdf_view_text_cluster_byte_range(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster,
    size_t *out_start, size_t *out_end);

/* Selection quad of cluster `cluster` in page user space, y up (the same
 * parallelogram as layout cluster.selection_quad; for vertical text this is the
 * glyph cell, for horizontal text origin + advance + up). */
QW_API QwStatus qw_pdf_view_text_cluster_quad(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster,
    QwPdfLayoutQuad *out_quad);

/* Character <-> glyph/source many-to-many links: borrowed layout records of the
 * cluster. Source byte spans are in the source's layout scope content stream
 * (source.offset/span); synthetic records have no bytes. */
QW_API uint32_t qw_pdf_view_text_cluster_source_count(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster);
QW_API const QwPdfLayoutSourceChar *qw_pdf_view_text_cluster_source(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster, size_t index);
QW_API uint32_t qw_pdf_view_text_cluster_glyph_count(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster);
QW_API const QwPdfLayoutGlyph *qw_pdf_view_text_cluster_glyph(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster, size_t index);

/* Normalized search text (UTF-8, NUL-terminated, borrowed). */
QW_API const char *qw_pdf_view_text_normalized_text(
    const QwPdfViewTextSnapshot *snapshot, size_t *out_bytes);
QW_API size_t qw_pdf_view_text_normalized_utf16_units(
    const QwPdfViewTextSnapshot *snapshot);

/* UTF-16 offset <-> UTF-8 byte offset in the normalized text. */
QW_API QwStatus qw_pdf_view_text_normalized_u16_to_byte(
    const QwPdfViewTextSnapshot *snapshot, size_t u16, size_t *out_byte);
QW_API QwStatus qw_pdf_view_text_normalized_byte_to_u16(
    const QwPdfViewTextSnapshot *snapshot, size_t byte, size_t *out_u16);

/* Logical UTF-16 range of the source that produced normalized unit `unit`
 * (0 <= unit < normalized utf16 length). */
QW_API QwStatus qw_pdf_view_text_normalized_unit_span(
    const QwPdfViewTextSnapshot *snapshot, size_t unit,
    size_t *out_logical_start, size_t *out_logical_end);

/* Normalized UTF-16 range -> logical UTF-16 range it covers (empty range, or
 * a range with no cluster, yields the empty logical range at the mapped
 * position). */
QW_API QwStatus qw_pdf_view_text_normalized_range_to_logical(
    const QwPdfViewTextSnapshot *snapshot, size_t norm_start,
    size_t norm_end, size_t *out_logical_start, size_t *out_logical_end);

/* Logical UTF-16 range -> normalized UTF-16 range. Normalized units whose
 * logical span intersects [logical_start, logical_end) are returned; a range
 * that was entirely removed (a line-break hyphen, a zero-width cluster) maps
 * to an empty range at the insertion point (start == end). */
QW_API QwStatus qw_pdf_view_text_logical_range_to_normalized(
    const QwPdfViewTextSnapshot *snapshot, size_t logical_start,
    size_t logical_end, size_t *out_norm_start, size_t *out_norm_end);

/*
 * Finds the first occurrence of `query` at or after normalized UTF-16 offset
 * `from_norm_u16`. The query is normalized with the page rules first; an
 * empty normalized query, a query longer than the text or an offset at the
 * end reports *out_found = 0. out_norm_start and out_norm_end receive the
 * match range in normalized UTF-16 units. Use
 * qw_pdf_view_text_select_normalized()
 * on the range to highlight the clusters / copy the source text. `error` is
 * optional; NULL snapshot/query or invalid UTF-8 query returns
 * QW_STATUS_ERR_INVALID_ARGUMENT (pdf/view/invalid_argument).
 */
QW_API QwStatus qw_pdf_view_text_search(
    const QwPdfViewTextSnapshot *snapshot, const char *query,
    size_t from_norm_u16, int *out_found, size_t *out_norm_start,
    size_t *out_norm_end, QwError *error);

/*
 * Hit testing
 * -----------
 * A point is tested against every cluster's selection_quad in page user space
 * (y up). The test is inclusive on edges within 1e-6 pt. A click inside a
 * cluster snaps the caret to the nearer logical end of that cluster along the
 * advance direction: the first half (t < 0.5) gives the logical start, the
 * second half (t >= 0.5) the logical end; for RTL clusters the logical start
 * is the visual right edge, so the mapping is mirrored. On a shared boundary
 * the cluster whose logical range starts at the caret is chosen (so an LTR
 * boundary selects the character to the right and an RTL boundary the
 * character to the left); at the outer end of a run the cluster ending at the
 * caret is chosen. A point outside every quad reports kind NONE (blank area);
 * a zero-advance cluster has a degenerate quad and is only hit within 0.05 pt
 * of that segment. All clusters are hit-testable regardless of visibility
 * (invisible, blank, semantic-only, unknown); visibility stays metadata.
 */
#define QW_PDF_VIEW_TEXT_HIT_NONE 0
#define QW_PDF_VIEW_TEXT_HIT_CLUSTER 1

typedef struct QwPdfViewTextHit {
    size_t struct_size;       /* input: sizeof(QwPdfViewTextHit) */
    int kind;                 /* QW_PDF_VIEW_TEXT_HIT_NONE / _CLUSTER */
    uint32_t cluster;         /* cluster id; QW_PDF_LAYOUT_NO_INDEX when NONE */
    uint32_t line;            /* line id in the snapshot line view */
    size_t caret_u16;         /* logical UTF-16 caret offset */
    int caret_after;          /* 1: caret at the cluster's logical end */
    int reversed_direction;   /* 1: cluster direction is RTL */
} QwPdfViewTextHit;

/* Hit test in page user space. */
QW_API QwStatus qw_pdf_view_text_hit_test(
    const QwPdfViewTextSnapshot *snapshot, double user_x, double user_y,
    QwPdfViewTextHit *out_hit, QwError *error);

/*
 * Selection
 * ---------
 * A selection is a self-contained snapshot of the selected clusters in
 * logical order, their selection quads and the copied logical text.
 *
 * A logical UTF-16 range [min(anchor, focus), max(anchor, focus)) selects
 * every cluster whose logical UTF-16 range intersects it (cluster-boundary
 * expansion: a range that touches part of a cluster selects the whole
 * cluster, never splits a ligature, combining sequence, actual-text span or
 * surrogate pair). The copied text is the page logical source slice from the
 * first selected cluster's start to the last selected cluster's end, so it
 * includes any line breaks between selected clusters. A reversed selection
 * (anchor > focus) gives the same clusters and text with reversed = 1.
 *
 * A normalized range is mapped through the normalized-unit spans first and
 * then applied with the same cluster-boundary rule. A point selection runs
 * the hit test at both points and selects between the two carets; if either
 * point misses, no selection is produced (pdf/view/no_hit, *out_selection
 * NULL). Offsets past the end of the text are clamped.
 */
typedef struct QwPdfViewTextSelection QwPdfViewTextSelection;

QW_API QwStatus qw_pdf_view_text_select_logical(
    const QwPdfViewTextSnapshot *snapshot, size_t anchor_u16,
    size_t focus_u16, QwPdfViewTextSelection **out_selection, QwError *error);
QW_API QwStatus qw_pdf_view_text_select_normalized(
    const QwPdfViewTextSnapshot *snapshot, size_t norm_anchor_u16,
    size_t norm_focus_u16, QwPdfViewTextSelection **out_selection,
    QwError *error);
QW_API QwStatus qw_pdf_view_text_select_points(
    const QwPdfViewTextSnapshot *snapshot, double anchor_x, double anchor_y,
    double focus_x, double focus_y,
    QwPdfViewTextSelection **out_selection, QwError *error);
QW_API void qw_pdf_view_text_selection_free(
    QwPdfViewTextSelection *selection);

/* Selected cluster ids in logical order and their number. */
QW_API size_t qw_pdf_view_text_selection_cluster_count(
    const QwPdfViewTextSelection *selection);
QW_API uint32_t qw_pdf_view_text_selection_cluster(
    const QwPdfViewTextSelection *selection, size_t index);

/* Highlight quads (user space): one per selected cluster, in the same order
 * as the clusters; each equals that cluster's selection_quad. A highlight
 * quad IS the selection quad, so mapping it to display/device and back is a
 * pure transform. */
QW_API size_t qw_pdf_view_text_selection_quad_count(
    const QwPdfViewTextSelection *selection);
QW_API QwStatus qw_pdf_view_text_selection_quad(
    const QwPdfViewTextSelection *selection, size_t index,
    QwPdfLayoutQuad *out_quad);

/* Copied logical text (UTF-8, NUL-terminated, owned by the selection). */
QW_API const char *qw_pdf_view_text_selection_text(
    const QwPdfViewTextSelection *selection, size_t *out_bytes);
QW_API size_t qw_pdf_view_text_selection_utf16_units(
    const QwPdfViewTextSelection *selection);

/* anchor/focus are the offsets passed to the constructor (logical UTF-16 for
 * select_logical/select_points, normalized UTF-16 for select_normalized);
 * start/end are the expanded logical UTF-16 range used for the copied text
 * (equal to the requested range when no cluster is selected). */
QW_API size_t qw_pdf_view_text_selection_anchor_u16(
    const QwPdfViewTextSelection *selection);
QW_API size_t qw_pdf_view_text_selection_focus_u16(
    const QwPdfViewTextSelection *selection);
QW_API size_t qw_pdf_view_text_selection_start_u16(
    const QwPdfViewTextSelection *selection);
QW_API size_t qw_pdf_view_text_selection_end_u16(
    const QwPdfViewTextSelection *selection);
QW_API int qw_pdf_view_text_selection_reversed(
    const QwPdfViewTextSelection *selection);

/*
 * Coordinate mapping (user <-> display <-> device)
 * -------------------------------------------------
 * `user` is PDF page user space (points, y up, before /Rotate, /CropBox and
 * /UserUnit; the space of layout geometry and selection quads). `display` is the
 * rotated effective CropBox as a viewer shows it: origin top-left, x right,
 * y down, in points after /UserUnit, size display_width x display_height.
 * `device` is a viewport of display space (clipped to the display page),
 * optionally mirrored and scaled: local = display - viewport origin, mirrored
 * within the viewport, then multiplied by `scale`; the device extent is
 * ceil(viewport width * scale) by ceil(viewport height * scale), and pixel
 * (px, py) covers [px, px+1) x [py, py+1) with centre (px+0.5, py+0.5).
 * These are the same conventions and formulas as the PDF geometry module;
 * a NULL or zero-size viewport selects the full display page. A mapping is
 * built from the public page info (qw_pdf_view_page_info), so it also works
 * for pages without text. `from_space`/`to_space` accept
 * QW_PDF_VIEW_TEXT_SPACE_USER / _DISPLAY / _DEVICE.
 *
 * 0/180 rotation: display size = (crop width, crop height) * user_unit.
 * 90/270 rotation: display size = (crop height, crop width) * user_unit.
 */
typedef enum QwPdfViewTextSpace {
    QW_PDF_VIEW_TEXT_SPACE_USER = 0,
    QW_PDF_VIEW_TEXT_SPACE_DISPLAY = 1,
    QW_PDF_VIEW_TEXT_SPACE_DEVICE = 2
} QwPdfViewTextSpace;

typedef struct QwPdfViewTextMapping {
    size_t struct_size;       /* output: sizeof(QwPdfViewTextMapping) */
    QwPdfViewBox crop_box;    /* raw user-space CropBox */
    int rotation;             /* 0, 90, 180 or 270 (clockwise) */
    double user_unit;         /* /UserUnit, > 0 */
    double display_width;     /* display points */
    double display_height;    /* display points */
    QwPdfViewBox viewport;    /* clipped display-space viewport */
    double scale;             /* device pixels per display point, > 0 */
    int mirror_x;             /* 0/1 */
    int mirror_y;             /* 0/1 */
    int width;                /* device extent in pixels */
    int height;
} QwPdfViewTextMapping;

/* Builds a mapping from page info, a display-space viewport (NULL or a
 * zero-size box selects the full page), a positive finite scale and mirror
 * flags (0 or 1). Invalid arguments return QW_STATUS_ERR_INVALID_ARGUMENT
 * (pdf/view/invalid_argument). */
QW_API QwStatus qw_pdf_view_text_mapping_init(
    const QwPdfViewPageInfo *page_info, const QwPdfViewBox *viewport,
    double scale, int mirror_x, int mirror_y,
    QwPdfViewTextMapping *out_mapping, QwError *error);

/* Maps one point between any two spaces; out_x/out_y may not be NULL. A
 * non-finite point or an unknown space returns invalid argument. */
QW_API QwStatus qw_pdf_view_text_mapping_point(
    const QwPdfViewTextMapping *mapping, int from_space, double x, double y,
    int to_space, double *out_x, double *out_y);

/* Maps a quad corner by corner (corner order preserved). */
QW_API QwStatus qw_pdf_view_text_mapping_quad(
    const QwPdfViewTextMapping *mapping, int from_space,
    const QwPdfLayoutQuad *quad, int to_space, QwPdfLayoutQuad *out_quad);

/* Device pixel centre (px + 0.5, py + 0.5) -> page user space. */
QW_API QwStatus qw_pdf_view_text_mapping_device_center_to_user(
    const QwPdfViewTextMapping *mapping, int px, int py,
    double *out_x, double *out_y);

/* Convenience: hit test / point selection expressed in display or device
 * space; the point(s) are mapped to user space with `mapping` first. */
QW_API QwStatus qw_pdf_view_text_hit_test_space(
    const QwPdfViewTextSnapshot *snapshot,
    const QwPdfViewTextMapping *mapping, int space, double x, double y,
    QwPdfViewTextHit *out_hit, QwError *error);
QW_API QwStatus qw_pdf_view_text_select_points_space(
    const QwPdfViewTextSnapshot *snapshot,
    const QwPdfViewTextMapping *mapping, int space, double anchor_x,
    double anchor_y, double focus_x, double focus_y,
    QwPdfViewTextSelection **out_selection, QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_VIEW_PDF_VIEW_SEMANTIC_H */
