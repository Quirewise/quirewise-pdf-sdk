/*
 * K4 reading-order text ordering: builds the logical reading order for
 * one page from the page's K1 snapshot and the page analysis, then
 * rebuilds the snapshot's line view so that hit testing, selection, copy and
 * search traverse the page in reading order (column by column, structure
 * first when a valid structure tree maps, uncertainty preserved on conflicts
 * and ambiguous gutters).
 *
 * This unit owns only the ordering step. The entry, snapshot storage and the
 * interaction engine stay in pdf_view_semantic.c / pdf_view_text.c.
 */

#include "pdf_view_internal.h"
#include "pdf_view_text_internal.h"

#include "quirewise/pdf/pdf_reading_order.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int t14_set_error(QwError *error, int status, const char *code,
                         const char *message) {
    if (error != NULL) {
        qw_error_clear(error);
        error->status = (QwStatus)status;
        if (code != NULL) {
            strncpy(error->code, code, sizeof(error->code) - 1u);
            error->code[sizeof(error->code) - 1u] = '\0';
        }
        if (message != NULL) {
            strncpy(error->message, message, sizeof(error->message) - 1u);
            error->message[sizeof(error->message) - 1u] = '\0';
        }
    }
    return status;
}

static int t14_is_unmapped(const QwPdfLayoutCluster *cluster) {
    return cluster->unicode_count == 0u ||
           cluster->mapping_source == QW_PDF_LAYOUT_MAP_NONE ||
           (cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_UNMAPPED) != 0u;
}

/* Encodes one Unicode scalar as UTF-8; returns bytes written, 0 for U+0000 or
 * an invalid scalar (never truncates a multi-byte sequence). */
static size_t t14_utf8(uint32_t scalar, char *out) {
    if (scalar == 0u || scalar > 0x10FFFFu ||
        (scalar >= 0xD800u && scalar <= 0xDFFFu)) {
        return 0u;
    }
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

static uint32_t t14_cluster_font(const QwPdfLayoutSnapshot *layout,
                                 const QwPdfLayoutCluster *cluster) {
    const QwPdfLayoutGlyph *glyph;
    const QwPdfLayoutSourceChar *source;
    if (cluster->glyph_count > 0u) {
        glyph = qw_pdf_layout_glyph(layout, cluster->glyph_first);
        if (glyph != NULL) {
            return glyph->font;
        }
    }
    if (cluster->source_count > 0u) {
        source = qw_pdf_layout_source(layout, cluster->source_first);
        if (source != NULL) {
            return source->font;
        }
    }
    return QW_PDF_LAYOUT_NO_FONT;
}

static void t14_bbox_add_point(QwPdfViewBox *box, double x, double y,
                               int *initialized) {
    if (!*initialized) {
        box->x0 = box->x1 = x;
        box->y0 = box->y1 = y;
        *initialized = 1;
        return;
    }
    if (x < box->x0) box->x0 = x;
    if (x > box->x1) box->x1 = x;
    if (y < box->y0) box->y0 = y;
    if (y > box->y1) box->y1 = y;
}

static void t14_bbox_add_quad(QwPdfViewBox *box, const QwPdfLayoutQuad *quad,
                              int *initialized) {
    size_t corner;
    for (corner = 0u; corner < 4u; ++corner) {
        t14_bbox_add_point(box, quad->corner[corner].x,
                           quad->corner[corner].y, initialized);
    }
}

static void t14_bbox_add_rect(QwPdfViewBox *box, const QwPdfLayoutRect *rect,
                              int *initialized) {
    t14_bbox_add_point(box, rect->x0, rect->y0, initialized);
    t14_bbox_add_point(box, rect->x1, rect->y1, initialized);
}

/*
 * Rebuilds snapshot->lines / line_clusters / line_cluster_first /
 * cluster_line in reading order. `order` must have been built from the same
 * K1 snapshot that owns the clusters.
 */
static QwStatus t14_rebuild_lines(QwPdfViewTextSnapshot *snapshot,
                                  const QwPdfLayoutSnapshot *layout,
                                  const QwPdfReadingOrder *order,
                                  const QwPdfReadingOrderInfo *order_info,
                                  QwError *error) {
    size_t line_count = (size_t)order_info->line_count;
    size_t cluster_count = snapshot->info.cluster_count;
    size_t unicode_count = snapshot->info.char_count;
    size_t text_capacity;
    size_t text_used = 0u;
    size_t cluster_total = 0u;
    size_t index;
    QwPdfViewTextLine *lines;
    uint32_t *line_clusters;
    size_t *line_cluster_first;
    size_t *cluster_line;
    uint8_t *line_skip;
    char *text_buffer;

    if (line_count == 0u && cluster_count == 0u) {
        return QW_STATUS_OK;
    }
    if (line_count == 0u && cluster_count > 0u) {
        return (QwStatus)t14_set_error(
            error, QW_STATUS_ERR_INTERNAL, "pdf/view/internal",
            "reading order did not cover the page's text clusters");
    }
    text_capacity = unicode_count * 4u + line_count + 1u;
    lines = (QwPdfViewTextLine *)calloc(line_count, sizeof(*lines));
    line_clusters = (uint32_t *)malloc((cluster_count > 0u ? cluster_count : 1u) *
                                       sizeof(*line_clusters));
    line_cluster_first =
        (size_t *)calloc(line_count, sizeof(*line_cluster_first));
    cluster_line = (size_t *)malloc((cluster_count > 0u ? cluster_count : 1u) *
                                    sizeof(*cluster_line));
    line_skip = (uint8_t *)calloc(line_count, 1u);
    text_buffer = (char *)malloc(text_capacity);
    if (lines == NULL || line_clusters == NULL || line_cluster_first == NULL ||
        cluster_line == NULL || line_skip == NULL || text_buffer == NULL) {
        free(lines);
        free(line_clusters);
        free(line_cluster_first);
        free(cluster_line);
        free(line_skip);
        free(text_buffer);
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                       "pdf/view/out_of_memory",
                                       "cannot allocate reading-order lines");
    }
    for (index = 0u; index < cluster_count; ++index) {
        cluster_line[index] = (size_t)-1;
    }
    for (index = 0u; index < line_count; ++index) {
        const QwPdfReadingLine *reading =
            qw_pdf_reading_order_line(order, index);
        const QwPdfReadingBlock *block;
        QwPdfViewTextLine *out = &lines[index];
        size_t k;
        size_t first = cluster_total;
        int bbox_initialized = 0;
        int ink_initialized = 0;
        if (reading == NULL) {
            goto fail_internal;
        }
        block = qw_pdf_reading_order_block(order, reading->block);
        line_skip[index] =
            (block != NULL && block->copyable == 0) ? 1u : 0u;
        out->line_id = index;
        out->text = text_buffer + text_used;
        out->origin_x = reading->origin_x;
        out->origin_y = reading->origin_y;
        out->direction_x = reading->direction_x;
        out->direction_y = reading->direction_y;
        out->paint_first = reading->paint_first;
        out->paint_last = reading->paint_last;
        line_cluster_first[index] = first;
        for (k = 0u; k < reading->cluster_count; ++k) {
            uint32_t id = qw_pdf_reading_order_cluster(
                order, reading->cluster_first + k);
            const QwPdfLayoutCluster *cluster;
            const uint32_t *unicode;
            uint32_t scalar_index;
            uint32_t font_id;
            const QwPdfLayoutFont *font;
            if (id >= cluster_count || cluster_total >= cluster_count) {
                goto fail_internal;
            }
            cluster = qw_pdf_layout_cluster(layout, id);
            if (cluster == NULL) {
                goto fail_internal;
            }
            cluster_line[id] = index;
            line_clusters[cluster_total++] = id;
            out->cluster_count++;
            if (cluster->glyph_count > 0u) {
                out->char_quad_count++;
            }
            switch (cluster->visibility) {
            case QW_PDF_LAYOUT_VISIBILITY_VISIBLE:
                out->visible_count++;
                break;
            case QW_PDF_LAYOUT_VISIBILITY_INVISIBLE:
                out->invisible_count++;
                break;
            case QW_PDF_LAYOUT_VISIBILITY_BLANK:
                out->blank_count++;
                break;
            case QW_PDF_LAYOUT_VISIBILITY_UNKNOWN:
                out->unknown_visibility_count++;
                break;
            default:
                break;
            }
            if (cluster->glyph_count == 0u) {
                out->glyphless_count++;
            }
            if (t14_is_unmapped(cluster)) {
                out->unmapped_count++;
            }
            font_id = t14_cluster_font(layout, cluster);
            font = qw_pdf_layout_font(layout, font_id);
            if (font != NULL && font->kind == QW_PDF_LAYOUT_FONT_TYPE3) {
                out->type3_count++;
            }
            t14_bbox_add_quad(&out->bbox, &cluster->selection_quad,
                              &bbox_initialized);
            if ((cluster->ink_flags & QW_PDF_LAYOUT_INK_VALID) != 0u) {
                t14_bbox_add_rect(&out->ink_bbox, &cluster->ink_bounds,
                                  &ink_initialized);
            }
            unicode = qw_pdf_layout_unicode(layout, cluster->unicode_offset,
                                            cluster->unicode_count);
            for (scalar_index = 0u;
                 unicode != NULL && scalar_index < cluster->unicode_count;
                 ++scalar_index) {
                char encoded[4];
                size_t written = t14_utf8(unicode[scalar_index], encoded);
                if (written == 0u) {
                    continue;
                }
                if (text_used + written + 1u > text_capacity) {
                    goto fail_internal;
                }
                memcpy(text_buffer + text_used, encoded, written);
                text_used += written;
                out->char_count++;
            }
        }
        if (text_used + 1u > text_capacity) {
            goto fail_internal;
        }
        text_buffer[text_used++] = '\0';
        out->text_bytes = out->char_count == 0u ? 0u
                                                : strlen(out->text);
        if (!bbox_initialized) {
            memset(&out->bbox, 0, sizeof(out->bbox));
        }
        if (!ink_initialized) {
            out->ink_bbox = out->bbox;
        }
    }
    if (cluster_total != cluster_count) {
        goto fail_internal;
    }
    free(snapshot->lines);
    free(snapshot->line_clusters);
    free(snapshot->line_cluster_first);
    free(snapshot->cluster_line);
    free(snapshot->text_buffer);
    snapshot->lines = lines;
    snapshot->line_clusters = line_clusters;
    snapshot->line_cluster_first = line_cluster_first;
    snapshot->cluster_line = cluster_line;
    snapshot->text_buffer = text_buffer;
    snapshot->line_skip = line_skip;
    snapshot->line_count = line_count;
    (void)text_used;
    return QW_STATUS_OK;

fail_internal:
    free(lines);
    free(line_clusters);
    free(line_cluster_first);
    free(cluster_line);
    free(line_skip);
    free(text_buffer);
    return (QwStatus)t14_set_error(
        error, QW_STATUS_ERR_INTERNAL, "pdf/view/internal",
        "reading-order line view does not match the page's text clusters");
}

QwStatus qw_pdf_view_text_apply_reading_order(
    struct QwPdfViewTextSnapshot *snapshot, QwPdfViewDoc *doc,
    size_t page_index, unsigned semantic_flags, QwError *error) {
    QwArena *arena;
    QwPdfPageAnalysis *analysis = NULL;
    QwPdfReadingOrder *order = NULL;
    QwPdfReadingOrderInfo order_info;
    const QwPdfLayoutSnapshot *layout;
    const QwPdfPage *page;
    QwError local;
    QwStatus status;
    if (snapshot == NULL || doc == NULL || doc->document == NULL) {
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                                       "pdf/view/invalid_argument",
                                       "reading-order snapshot needs a document");
    }
    if (snapshot->reading_order) {
        return QW_STATUS_OK;
    }
    page = qw_pdf_page(doc->document, page_index);
    if (page == NULL) {
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                                       "pdf/view/invalid_argument",
                                       "page index is out of range");
    }
    layout = qw_pdf_view_text_layout(snapshot);
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                       "pdf/view/out_of_memory",
                                       "cannot allocate the reading-order arena");
    }
    qw_error_clear(&local);
    status = qw_pdf_analyze_page(
        doc->document, page, arena,
        semantic_flags & (unsigned)QW_PDF_TEXT_SKIP_GLYPH_IMAGES, NULL,
        &analysis, &local);
    if (status == QW_STATUS_ERR_OUT_OF_MEMORY) {
        qw_arena_destroy(arena);
        qw_pdf_page_analysis_destroy(analysis);
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                       "pdf/view/out_of_memory",
                                       "cannot analyse the page for reading order");
    }
    if (status != QW_STATUS_OK || analysis == NULL) {
        /* Structure hints are optional: fall back to geometric inference. */
        qw_pdf_page_analysis_destroy(analysis);
        analysis = NULL;
        qw_error_clear(&local);
    }
    /* ActualText and glyphless SEMANTIC_ONLY text are already carried by the
     * K1 snapshot (complex refinement where available, base otherwise); the
     * page analysis is used for structure order and artifact hints only. */
    status = qw_pdf_reading_order_build(layout, analysis, 0u, &order, error);
    qw_pdf_page_analysis_destroy(analysis);
    qw_arena_destroy(arena);
    if (status != QW_STATUS_OK || order == NULL) {
        qw_pdf_reading_order_destroy(order);
        return status != QW_STATUS_OK ? status : QW_STATUS_ERR_INTERNAL;
    }
    memset(&order_info, 0, sizeof(order_info));
    order_info.struct_size = sizeof(order_info);
    status = qw_pdf_reading_order_info(order, &order_info);
    if (status != QW_STATUS_OK) {
        qw_pdf_reading_order_destroy(order);
        return (QwStatus)t14_set_error(error, QW_STATUS_ERR_INTERNAL,
                                       "pdf/view/internal",
                                       "cannot read the reading-order summary");
    }
    status = t14_rebuild_lines(snapshot, layout, order, &order_info, error);    if (status == QW_STATUS_OK) {
        snapshot->reading_order = 1;
        snapshot->reading_order_flags = order_info.flags;
    }
    qw_pdf_reading_order_destroy(order);
    return status;
}

int qw_pdf_view_text_reading_order_mode(
    const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->reading_order : 0;
}

uint32_t qw_pdf_view_text_reading_order_flags(
    const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->reading_order_flags : 0u;
}
