/* SPDX-License-Identifier: Apache-2.0
 * Copyright 2026 LumaLeaf. See ../../LICENSE and ../../NOTICE.
 */
/*
 * Quirewise shared library: text snapshot, reading order, interaction,
 * coordinate mapping and real-image inventory (qwv ABI 3).
 *
 * The view layer owns the semantic snapshot and its interaction tables; this
 * unit owns only the opaque qwv wrappers and the stable value-structure
 * boundary. No view pointer is exposed to callers.
 */

#include <stdlib.h>
#include <string.h>

#define QWV_SHARED_EXPORTS 1
#include "quirewise/qwv.h"

#include "quirewise/pdf/pdf_layout.h"
#include "quirewise/pdf/pdf_semantic.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/pdf_view/pdf_view_semantic.h"

struct QwvTextSnapshot {
    QwPdfViewTextSnapshot *view;
    QwPdfViewTextSnapshotInfo info;
    uint32_t reading_order_mode;
    uint32_t reading_order_flags;
};

struct QwvTextSelection {
    QwPdfViewTextSelection *view;
};

static int qwv_text_header_ok(const void *ptr, size_t size,
                              uint32_t abi_version, uint32_t reserved,
                              int *out_status) {
    const size_t *size_field = (const size_t *)ptr;
    const uint32_t *abi_field;
    const uint32_t *reserved_field;
    if (ptr == NULL) {
        *out_status = QWV_STATUS_ERR_INVALID_ARGUMENT;
        return 0;
    }
    if (*size_field != size) {
        *out_status = QWV_STATUS_ERR_STRUCT_SIZE;
        return 0;
    }
    abi_field = (const uint32_t *)((const unsigned char *)ptr + sizeof(size_t));
    if (*abi_field != abi_version) {
        *out_status = QWV_STATUS_ERR_ABI_MISMATCH;
        return 0;
    }
    reserved_field = abi_field + 1;
    if (*reserved_field != reserved) {
        *out_status = QWV_STATUS_ERR_INVALID_ARGUMENT;
        return 0;
    }
    *out_status = QWV_STATUS_OK;
    return 1;
}

int qwv_text_snapshot_open(void *doc, size_t page_index, uint32_t flags,
                           QwvTextSnapshot **out_snapshot) {
    QwvTextSnapshot *wrapper;
    QwPdfViewTextSnapshot *view = NULL;
    unsigned view_flags = 0u;
    QwStatus status;
    QwError local_error;

    if (out_snapshot == NULL) {
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_snapshot = NULL;
    if (doc == NULL || (flags & ~QWV_TEXT_SNAPSHOT_FLAGS_KNOWN) != 0u)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    if ((flags & QWV_TEXT_SNAPSHOT_READING_ORDER) != 0u)
        view_flags |= QW_PDF_VIEW_TEXT_SNAPSHOT_FLAG_READING_ORDER;
    if ((flags & QWV_TEXT_SNAPSHOT_SKIP_GLYPH_IMAGES) != 0u)
        view_flags |= QW_PDF_TEXT_SKIP_GLYPH_IMAGES;
    qw_error_clear(&local_error);
    status = qw_pdf_view_page_text_snapshot((QwPdfViewDoc *)doc, page_index,
                                            view_flags, &view, &local_error);
    if (status != QW_STATUS_OK)
        return (int)status;
    wrapper = (QwvTextSnapshot *)calloc(1u, sizeof(*wrapper));
    if (wrapper == NULL) {
        qw_pdf_view_page_text_snapshot_free(view);
        return QWV_STATUS_ERR_OUT_OF_MEMORY;
    }
    wrapper->view = view;
    wrapper->info.struct_size = sizeof(wrapper->info);
    if (qw_pdf_view_text_snapshot_info(view, &wrapper->info) != QW_STATUS_OK) {
        qw_pdf_view_page_text_snapshot_free(view);
        free(wrapper);
        return QWV_STATUS_ERR_INTERNAL;
    }
    wrapper->reading_order_mode =
        (uint32_t)qw_pdf_view_text_reading_order_mode(view);
    wrapper->reading_order_flags =
        qw_pdf_view_text_reading_order_flags(view);
    *out_snapshot = wrapper;
    return QWV_STATUS_OK;
}

void qwv_text_snapshot_close(QwvTextSnapshot *snapshot) {
    if (snapshot == NULL)
        return;
    qw_pdf_view_page_text_snapshot_free(snapshot->view);
    free(snapshot);
}

int qwv_text_info(const QwvTextSnapshot *snapshot, QwvTextInfo *out_info) {
    const QwPdfViewTextSnapshotInfo *info;
    int gate;
    if (!qwv_text_header_ok(out_info, sizeof(*out_info), QWV_ABI_VERSION, 0u,
                            &gate))
        return gate;
    memset(out_info, 0, sizeof(*out_info));
    out_info->struct_size = sizeof(*out_info);
    out_info->abi_version = QWV_ABI_VERSION;
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    info = &snapshot->info;
    out_info->page_index = info->page_index;
    out_info->page_count = info->page_count;
    out_info->line_count = info->line_count;
    out_info->cluster_count = info->cluster_count;
    out_info->char_count = info->char_count;
    out_info->glyph_count = info->glyph_count;
    out_info->source_count = info->source_count;
    out_info->blank_cluster_count = info->blank_cluster_count;
    out_info->invisible_cluster_count = info->invisible_cluster_count;
    out_info->unknown_visibility_count = info->unknown_visibility_count;
    out_info->glyphless_cluster_count = info->glyphless_cluster_count;
    out_info->unmapped_cluster_count = info->unmapped_cluster_count;
    out_info->type3_cluster_count = info->type3_cluster_count;
    out_info->real_image_count = info->real_image_count;
    out_info->xobject_image_count = info->xobject_image_count;
    out_info->inline_image_count = info->inline_image_count;
    out_info->form_image_count = info->form_image_count;
    out_info->smask_image_count = info->smask_image_count;
    out_info->synthetic_glyph_image_count = info->synthetic_glyph_image_count;
    out_info->diagnostic_count = info->diagnostic_count;
    out_info->flags = info->flags;
    out_info->refinement = qw_pdf_view_text_refinement(snapshot->view);
    out_info->reading_order_flags = snapshot->reading_order_flags;
    out_info->reading_order_mode = snapshot->reading_order_mode;
    return QWV_STATUS_OK;
}

size_t qwv_text_line_count(const QwvTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->view == NULL)
        return 0u;
    return qw_pdf_view_text_line_count(snapshot->view);
}

int qwv_text_line(const QwvTextSnapshot *snapshot, size_t index,
                  QwvTextLine *out_line) {
    const QwPdfViewTextLine *line;
    int gate;
    if (!qwv_text_header_ok(out_line, sizeof(*out_line), QWV_ABI_VERSION, 0u,
                            &gate))
        return gate;
    memset(out_line, 0, sizeof(*out_line));
    out_line->struct_size = sizeof(*out_line);
    out_line->abi_version = QWV_ABI_VERSION;
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    line = qw_pdf_view_text_line(snapshot->view, index);
    if (line == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    out_line->line_id = line->line_id;
    out_line->text = line->text;
    out_line->text_bytes = line->text_bytes;
    out_line->char_count = line->char_count;
    out_line->bbox.x0 = line->bbox.x0;
    out_line->bbox.y0 = line->bbox.y0;
    out_line->bbox.x1 = line->bbox.x1;
    out_line->bbox.y1 = line->bbox.y1;
    out_line->ink_bbox.x0 = line->ink_bbox.x0;
    out_line->ink_bbox.y0 = line->ink_bbox.y0;
    out_line->ink_bbox.x1 = line->ink_bbox.x1;
    out_line->ink_bbox.y1 = line->ink_bbox.y1;
    out_line->origin_x = line->origin_x;
    out_line->origin_y = line->origin_y;
    out_line->direction_x = line->direction_x;
    out_line->direction_y = line->direction_y;
    out_line->cluster_count = line->cluster_count;
    out_line->char_quad_count = line->char_quad_count;
    out_line->visible_count = line->visible_count;
    out_line->invisible_count = line->invisible_count;
    out_line->blank_count = line->blank_count;
    out_line->unknown_visibility_count = line->unknown_visibility_count;
    out_line->glyphless_count = line->glyphless_count;
    out_line->unmapped_count = line->unmapped_count;
    out_line->type3_count = line->type3_count;
    out_line->paint_first = line->paint_first;
    out_line->paint_last = line->paint_last;
    return QWV_STATUS_OK;
}

size_t qwv_text_cluster_count(const QwvTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->view == NULL)
        return 0u;
    return snapshot->info.cluster_count;
}

int qwv_text_cluster(const QwvTextSnapshot *snapshot, size_t index,
                     QwvTextCluster *out_cluster) {
    const QwPdfLayoutSnapshot *layout;
    const QwPdfLayoutCluster *cluster;
    size_t line;
    size_t start = 0u;
    size_t end = 0u;
    int gate;
    int status;

    if (!qwv_text_header_ok(out_cluster, sizeof(*out_cluster), QWV_ABI_VERSION,
                            0u, &gate))
        return gate;
    memset(out_cluster, 0, sizeof(*out_cluster));
    out_cluster->struct_size = sizeof(*out_cluster);
    out_cluster->abi_version = QWV_ABI_VERSION;
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    layout = qw_pdf_view_text_layout(snapshot->view);
    cluster = layout != NULL ? qw_pdf_layout_cluster(layout, (uint32_t)index)
                             : NULL;
    if (cluster == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    out_cluster->cluster = cluster->id;
    line = qw_pdf_view_text_cluster_line(snapshot->view, cluster->id);
    out_cluster->line = line == (size_t)-1 ? UINT32_MAX : (uint32_t)line;
    out_cluster->visibility = (QwvTextVisibility)cluster->visibility;
    out_cluster->writing_mode = (QwvTextWritingMode)cluster->writing_mode;
    out_cluster->direction = (QwvTextDirection)cluster->direction;
    if ((cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_GLYPHLESS) != 0u ||
        cluster->glyph_count == 0u)
        out_cluster->flags |= QWV_TEXT_CLUSTER_FLAG_GLYPHLESS;
    if ((cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_UNMAPPED) != 0u ||
        cluster->unicode_count == 0u)
        out_cluster->flags |= QWV_TEXT_CLUSTER_FLAG_UNMAPPED;
    if ((cluster->flags & QW_PDF_LAYOUT_CLUSTER_FLAG_SEMANTIC_ONLY) != 0u ||
        cluster->visibility == QW_PDF_LAYOUT_VISIBILITY_SEMANTIC_ONLY)
        out_cluster->flags |= QWV_TEXT_CLUSTER_FLAG_SEMANTIC_ONLY;
    if (cluster->source_count > 0u) {
        const QwPdfLayoutSourceChar *source =
            qw_pdf_layout_source(layout, cluster->source_first);
        if (source != NULL && source->font != QW_PDF_LAYOUT_NO_FONT) {
            const QwPdfLayoutFont *font =
                qw_pdf_layout_font(layout, source->font);
            if (font != NULL && font->kind == QW_PDF_LAYOUT_FONT_TYPE3)
                out_cluster->flags |= QWV_TEXT_CLUSTER_FLAG_TYPE3;
        }
    }
    out_cluster->glyph_count = cluster->glyph_count;
    out_cluster->source_count = cluster->source_count;
    status = qw_pdf_view_text_cluster_u16_range(snapshot->view, cluster->id,
                                                &start, &end);
    if (status == QW_STATUS_OK) {
        out_cluster->u16_start = start;
        out_cluster->u16_end = end;
    }
    status = qw_pdf_view_text_cluster_byte_range(snapshot->view, cluster->id,
                                                 &start, &end);
    if (status == QW_STATUS_OK) {
        out_cluster->byte_start = start;
        out_cluster->byte_end = end;
    }
    out_cluster->origin_x = cluster->origin.x;
    out_cluster->origin_y = cluster->origin.y;
    out_cluster->baseline_x = cluster->baseline.dx;
    out_cluster->baseline_y = cluster->baseline.dy;
    out_cluster->advance_x = cluster->advance.dx;
    out_cluster->advance_y = cluster->advance.dy;
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            out_cluster->quad.x[i] = cluster->selection_quad.corner[i].x;
            out_cluster->quad.y[i] = cluster->selection_quad.corner[i].y;
        }
    }
    return QWV_STATUS_OK;
}

size_t qwv_text_cluster_line(const QwvTextSnapshot *snapshot,
                             uint32_t cluster) {
    if (snapshot == NULL || snapshot->view == NULL)
        return (size_t)-1;
    return qw_pdf_view_text_cluster_line(snapshot->view, cluster);
}

uint32_t qwv_text_line_cluster(const QwvTextSnapshot *snapshot, size_t line,
                               size_t ordinal) {
    if (snapshot == NULL || snapshot->view == NULL)
        return UINT32_MAX;
    return qw_pdf_view_text_line_cluster(snapshot->view, line, ordinal);
}

size_t qwv_text_image_count(const QwvTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->view == NULL)
        return 0u;
    return qw_pdf_view_text_image_count(snapshot->view);
}

int qwv_text_image(const QwvTextSnapshot *snapshot, size_t index,
                   QwvImageInfo *out_image) {
    const QwPdfSemanticImage *image;
    int gate;
    if (!qwv_text_header_ok(out_image, sizeof(*out_image), QWV_ABI_VERSION, 0u,
                            &gate))
        return gate;
    memset(out_image, 0, sizeof(*out_image));
    out_image->struct_size = sizeof(*out_image);
    out_image->abi_version = QWV_ABI_VERSION;
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    image = qw_pdf_view_text_image(snapshot->view, index);
    if (image == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    out_image->kind = (QwvImageKind)image->kind;
    out_image->flags = image->flags;
    out_image->paint_index = image->paint_index;
    out_image->occurrence = image->occurrence;
    out_image->inline_index = image->inline_index;
    out_image->scope_kind = image->scope_kind;
    out_image->scope_depth = image->scope_depth;
    out_image->object_number = image->object_number;
    out_image->generation = image->generation;
    out_image->scope_object_number = image->scope_object_number;
    out_image->scope_generation = image->scope_generation;
    out_image->inline_offset = image->inline_offset;
    out_image->resource_name = image->resource_name;
    out_image->scope_name = image->scope_name;
    out_image->blend_mode = image->blend_mode;
    out_image->bbox.x0 = image->bbox.x0;
    out_image->bbox.y0 = image->bbox.y0;
    out_image->bbox.x1 = image->bbox.x1;
    out_image->bbox.y1 = image->bbox.y1;
    {
        size_t i;
        for (i = 0u; i < 4u; ++i) {
            out_image->quad.x[i] = image->quad.corner[i].x;
            out_image->quad.y[i] = image->quad.corner[i].y;
        }
    }
    out_image->pixel_width = image->pixel_width;
    out_image->pixel_height = image->pixel_height;
    out_image->bits_per_component = image->bits_per_component;
    out_image->color_components = image->color_components;
    out_image->is_image_mask = image->is_image_mask;
    out_image->has_smask = image->has_smask;
    out_image->has_oc = image->has_oc;
    out_image->oc_visible = image->oc_visible;
    out_image->smask_object_number = image->smask_object_number;
    out_image->smask_generation = image->smask_generation;
    out_image->fill_alpha = image->fill_alpha;
    out_image->stroke_alpha = image->stroke_alpha;
    return QWV_STATUS_OK;
}

size_t qwv_text_diagnostic_count(const QwvTextSnapshot *snapshot) {
    if (snapshot == NULL || snapshot->view == NULL)
        return 0u;
    return qw_pdf_view_text_diagnostic_count(snapshot->view);
}

int qwv_text_diagnostic(const QwvTextSnapshot *snapshot, size_t index,
                        QwvDiagnostic *out_diagnostic) {
    const QwWarning *warning;
    if (out_diagnostic == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(out_diagnostic, 0, sizeof(*out_diagnostic));
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    warning = qw_pdf_view_text_diagnostic(snapshot->view, index);
    if (warning == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    out_diagnostic->severity = 1u;
    out_diagnostic->code = warning->code;
    out_diagnostic->message = warning->message;
    out_diagnostic->location = warning->location;
    return QWV_STATUS_OK;
}

const char *qwv_text_source_text(const QwvTextSnapshot *snapshot,
                                 size_t *out_bytes) {
    if (out_bytes != NULL)
        *out_bytes = 0u;
    if (snapshot == NULL || snapshot->view == NULL)
        return NULL;
    return qw_pdf_view_text_source_text(snapshot->view, out_bytes);
}

size_t qwv_text_source_utf16_units(const QwvTextSnapshot *snapshot) {
    return snapshot != NULL && snapshot->view != NULL
               ? qw_pdf_view_text_source_utf16_units(snapshot->view)
               : 0u;
}

int qwv_text_source_u16_to_byte(const QwvTextSnapshot *snapshot, size_t u16,
                                size_t *out_byte) {
    if (snapshot == NULL || snapshot->view == NULL || out_byte == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_source_u16_to_byte(snapshot->view, u16,
                                                    out_byte);
}

int qwv_text_source_byte_to_u16(const QwvTextSnapshot *snapshot, size_t byte,
                                size_t *out_u16) {
    if (snapshot == NULL || snapshot->view == NULL || out_u16 == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_source_byte_to_u16(snapshot->view, byte,
                                                    out_u16);
}

int qwv_text_cluster_u16_range(const QwvTextSnapshot *snapshot,
                               uint32_t cluster, size_t *out_start,
                               size_t *out_end) {
    if (snapshot == NULL || snapshot->view == NULL || out_start == NULL ||
        out_end == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_cluster_u16_range(snapshot->view, cluster,
                                                   out_start, out_end);
}

int qwv_text_cluster_byte_range(const QwvTextSnapshot *snapshot,
                                uint32_t cluster, size_t *out_start,
                                size_t *out_end) {
    if (snapshot == NULL || snapshot->view == NULL || out_start == NULL ||
        out_end == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_cluster_byte_range(snapshot->view, cluster,
                                                    out_start, out_end);
}

int qwv_text_cluster_quad(const QwvTextSnapshot *snapshot, uint32_t cluster,
                          QwvQuad *out_quad) {
    QwPdfLayoutQuad quad;
    size_t i;
    int status;
    if (snapshot == NULL || snapshot->view == NULL || out_quad == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&quad, 0, sizeof(quad));
    status = qw_pdf_view_text_cluster_quad(snapshot->view, cluster, &quad);
    if (status != QW_STATUS_OK)
        return (int)status;
    for (i = 0u; i < 4u; ++i) {
        out_quad->x[i] = quad.corner[i].x;
        out_quad->y[i] = quad.corner[i].y;
    }
    return QWV_STATUS_OK;
}

const char *qwv_text_normalized_text(const QwvTextSnapshot *snapshot,
                                     size_t *out_bytes) {
    if (out_bytes != NULL)
        *out_bytes = 0u;
    if (snapshot == NULL || snapshot->view == NULL)
        return NULL;
    return qw_pdf_view_text_normalized_text(snapshot->view, out_bytes);
}

size_t qwv_text_normalized_utf16_units(const QwvTextSnapshot *snapshot) {
    return snapshot != NULL && snapshot->view != NULL
               ? qw_pdf_view_text_normalized_utf16_units(snapshot->view)
               : 0u;
}

int qwv_text_normalized_u16_to_byte(const QwvTextSnapshot *snapshot,
                                    size_t u16, size_t *out_byte) {
    if (snapshot == NULL || snapshot->view == NULL || out_byte == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_normalized_u16_to_byte(snapshot->view, u16,
                                                        out_byte);
}

int qwv_text_normalized_byte_to_u16(const QwvTextSnapshot *snapshot,
                                    size_t byte, size_t *out_u16) {
    if (snapshot == NULL || snapshot->view == NULL || out_u16 == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_normalized_byte_to_u16(snapshot->view, byte,
                                                        out_u16);
}

int qwv_text_normalized_unit_span(const QwvTextSnapshot *snapshot,
                                  size_t unit, size_t *out_logical_start,
                                  size_t *out_logical_end) {
    if (snapshot == NULL || snapshot->view == NULL ||
        out_logical_start == NULL || out_logical_end == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_normalized_unit_span(
        snapshot->view, unit, out_logical_start, out_logical_end);
}

int qwv_text_normalized_range_to_logical(const QwvTextSnapshot *snapshot,
                                         size_t norm_start, size_t norm_end,
                                         size_t *out_logical_start,
                                         size_t *out_logical_end) {
    if (snapshot == NULL || snapshot->view == NULL ||
        out_logical_start == NULL || out_logical_end == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_normalized_range_to_logical(
        snapshot->view, norm_start, norm_end, out_logical_start,
        out_logical_end);
}

int qwv_text_logical_range_to_normalized(const QwvTextSnapshot *snapshot,
                                         size_t logical_start,
                                         size_t logical_end,
                                         size_t *out_norm_start,
                                         size_t *out_norm_end) {
    if (snapshot == NULL || snapshot->view == NULL || out_norm_start == NULL ||
        out_norm_end == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    return (int)qw_pdf_view_text_logical_range_to_normalized(
        snapshot->view, logical_start, logical_end, out_norm_start,
        out_norm_end);
}

int qwv_text_search(const QwvTextSnapshot *snapshot, const char *query,
                    size_t from_norm_u16, QwvTextSearchResult *out_result) {
    int found = 0;
    size_t start = 0u;
    size_t end = 0u;
    int gate;
    QwStatus status;

    if (!qwv_text_header_ok(out_result, sizeof(*out_result), QWV_ABI_VERSION,
                            0u, &gate))
        return gate;
    memset(out_result, 0, sizeof(*out_result));
    out_result->struct_size = sizeof(*out_result);
    out_result->abi_version = QWV_ABI_VERSION;
    if (snapshot == NULL || snapshot->view == NULL || query == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_text_search(snapshot->view, query, from_norm_u16,
                                     &found, &start, &end, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_result->found = found;
    out_result->norm_start_u16 = start;
    out_result->norm_end_u16 = end;
    return QWV_STATUS_OK;
}

int qwv_text_hit_test(const QwvTextSnapshot *snapshot, double user_x,
                      double user_y, QwvTextHit *out_hit) {
    QwPdfViewTextHit hit;
    int gate;
    QwStatus status;

    if (!qwv_text_header_ok(out_hit, sizeof(*out_hit), QWV_ABI_VERSION, 0u,
                            &gate))
        return gate;
    memset(out_hit, 0, sizeof(*out_hit));
    out_hit->struct_size = sizeof(*out_hit);
    out_hit->abi_version = QWV_ABI_VERSION;
    out_hit->cluster = UINT32_MAX;
    out_hit->line = UINT32_MAX;
    if (snapshot == NULL || snapshot->view == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    status = qw_pdf_view_text_hit_test(snapshot->view, user_x, user_y, &hit,
                                       NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_hit->kind = hit.kind;
    out_hit->cluster = hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE
                           ? UINT32_MAX
                           : hit.cluster;
    out_hit->line = hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE ? UINT32_MAX
                                                          : hit.line;
    out_hit->caret_u16 = hit.caret_u16;
    out_hit->caret_after = hit.caret_after;
    out_hit->reversed_direction = hit.reversed_direction;
    return QWV_STATUS_OK;
}

static int qwv_text_wrap_selection(QwPdfViewTextSelection *view,
                                   QwvTextSelection **out_selection) {
    QwvTextSelection *wrapper;
    if (out_selection == NULL) {
        qw_pdf_view_text_selection_free(view);
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    }
    wrapper = (QwvTextSelection *)calloc(1u, sizeof(*wrapper));
    if (wrapper == NULL) {
        qw_pdf_view_text_selection_free(view);
        return QWV_STATUS_ERR_OUT_OF_MEMORY;
    }
    wrapper->view = view;
    *out_selection = wrapper;
    return QWV_STATUS_OK;
}

int qwv_text_select_logical(const QwvTextSnapshot *snapshot,
                            size_t anchor_u16, size_t focus_u16,
                            QwvTextSelection **out_selection) {
    QwPdfViewTextSelection *selection = NULL;
    QwStatus status;
    if (out_selection != NULL)
        *out_selection = NULL;
    if (snapshot == NULL || snapshot->view == NULL || out_selection == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_text_select_logical(snapshot->view, anchor_u16,
                                             focus_u16, &selection, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    return qwv_text_wrap_selection(selection, out_selection);
}

int qwv_text_select_normalized(const QwvTextSnapshot *snapshot,
                               size_t norm_anchor_u16, size_t norm_focus_u16,
                               QwvTextSelection **out_selection) {
    QwPdfViewTextSelection *selection = NULL;
    QwStatus status;
    if (out_selection != NULL)
        *out_selection = NULL;
    if (snapshot == NULL || snapshot->view == NULL || out_selection == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qw_pdf_view_text_select_normalized(
        snapshot->view, norm_anchor_u16, norm_focus_u16, &selection, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    return qwv_text_wrap_selection(selection, out_selection);
}

static int qwv_text_select_points_impl(const QwvTextSnapshot *snapshot,
                                       double anchor_x, double anchor_y,
                                       double focus_x, double focus_y,
                                       QwvTextSelection **out_selection) {
    QwPdfViewTextSelection *selection = NULL;
    QwError error;
    QwStatus status;
    if (out_selection != NULL)
        *out_selection = NULL;
    if (snapshot == NULL || snapshot->view == NULL || out_selection == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    qw_error_clear(&error);
    status = qw_pdf_view_text_select_points(snapshot->view, anchor_x, anchor_y,
                                            focus_x, focus_y, &selection,
                                            &error);
    if (status != QW_STATUS_OK) {
        if (status == QW_STATUS_ERR_INVALID_ARGUMENT &&
            strcmp(error.code, QW_PDF_VIEW_TEXT_ERROR_NO_HIT) == 0)
            return QWV_STATUS_ERR_UNSUPPORTED;
        return (int)status;
    }
    return qwv_text_wrap_selection(selection, out_selection);
}

int qwv_text_select_points(const QwvTextSnapshot *snapshot, double anchor_x,
                           double anchor_y, double focus_x, double focus_y,
                           QwvTextSelection **out_selection) {
    return qwv_text_select_points_impl(snapshot, anchor_x, anchor_y, focus_x,
                                       focus_y, out_selection);
}

void qwv_text_selection_close(QwvTextSelection *selection) {
    if (selection == NULL)
        return;
    qw_pdf_view_text_selection_free(selection->view);
    free(selection);
}

size_t qwv_text_selection_cluster_count(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_cluster_count(selection->view)
               : 0u;
}

int qwv_text_selection_cluster(const QwvTextSelection *selection, size_t index,
                               uint32_t *out_cluster) {
    size_t count;
    if (selection == NULL || selection->view == NULL || out_cluster == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    count = qw_pdf_view_text_selection_cluster_count(selection->view);
    if (index >= count)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    *out_cluster = qw_pdf_view_text_selection_cluster(selection->view, index);
    return QWV_STATUS_OK;
}

size_t qwv_text_selection_quad_count(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_quad_count(selection->view)
               : 0u;
}

int qwv_text_selection_quad(const QwvTextSelection *selection, size_t index,
                            QwvQuad *out_quad) {
    QwPdfLayoutQuad quad;
    size_t i;
    QwStatus status;
    if (selection == NULL || selection->view == NULL || out_quad == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    memset(&quad, 0, sizeof(quad));
    status = qw_pdf_view_text_selection_quad(selection->view, index, &quad);
    if (status != QW_STATUS_OK)
        return (int)status;
    for (i = 0u; i < 4u; ++i) {
        out_quad->x[i] = quad.corner[i].x;
        out_quad->y[i] = quad.corner[i].y;
    }
    return QWV_STATUS_OK;
}

const char *qwv_text_selection_text(const QwvTextSelection *selection,
                                    size_t *out_bytes) {
    if (out_bytes != NULL)
        *out_bytes = 0u;
    if (selection == NULL || selection->view == NULL)
        return NULL;
    return qw_pdf_view_text_selection_text(selection->view, out_bytes);
}

size_t qwv_text_selection_utf16_units(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_utf16_units(selection->view)
               : 0u;
}

size_t qwv_text_selection_anchor_u16(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_anchor_u16(selection->view)
               : 0u;
}

size_t qwv_text_selection_focus_u16(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_focus_u16(selection->view)
               : 0u;
}

size_t qwv_text_selection_start_u16(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_start_u16(selection->view)
               : 0u;
}

size_t qwv_text_selection_end_u16(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_end_u16(selection->view)
               : 0u;
}

int qwv_text_selection_reversed(const QwvTextSelection *selection) {
    return selection != NULL && selection->view != NULL
               ? qw_pdf_view_text_selection_reversed(selection->view)
               : 0;
}

static int qwv_text_page_info_to_view(const QwvPageInfo *src,
                                      QwPdfViewPageInfo *dst) {
    int gate;
    if (!qwv_text_header_ok(src, sizeof(*src), QWV_ABI_VERSION, 0u, &gate))
        return gate;
    memset(dst, 0, sizeof(*dst));
    dst->struct_size = sizeof(*dst);
    dst->index = src->index;
    dst->media_box.x0 = src->media_x0;
    dst->media_box.y0 = src->media_y0;
    dst->media_box.x1 = src->media_x1;
    dst->media_box.y1 = src->media_y1;
    dst->crop_box.x0 = src->crop_x0;
    dst->crop_box.y0 = src->crop_y0;
    dst->crop_box.x1 = src->crop_x1;
    dst->crop_box.y1 = src->crop_y1;
    dst->has_crop_box = src->has_crop_box;
    dst->rotation = src->rotation;
    dst->width = src->width;
    dst->height = src->height;
    dst->user_unit = src->user_unit;
    return QWV_STATUS_OK;
}

int qwv_text_mapping_init(const QwvPageInfo *page_info,
                          const QwvRect *viewport, double scale, int mirror_x,
                          int mirror_y, QwvTextMapping *out_mapping) {
    QwPdfViewPageInfo view_page;
    QwPdfViewBox view_box;
    const QwPdfViewBox *box_ptr = NULL;
    QwPdfViewTextMapping mapping;
    QwError error;
    int status;
    int gate;

    if (!qwv_text_header_ok(out_mapping, sizeof(*out_mapping), QWV_ABI_VERSION,
                            0u, &gate))
        return gate;
    memset(out_mapping, 0, sizeof(*out_mapping));
    out_mapping->struct_size = sizeof(*out_mapping);
    out_mapping->abi_version = QWV_ABI_VERSION;
    if (page_info == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = qwv_text_page_info_to_view(page_info, &view_page);
    if (status != 0)
        return status;
    if (viewport != NULL) {
        view_box.x0 = viewport->x0;
        view_box.y0 = viewport->y0;
        view_box.x1 = viewport->x1;
        view_box.y1 = viewport->y1;
        box_ptr = &view_box;
    }
    qw_error_clear(&error);
    memset(&mapping, 0, sizeof(mapping));
    status = qw_pdf_view_text_mapping_init(&view_page, box_ptr, scale,
                                           mirror_x, mirror_y, &mapping,
                                           &error);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_mapping->crop_box.x0 = mapping.crop_box.x0;
    out_mapping->crop_box.y0 = mapping.crop_box.y0;
    out_mapping->crop_box.x1 = mapping.crop_box.x1;
    out_mapping->crop_box.y1 = mapping.crop_box.y1;
    out_mapping->rotation = mapping.rotation;
    out_mapping->user_unit = mapping.user_unit;
    out_mapping->display_width = mapping.display_width;
    out_mapping->display_height = mapping.display_height;
    out_mapping->viewport.x0 = mapping.viewport.x0;
    out_mapping->viewport.y0 = mapping.viewport.y0;
    out_mapping->viewport.x1 = mapping.viewport.x1;
    out_mapping->viewport.y1 = mapping.viewport.y1;
    out_mapping->scale = mapping.scale;
    out_mapping->mirror_x = mapping.mirror_x;
    out_mapping->mirror_y = mapping.mirror_y;
    out_mapping->width = mapping.width;
    out_mapping->height = mapping.height;
    return QWV_STATUS_OK;
}

static int qwv_text_mapping_to_view(const QwvTextMapping *src,
                                    QwPdfViewTextMapping *dst) {
    int gate;
    if (!qwv_text_header_ok(src, sizeof(*src), QWV_ABI_VERSION, 0u, &gate))
        return gate;
    memset(dst, 0, sizeof(*dst));
    dst->struct_size = sizeof(*dst);
    dst->crop_box.x0 = src->crop_box.x0;
    dst->crop_box.y0 = src->crop_box.y0;
    dst->crop_box.x1 = src->crop_box.x1;
    dst->crop_box.y1 = src->crop_box.y1;
    dst->rotation = src->rotation;
    dst->user_unit = src->user_unit;
    dst->display_width = src->display_width;
    dst->display_height = src->display_height;
    dst->viewport.x0 = src->viewport.x0;
    dst->viewport.y0 = src->viewport.y0;
    dst->viewport.x1 = src->viewport.x1;
    dst->viewport.y1 = src->viewport.y1;
    dst->scale = src->scale;
    dst->mirror_x = src->mirror_x;
    dst->mirror_y = src->mirror_y;
    dst->width = src->width;
    dst->height = src->height;
    return QWV_STATUS_OK;
}

int qwv_text_mapping_point(const QwvTextMapping *mapping, int from_space,
                           double x, double y, int to_space, double *out_x,
                           double *out_y) {
    QwPdfViewTextMapping view;
    QwStatus status;
    if (mapping == NULL || out_x == NULL || out_y == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = (QwStatus)qwv_text_mapping_to_view(mapping, &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    return (int)qw_pdf_view_text_mapping_point(&view, from_space, x, y,
                                               to_space, out_x, out_y);
}

int qwv_text_mapping_quad(const QwvTextMapping *mapping, int from_space,
                          const QwvQuad *quad, int to_space,
                          QwvQuad *out_quad) {
    QwPdfViewTextMapping view;
    QwPdfLayoutQuad in_quad;
    QwPdfLayoutQuad out;
    size_t i;
    QwStatus status;
    if (mapping == NULL || quad == NULL || out_quad == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = (QwStatus)qwv_text_mapping_to_view(mapping, &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    memset(&in_quad, 0, sizeof(in_quad));
    memset(&out, 0, sizeof(out));
    for (i = 0u; i < 4u; ++i) {
        in_quad.corner[i].x = quad->x[i];
        in_quad.corner[i].y = quad->y[i];
    }
    status = qw_pdf_view_text_mapping_quad(&view, from_space, &in_quad,
                                           to_space, &out);
    if (status != QW_STATUS_OK)
        return (int)status;
    for (i = 0u; i < 4u; ++i) {
        out_quad->x[i] = out.corner[i].x;
        out_quad->y[i] = out.corner[i].y;
    }
    return QWV_STATUS_OK;
}

int qwv_text_mapping_device_center_to_user(const QwvTextMapping *mapping,
                                           int px, int py, double *out_x,
                                           double *out_y) {
    QwPdfViewTextMapping view;
    QwStatus status;
    if (mapping == NULL || out_x == NULL || out_y == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = (QwStatus)qwv_text_mapping_to_view(mapping, &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    return (int)qw_pdf_view_text_mapping_device_center_to_user(&view, px, py,
                                                               out_x, out_y);
}

int qwv_text_hit_test_space(const QwvTextSnapshot *snapshot,
                            const QwvTextMapping *mapping, int space,
                            double x, double y, QwvTextHit *out_hit) {
    QwPdfViewTextMapping view;
    QwPdfViewTextHit hit;
    QwStatus status;
    int gate;
    if (!qwv_text_header_ok(out_hit, sizeof(*out_hit), QWV_ABI_VERSION, 0u,
                            &gate))
        return gate;
    memset(out_hit, 0, sizeof(*out_hit));
    out_hit->struct_size = sizeof(*out_hit);
    out_hit->abi_version = QWV_ABI_VERSION;
    out_hit->cluster = UINT32_MAX;
    out_hit->line = UINT32_MAX;
    if (snapshot == NULL || snapshot->view == NULL || mapping == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = (QwStatus)qwv_text_mapping_to_view(mapping, &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    memset(&hit, 0, sizeof(hit));
    hit.struct_size = sizeof(hit);
    status = qw_pdf_view_text_hit_test_space(snapshot->view, &view, space, x,
                                             y, &hit, NULL);
    if (status != QW_STATUS_OK)
        return (int)status;
    out_hit->kind = hit.kind;
    out_hit->cluster = hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE
                           ? UINT32_MAX
                           : hit.cluster;
    out_hit->line = hit.kind == QW_PDF_VIEW_TEXT_HIT_NONE ? UINT32_MAX
                                                          : hit.line;
    out_hit->caret_u16 = hit.caret_u16;
    out_hit->caret_after = hit.caret_after;
    out_hit->reversed_direction = hit.reversed_direction;
    return QWV_STATUS_OK;
}

int qwv_text_select_points_space(const QwvTextSnapshot *snapshot,
                                 const QwvTextMapping *mapping, int space,
                                 double anchor_x, double anchor_y,
                                 double focus_x, double focus_y,
                                 QwvTextSelection **out_selection) {
    QwPdfViewTextMapping view;
    QwPdfViewTextSelection *selection = NULL;
    QwError error;
    QwStatus status;
    if (out_selection != NULL)
        *out_selection = NULL;
    if (snapshot == NULL || snapshot->view == NULL || mapping == NULL ||
        out_selection == NULL)
        return QWV_STATUS_ERR_INVALID_ARGUMENT;
    status = (QwStatus)qwv_text_mapping_to_view(mapping, &view);
    if (status != QW_STATUS_OK)
        return (int)status;
    qw_error_clear(&error);
    status = qw_pdf_view_text_select_points_space(
        snapshot->view, &view, space, anchor_x, anchor_y, focus_x, focus_y,
        &selection, &error);
    if (status != QW_STATUS_OK) {
        if (status == QW_STATUS_ERR_INVALID_ARGUMENT &&
            strcmp(error.code, QW_PDF_VIEW_TEXT_ERROR_NO_HIT) == 0)
            return QWV_STATUS_ERR_UNSUPPORTED;
        return (int)status;
    }
    return qwv_text_wrap_selection(selection, out_selection);
}
