/*
 * K4 text snapshot (T08): K1 layout snapshot + visual line grouping + real
 * image inventory + diagnostics. See pdf_view_semantic.h for the contract.
 *
 * The legacy qw_pdf_view_page_text() in pdf_view.c is deliberately left
 * untouched (it is the fidelity projection used by the current consumers and
 * tests). This unit owns only the semantic view entry.
 */

#include "quirewise/pdf_view/pdf_view_semantic.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_view_internal.h"
#include "pdf_view_text_internal.h"

typedef struct T08LineBuild {
    double dir_x;
    double dir_y;
    double anchor;      /* first cluster origin projected on the perpendicular */
    double max_up;      /* largest selection-quad up length seen on the line */
    size_t paint_first;
    size_t paint_last;
} T08LineBuild;

typedef struct T08Order {
    size_t line;
    double pos;         /* origin projected on the line's baseline direction */
    size_t paint;       /* paint index (tie-break) */
    uint32_t cluster;
} T08Order;

static QwStatus t08_set_error(QwError *error, QwStatus status,
                              const char *code, const char *message) {
    if (error != NULL) {
        qw_error_set(error, status, code, message);
    }
    return status;
}

static int t08_unit_direction(double dx, double dy, double *out_x,
                              double *out_y) {
    double length = sqrt(dx * dx + dy * dy);
    if (!(length > 1e-6) || !isfinite(length)) {
        *out_x = 1.0;
        *out_y = 0.0;
        return 0;
    }
    *out_x = dx / length;
    *out_y = dy / length;
    return 1;
}

static double t08_up_length(const QwPdfLayoutCluster *cluster) {
    double dx = cluster->selection_quad.corner[3].x -
                cluster->selection_quad.corner[0].x;
    double dy = cluster->selection_quad.corner[3].y -
                cluster->selection_quad.corner[0].y;
    double length = sqrt(dx * dx + dy * dy);
    return length > 1e-6 && isfinite(length) ? length : 1.0;
}

static uint32_t t08_cluster_font(const QwPdfLayoutSnapshot *layout,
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

static int t08_is_unmapped(const QwPdfLayoutCluster *cluster) {
    return cluster->unicode_count == 0u ||
           cluster->mapping_source == QW_PDF_LAYOUT_MAP_NONE ||
           (cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_UNMAPPED) != 0u;
}

/* Encodes one Unicode scalar as UTF-8; returns bytes written, 0 for U+0000 or
 * an invalid scalar (never truncates a multi-byte sequence). */
static size_t t08_utf8(uint32_t scalar, char *out) {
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

static int t08_order_compare(const void *left, const void *right) {
    const T08Order *a = (const T08Order *)left;
    const T08Order *b = (const T08Order *)right;
    if (a->line != b->line) {
        return a->line < b->line ? -1 : 1;
    }
    if (a->pos != b->pos) {
        return a->pos < b->pos ? -1 : 1;
    }
    if (a->paint != b->paint) {
        return a->paint < b->paint ? -1 : 1;
    }
    return 0;
}

static void t08_snapshot_destroy(QwPdfViewTextSnapshot *snapshot) {
    if (snapshot == NULL) {
        return;
    }
    if (snapshot->owner != NULL) {
        qw_pdf_view_budget_release(snapshot->owner, snapshot->reserved);
    }
    qw_pdf_view_text_release(snapshot);
    free(snapshot->lines);
    free(snapshot->cluster_line);
    free(snapshot->line_clusters);
    free(snapshot->line_cluster_first);
    free(snapshot->line_skip);
    free(snapshot->text_buffer);
    qw_pdf_semantic_result_destroy(snapshot->semantic);
    free(snapshot);
}

static void t08_bbox_add_point(QwPdfViewBox *box, double x, double y,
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

static void t08_bbox_add_quad(QwPdfViewBox *box, const QwPdfLayoutQuad *quad,
                              int *initialized) {
    size_t corner;
    for (corner = 0u; corner < 4u; ++corner) {
        t08_bbox_add_point(box, quad->corner[corner].x,
                           quad->corner[corner].y, initialized);
    }
}

static void t08_bbox_add_rect(QwPdfViewBox *box, const QwPdfLayoutRect *rect,
                              int *initialized) {
    t08_bbox_add_point(box, rect->x0, rect->y0, initialized);
    t08_bbox_add_point(box, rect->x1, rect->y1, initialized);
}

QwStatus qw_pdf_view_page_text_snapshot(QwPdfViewDoc *doc, size_t page_index,
                                        unsigned flags,
                                        QwPdfViewTextSnapshot **out_snapshot,
                                        QwError *error) {
    QwArena *arena;
    QwPdfSemanticResult *semantic = NULL;
    QwPdfSemanticInfo semantic_info;
    const QwPdfLayoutSnapshot *layout;
    const QwPdfPage *page;
    QwPdfViewTextSnapshot *snapshot;
    T08LineBuild *build = NULL;
    T08Order *order = NULL;
    size_t cluster_count;
    size_t index;
    size_t line;
    size_t visible_clusters = 0u;
    size_t text_capacity;
    size_t text_used = 0u;
    size_t current_line = (size_t)-1;
    size_t estimate;
    int complex_applied = 0;
    int complex_fallback = 0;
    int reading_order = 0;
    unsigned semantic_flags = flags;
    QwStatus status;

    if (out_snapshot == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_snapshot = NULL;
    if (doc == NULL || doc->document == NULL) {
        return t08_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             "pdf/invalid_argument",
                             "page text snapshot requires a document handle");
    }
    reading_order =
        (flags & QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER) != 0u;
    semantic_flags = flags & ~(unsigned)QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER;
    if ((semantic_flags & ~(unsigned)QW_PDF_TEXT_SKIP_GLYPH_IMAGES) != 0u) {
        return t08_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             "pdf/invalid_argument",
                             "unknown page text snapshot flag");
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return t08_set_error(error, QW_STATUS_ERR_SECURITY, "pdf/locked",
                             "the document is locked; unlock it first");
    }
    page = qw_pdf_page(doc->document, page_index);
    if (page == NULL) {
        return t08_set_error(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                             "pdf/invalid_argument",
                             "page index is out of range");
    }
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        return t08_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             "pdf/out_of_memory",
                             "cannot allocate the snapshot arena");
    }
    qw_error_clear(error);
    status = qw_pdf_extract_semantic(
        doc->document, page, arena,
        semantic_flags | (unsigned)QW_PDF_SEMANTIC_FLAG_COMPLEX_TEXT, NULL,
        &semantic, error);
    if (status == QW_STATUS_ERR_UNSUPPORTED) {
        /* The complex-text refinement only covers horizontal one-glyph-one-
         * source pages; vertical/mixed pages fall back to the base K1
         * snapshot (refinement flags report the fallback). */
        qw_error_clear(error);
        status = qw_pdf_extract_semantic(doc->document, page, arena,
                                         semantic_flags, NULL, &semantic,
                                         error);
        if (status == QW_STATUS_OK && semantic != NULL) {
            complex_fallback = 1;
        }
    } else if (status == QW_STATUS_OK && semantic != NULL) {
        complex_applied = 1;
    }
    qw_pdf_clear_font_cache(doc->document);
    qw_arena_destroy(arena);
    if (status != QW_STATUS_OK || semantic == NULL) {
        return status != QW_STATUS_OK ? status : QW_STATUS_ERR_INTERNAL;
    }
    memset(&semantic_info, 0, sizeof(semantic_info));
    if (qw_pdf_semantic_result_info(semantic, &semantic_info) != QW_STATUS_OK) {
        qw_pdf_semantic_result_destroy(semantic);
        return t08_set_error(error, QW_STATUS_ERR_INTERNAL,
                             "pdf/internal",
                             "cannot read the semantic extraction summary");
    }
    snapshot = (QwPdfViewTextSnapshot *)calloc(1u, sizeof(*snapshot));
    if (snapshot == NULL) {
        qw_pdf_semantic_result_destroy(semantic);
        return t08_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             "pdf/out_of_memory",
                             "cannot allocate the page text snapshot");
    }
    snapshot->semantic = semantic;
    snapshot->info.struct_size = sizeof(snapshot->info);
    snapshot->info.page_index = page_index;
    snapshot->info.page_count =
        qw_pdf_page_count(doc->document);
    snapshot->info.blank_cluster_count = semantic_info.blank_cluster_count;
    snapshot->info.invisible_cluster_count =
        semantic_info.invisible_cluster_count;
    snapshot->info.unknown_visibility_count =
        semantic_info.unknown_visibility_count;
    snapshot->info.glyphless_cluster_count =
        semantic_info.glyphless_cluster_count;
    snapshot->info.unmapped_cluster_count =
        semantic_info.unmapped_cluster_count;
    snapshot->info.type3_cluster_count = semantic_info.type3_cluster_count;
    snapshot->info.real_image_count = semantic_info.image_count;
    snapshot->info.xobject_image_count = semantic_info.xobject_image_count;
    snapshot->info.inline_image_count = semantic_info.inline_image_count;
    snapshot->info.form_image_count = semantic_info.form_image_count;
    snapshot->info.smask_image_count = semantic_info.smask_image_count;
    snapshot->info.synthetic_glyph_image_count = 0u;
    snapshot->info.diagnostic_count = semantic_info.diagnostic_count;

    cluster_count = semantic_info.cluster_count;
    layout = qw_pdf_semantic_layout(semantic);
    snapshot->info.cluster_count = cluster_count;
    snapshot->info.char_count = semantic_info.unicode_count;
    snapshot->info.glyph_count = semantic_info.glyph_count;
    snapshot->info.source_count = semantic_info.source_count;
    if (cluster_count == 0u) {
        complex_applied = 0;
        complex_fallback = 0;
    }
    if (cluster_count > 0u && layout != NULL) {
        build = (T08LineBuild *)calloc(cluster_count, sizeof(*build));
        order = (T08Order *)calloc(cluster_count, sizeof(*order));
        snapshot->cluster_line =
            (size_t *)malloc(cluster_count * sizeof(size_t));
        if (build == NULL || order == NULL ||
            snapshot->cluster_line == NULL) {
            free(build);
            free(order);
            t08_snapshot_destroy(snapshot);
            return t08_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "pdf/out_of_memory",
                                 "cannot allocate the line grouping arrays");
        }
        for (index = 0u; index < cluster_count; ++index) {
            const QwPdfLayoutCluster *cluster =
                qw_pdf_layout_cluster(layout, (uint32_t)index);
            double dir_x;
            double dir_y;
            double up;
            double perpendicular;
            double ref_x;
            double ref_y;
            size_t chosen = (size_t)-1;
            if (cluster == NULL) {
                snapshot->cluster_line[index] = (size_t)-1;
                continue;
            }
            (void)t08_unit_direction(cluster->baseline.dx, cluster->baseline.dy,
                                     &dir_x, &dir_y);
            up = t08_up_length(cluster);
            /* The selection cell start is the baseline origin for horizontal
             * text and the vertical writing origin for vertical text; the
             * outline origin of a vertical cluster is offset from its cell
             * and must not be used to group columns. */
            ref_x = cluster->selection_quad.corner[0].x;
            ref_y = cluster->selection_quad.corner[0].y;
            perpendicular = -dir_y * ref_x + dir_x * ref_y;
            for (line = 0u; line < snapshot->line_count; ++line) {
                double dot = build[line].dir_x * dir_x +
                             build[line].dir_y * dir_y;
                double tolerance;
                if (dot <= 0.98) {
                    continue;
                }
                tolerance = 0.4 * (up > build[line].max_up
                                       ? up
                                       : build[line].max_up);
                if (tolerance < 1.0) {
                    tolerance = 1.0;
                }
                if (fabs(perpendicular - build[line].anchor) <= tolerance) {
                    chosen = line;
                    break;
                }
            }
            if (chosen == (size_t)-1) {
                chosen = snapshot->line_count++;
                build[chosen].dir_x = dir_x;
                build[chosen].dir_y = dir_y;
                build[chosen].anchor = perpendicular;
                build[chosen].max_up = up;
                build[chosen].paint_first = index;
                build[chosen].paint_last = index;
            } else {
                if (up > build[chosen].max_up) {
                    build[chosen].max_up = up;
                }
                build[chosen].paint_last = index;
            }
            snapshot->cluster_line[index] = chosen;
        }
        snapshot->lines = (QwPdfViewTextLine *)calloc(
            snapshot->line_count, sizeof(QwPdfViewTextLine));
        snapshot->line_clusters =
            (uint32_t *)malloc(cluster_count * sizeof(uint32_t));
        snapshot->line_cluster_first =
            (size_t *)calloc(snapshot->line_count, sizeof(size_t));
        text_capacity = (size_t)semantic_info.unicode_count * 4u +
                        snapshot->line_count + 1u;
        snapshot->text_buffer = (char *)malloc(text_capacity);
        if (snapshot->lines == NULL || snapshot->line_clusters == NULL ||
            snapshot->line_cluster_first == NULL ||
            snapshot->text_buffer == NULL) {
            free(build);
            free(order);
            t08_snapshot_destroy(snapshot);
            return t08_set_error(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "pdf/out_of_memory",
                                 "cannot allocate the line records");
        }
        {
            size_t *cursor = snapshot->line_cluster_first;
            size_t running = 0u;
            for (index = 0u; index < cluster_count; ++index) {
                const QwPdfLayoutCluster *cluster =
                    qw_pdf_layout_cluster(layout, (uint32_t)index);
                size_t id = snapshot->cluster_line[index];
                if (cluster == NULL || id == (size_t)-1) {
                    continue;
                }
                order[index].line = id;
                {
                    double ref_x = cluster->selection_quad.corner[0].x;
                    double ref_y = cluster->selection_quad.corner[0].y;
                order[index].pos =
                    build[id].dir_x * ref_x + build[id].dir_y * ref_y;
                }
                order[index].paint = index;
                order[index].cluster = (uint32_t)index;
                cursor[id]++;
            }
            for (line = 0u; line < snapshot->line_count; ++line) {
                size_t count = cursor[line];
                cursor[line] = running;
                snapshot->lines[line].line_id = line;
                snapshot->lines[line].direction_x = build[line].dir_x;
                snapshot->lines[line].direction_y = build[line].dir_y;
                snapshot->lines[line].paint_first = build[line].paint_first;
                snapshot->lines[line].paint_last = build[line].paint_last;
                running += count;
            }
            qsort(order, cluster_count, sizeof(T08Order), t08_order_compare);
        }
        {
            size_t ordinal;
            for (ordinal = 0u; ordinal < cluster_count; ++ordinal) {
                const QwPdfLayoutCluster *cluster;
                QwPdfViewTextLine *current;
                uint32_t font_id;
                const QwPdfLayoutFont *font;
                if (order[ordinal].line != current_line) {
                    if (current_line != (size_t)-1) {
                        snapshot->text_buffer[text_used++] = '\0';
                    }
                    current_line = order[ordinal].line;
                    current = &snapshot->lines[current_line];
                    current->text = snapshot->text_buffer + text_used;
                }
                current = &snapshot->lines[current_line];
                cluster = qw_pdf_layout_cluster(layout, order[ordinal].cluster);
                if (cluster == NULL) {
                    continue;
                }
                {
                    size_t slot = snapshot->line_cluster_first[current_line] +
                                  current->cluster_count;
                    snapshot->line_clusters[slot] = order[ordinal].cluster;
                }
                if (current->cluster_count == 0u) {
                    int initialized = 0;
                    current->origin_x = cluster->selection_quad.corner[0].x;
                    current->origin_y = cluster->selection_quad.corner[0].y;
                    memset(&current->bbox, 0, sizeof(current->bbox));
                    t08_bbox_add_quad(&current->bbox, &cluster->selection_quad,
                                      &initialized);
                } else {
                    int initialized = 1;
                    t08_bbox_add_quad(&current->bbox, &cluster->selection_quad,
                                      &initialized);
                }
                current->cluster_count++;
                if (cluster->glyph_count > 0u) {
                    current->char_quad_count++;
                }
                switch (cluster->visibility) {
                case QW_PDF_LAYOUT_VISIBILITY_VISIBLE:
                    current->visible_count++;
                    if (cluster->glyph_count > 0u) {
                        visible_clusters++;
                    }
                    break;
                case QW_PDF_LAYOUT_VISIBILITY_INVISIBLE:
                    current->invisible_count++;
                    break;
                case QW_PDF_LAYOUT_VISIBILITY_BLANK:
                    current->blank_count++;
                    break;
                case QW_PDF_LAYOUT_VISIBILITY_UNKNOWN:
                    current->unknown_visibility_count++;
                    break;
                default:
                    break;
                }
                if (cluster->glyph_count == 0u) {
                    current->glyphless_count++;
                }
                if (t08_is_unmapped(cluster)) {
                    current->unmapped_count++;
                }
                font_id = t08_cluster_font(layout, cluster);
                font = qw_pdf_layout_font(layout, font_id);
                if (font != NULL && font->kind == QW_PDF_LAYOUT_FONT_TYPE3) {
                    current->type3_count++;
                }
                if ((cluster->ink_flags & QW_PDF_LAYOUT_INK_VALID) != 0u) {
                    int initialized =
                        current->ink_bbox.x1 > current->ink_bbox.x0 ||
                        current->ink_bbox.y1 > current->ink_bbox.y0;
                    t08_bbox_add_rect(&current->ink_bbox,
                                      &cluster->ink_bounds, &initialized);
                }
                {
                    const uint32_t *unicode = qw_pdf_layout_unicode(
                        layout, cluster->unicode_offset,
                        cluster->unicode_count);
                    uint32_t scalar_index;
                    for (scalar_index = 0u;
                         scalar_index < cluster->unicode_count; ++scalar_index) {
                        char encoded[4];
                        size_t written =
                            t08_utf8(unicode[scalar_index], encoded);
                        if (written == 0u) {
                            continue;
                        }
                        memcpy(snapshot->text_buffer + text_used, encoded,
                               written);
                        text_used += written;
                        current->char_count++;
                    }
                }
            }
            if (current_line != (size_t)-1) {
                snapshot->text_buffer[text_used++] = '\0';
            }
        }
        for (line = 0u; line < snapshot->line_count; ++line) {
            QwPdfViewTextLine *current = &snapshot->lines[line];
            current->text_bytes =
                current->text != NULL ? strlen(current->text) : 0u;
            if (current->ink_bbox.x1 <= current->ink_bbox.x0 &&
                current->ink_bbox.y1 <= current->ink_bbox.y0) {
                current->ink_bbox = current->bbox;
            }
        }
        free(build);
        free(order);
    }
    if (reading_order) {
        status = qw_pdf_view_text_apply_reading_order(
            snapshot, doc, page_index, semantic_flags, error);
        if (status != QW_STATUS_OK) {
            t08_snapshot_destroy(snapshot);
            return status;
        }
    }
    qw_error_clear(error);
    status = qw_pdf_view_text_prepare(snapshot, layout, error);
    if (status != QW_STATUS_OK) {
        t08_snapshot_destroy(snapshot);
        return status;
    }
    if (complex_fallback) {
        snapshot->refinement = QW_PDF_VIEW_TEXT_REFINE_BASE_FALLBACK;
    } else if (complex_applied) {
        snapshot->refinement = QW_PDF_VIEW_TEXT_REFINE_COMPLEX;
    } else {
        snapshot->refinement = QW_PDF_VIEW_TEXT_REFINE_NONE;
    }
    snapshot->info.line_count = snapshot->line_count;
    snapshot->info.flags = 0u;
    if (cluster_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_TEXT;
    }
    if (visible_clusters > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_VISIBLE_TEXT;
    }
    if (snapshot->info.invisible_cluster_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_INVISIBLE_TEXT;
    }
    if (snapshot->info.unknown_visibility_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_UNKNOWN_VISIBILITY;
    }
    if (snapshot->info.glyphless_cluster_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_GLYPHLESS_TEXT;
    }
    if (snapshot->info.unmapped_cluster_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_UNMAPPED_TEXT;
    }
    if (snapshot->info.type3_cluster_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_TYPE3_TEXT;
    }
    if (snapshot->info.real_image_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_REAL_IMAGES;
    }
    if (snapshot->info.inline_image_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_INLINE_IMAGES;
    }
    if (snapshot->info.form_image_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_FORM_IMAGES;
    }
    if (snapshot->info.smask_image_count > 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_HAS_SOFT_MASK_IMAGES;
    }
    if (snapshot->info.real_image_count > 0u && cluster_count == 0u) {
        snapshot->info.flags |= QW_PDF_VIEW_TEXT_FLAG_SCAN_ONLY;
    }
    if (reading_order) {
        /* The ordered line view replaced the visual line arrays; budget for
         * the worst-case ordered line text and the per-line skip flags. */
        text_used = (size_t)semantic_info.unicode_count * 4u +
                    snapshot->line_count + 1u;
    }
    estimate = sizeof(*snapshot);
    estimate += snapshot->line_count * (sizeof(QwPdfViewTextLine) +
                                        sizeof(size_t) + sizeof(QwPdfViewTextLine));
    estimate += snapshot->line_count; /* line_skip */
    estimate += cluster_count * (sizeof(size_t) + sizeof(uint32_t));
    estimate += text_used;
    estimate += (size_t)snapshot->info.real_image_count *
                (sizeof(QwPdfSemanticImage) + 96u);
    estimate += (size_t)snapshot->info.diagnostic_count * 96u;
    estimate += snapshot->text_reserved;
    if (estimate < sizeof(*snapshot)) {
        estimate = sizeof(*snapshot);
    }
    if (!qw_pdf_view_budget_ok(doc, estimate)) {
        t08_snapshot_destroy(snapshot);
        return t08_set_error(error, QW_STATUS_ERR_RESOURCE_LIMIT,
                             "pdf/resource_limit",
                             "page text snapshot exceeds the handle memory "
                             "budget");
    }
    snapshot->owner = doc;
    snapshot->reserved = estimate;
    qw_pdf_view_budget_charge(doc, estimate);
    *out_snapshot = snapshot;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_text_snapshot_free(QwPdfViewTextSnapshot *snapshot) {
    t08_snapshot_destroy(snapshot);
}

QwStatus qw_pdf_view_text_snapshot_info(
    const QwPdfViewTextSnapshot *snapshot,
    QwPdfViewTextSnapshotInfo *out_info) {
    if (out_info != NULL) {
        memset(out_info, 0, sizeof(*out_info));
        out_info->struct_size = sizeof(*out_info);
    }
    if (snapshot == NULL || out_info == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_info = snapshot->info;
    out_info->struct_size = sizeof(*out_info);
    return QW_STATUS_OK;
}

const QwPdfLayoutSnapshot *qw_pdf_view_text_layout(
    const QwPdfViewTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->semantic == NULL) {
        return NULL;
    }
    return qw_pdf_semantic_layout(snapshot->semantic);
}

size_t qw_pdf_view_text_line_count(
    const QwPdfViewTextSnapshot *snapshot) {
    return snapshot != NULL ? snapshot->line_count : 0u;
}

const QwPdfViewTextLine *qw_pdf_view_text_line(
    const QwPdfViewTextSnapshot *snapshot, size_t line) {
    if (snapshot == NULL || line >= snapshot->line_count) {
        return NULL;
    }
    return &snapshot->lines[line];
}

size_t qw_pdf_view_text_cluster_line(
    const QwPdfViewTextSnapshot *snapshot, uint32_t cluster) {
    if (snapshot == NULL || snapshot->cluster_line == NULL ||
        (size_t)cluster >= snapshot->info.cluster_count) {
        return (size_t)-1;
    }
    return snapshot->cluster_line[cluster];
}

uint32_t qw_pdf_view_text_line_cluster(
    const QwPdfViewTextSnapshot *snapshot, size_t line, size_t ordinal) {
    if (snapshot == NULL || snapshot->line_clusters == NULL ||
        line >= snapshot->line_count ||
        ordinal >= snapshot->lines[line].cluster_count) {
        return QW_PDF_LAYOUT_NO_INDEX;
    }
    return snapshot->line_clusters[snapshot->line_cluster_first[line] +
                                   ordinal];
}

size_t qw_pdf_view_text_image_count(
    const QwPdfViewTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->semantic == NULL) {
        return 0u;
    }
    return qw_pdf_semantic_image_count(snapshot->semantic);
}

const QwPdfSemanticImage *qw_pdf_view_text_image(
    const QwPdfViewTextSnapshot *snapshot, size_t index) {
    if (snapshot == NULL || snapshot->semantic == NULL) {
        return NULL;
    }
    return qw_pdf_semantic_image(snapshot->semantic, index);
}

size_t qw_pdf_view_text_diagnostic_count(
    const QwPdfViewTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->semantic == NULL) {
        return 0u;
    }
    return qw_pdf_semantic_diagnostic_count(snapshot->semantic);
}

const QwWarning *qw_pdf_view_text_diagnostic(
    const QwPdfViewTextSnapshot *snapshot, size_t index) {
    if (snapshot == NULL || snapshot->semantic == NULL) {
        return NULL;
    }
    return qw_pdf_semantic_diagnostic(snapshot->semantic, index);
}
