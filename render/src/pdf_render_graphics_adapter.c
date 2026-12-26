#include "pdf_render_graphics_adapter.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"
#include "quirewise/pdf/pdf.h"
#include "quirewise/pdf_view/pdf_view_layout.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- Legacy TrueType fill text -> generic placed outlines ----------------
 * Kept producer-side: the Graphics command carries em-space contour verbs,
 * per-glyph placement and cluster ids, never a PDF font/glyph pointer. */
static QwStatus append_glyph_segment(QgrGlyphSegment **segments,
                                     size_t *count, size_t *capacity,
                                     uint32_t verb, double x0, double y0,
                                     double x1, double y1, double x2,
                                     double y2) {
    QgrGlyphSegment *grown;
    QgrGlyphSegment *segment;
    size_t next;
    if (*count == *capacity) {
        next = *capacity == 0u ? 64u : *capacity * 2u;
        if (next > SIZE_MAX / sizeof(**segments))
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        grown = (QgrGlyphSegment *)realloc(*segments,
                                           next * sizeof(**segments));
        if (grown == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
        *segments = grown;
        *capacity = next;
    }
    segment = &(*segments)[(*count)++];
    memset(segment, 0, sizeof(*segment));
    segment->verb = verb;
    segment->xy[0] = x0;
    segment->xy[1] = y0;
    segment->xy[2] = x1;
    segment->xy[3] = y1;
    segment->xy[4] = x2;
    segment->xy[5] = y2;
    return QW_STATUS_OK;
}

static QwStatus append_truetype_outline(const QwPdfGlyphOutline *outline,
                                        double upem,
                                        QgrGlyphSegment **segments,
                                        size_t *segment_count,
                                        size_t *segment_capacity,
                                        size_t *out_first, size_t *out_count) {
    size_t first_point = 0u, contour;
    double inv = 1.0 / upem;
    *out_first = *segment_count;
    for (contour = 0u; contour < outline->contour_count; ++contour) {
        size_t last = outline->contour_end[contour];
        size_t start, end, index;
        double sx, sy, px = 0.0, py = 0.0;
        int pending = 0;
        QwStatus status;
        if (last >= outline->count) break;
        start = first_point;
        end = last + 1u;
        if (outline->on_curve[first_point]) {
            sx = outline->x[first_point] * inv;
            sy = outline->y[first_point] * inv;
            ++start;
        } else if (outline->on_curve[last]) {
            sx = outline->x[last] * inv;
            sy = outline->y[last] * inv;
            --end;
        } else {
            sx = ((outline->x[last] + outline->x[first_point]) * 0.5) * inv;
            sy = ((outline->y[last] + outline->y[first_point]) * 0.5) * inv;
        }
        status = append_glyph_segment(segments, segment_count,
                                      segment_capacity, QGR_GLYPH_MOVE,
                                      sx, sy, 0.0, 0.0, 0.0, 0.0);
        if (status != QW_STATUS_OK) return status;
        for (index = start; index < end; ++index) {
            double x = outline->x[index] * inv;
            double y = outline->y[index] * inv;
            if (outline->on_curve[index]) {
                if (pending) {
                    status = append_glyph_segment(
                        segments, segment_count, segment_capacity,
                        QGR_GLYPH_QUAD, px * inv, py * inv, x, y, 0.0, 0.0);
                    pending = 0;
                } else {
                    status = append_glyph_segment(
                        segments, segment_count, segment_capacity,
                        QGR_GLYPH_LINE, x, y, 0.0, 0.0, 0.0, 0.0);
                }
            } else {
                if (pending) {
                    status = append_glyph_segment(
                        segments, segment_count, segment_capacity,
                        QGR_GLYPH_QUAD, px * inv, py * inv,
                        ((px + outline->x[index]) * 0.5) * inv,
                        ((py + outline->y[index]) * 0.5) * inv, 0.0, 0.0);
                    if (status != QW_STATUS_OK) return status;
                }
                pending = 1;
                px = outline->x[index];
                py = outline->y[index];
                status = QW_STATUS_OK;
            }
            if (status != QW_STATUS_OK) return status;
        }
        if (pending) {
            status = append_glyph_segment(
                segments, segment_count, segment_capacity, QGR_GLYPH_QUAD,
                px * inv, py * inv, sx, sy, 0.0, 0.0);
            if (status != QW_STATUS_OK) return status;
        }
        status = append_glyph_segment(segments, segment_count,
                                      segment_capacity, QGR_GLYPH_CLOSE,
                                      0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
        if (status != QW_STATUS_OK) return status;
        first_point = last + 1u;
    }
    *out_count = *segment_count - *out_first;
    return *out_count == 0u ? QW_STATUS_ERR_UNSUPPORTED : QW_STATUS_OK;
}

typedef struct QwGlyphScratch {
    QgrGlyphSegment *segments;
    size_t segment_count, segment_capacity;
    QgrPlacedGlyph *glyphs;
    size_t glyph_count, glyph_capacity;
    uint64_t font_identity;
    size_t font_size;
    int has_face_identity;
} QwGlyphScratch;

static uint64_t glyph_font_identity(const uint8_t *data, size_t size,
                                    int is_cff, uint32_t units_per_em) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < size; ++i) {
        h ^= (uint64_t)data[i];
        h *= UINT64_C(1099511628211);
    }
    h ^= (uint64_t)size;
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)(is_cff != 0);
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)units_per_em;
    h *= UINT64_C(1099511628211);
    return h;
}

static void glyph_scratch_free(QwGlyphScratch *scratch) {
    free(scratch->segments);
    free(scratch->glyphs);
    memset(scratch, 0, sizeof(*scratch));
}

static QwStatus build_legacy_truetype_run(const QwPdfDisplayList *pdf,
                                          const QwPdfRenderOp *op,
                                          QwGlyphScratch *scratch) {
    const QwPdfRenderTextEntry *entry;
    const QwPdfRenderFontEntry *font;
    QwPdfGlyphOutline outline;
    double origin_x = 0.0, size = op->data.text.size;
    uint32_t g;
    memset(scratch, 0, sizeof(*scratch));
    if (op->data.text.text_index >= pdf->text_count) return QW_STATUS_OK;
    entry = &pdf->texts[op->data.text.text_index];
    if ((entry->flags & QW_PDF_RENDER_TEXT_FLAG_LAYOUT) != 0u ||
        entry->mode != 0u || entry->font_index >= pdf->font_count ||
        entry->glyph_count == 0u ||
        entry->glyph_offset > pdf->glyph_count ||
        entry->glyph_count > pdf->glyph_count - entry->glyph_offset)
        return QW_STATUS_ERR_UNSUPPORTED;
    font = &pdf->fonts[entry->font_index];
    if (font->data == NULL || font->size == 0u || font->is_cff ||
        qw_pdf_type1_probe(font->data, font->size) ||
        font->units_per_em == 0u)
        return QW_STATUS_ERR_UNSUPPORTED;
    scratch->font_identity = glyph_font_identity(
        font->data, font->size, 0, font->units_per_em);
    scratch->font_size = font->size;
    for (g = 0u; g < entry->glyph_count; ++g) {
        const QwPdfRenderGlyph *src = &pdf->glyphs[entry->glyph_offset + g];
        QgrPlacedGlyph *placed;
        size_t first, count;
        QwStatus status;
        if (src->gid != 0u) {
            memset(&outline, 0, sizeof(outline));
            if (!qw_pdf_glyph_outline(font->data, font->size, src->gid,
                                      &outline)) {
                glyph_scratch_free(scratch);
                return QW_STATUS_ERR_UNSUPPORTED;
            }
            status = append_truetype_outline(
                &outline, (double)font->units_per_em, &scratch->segments,
                &scratch->segment_count, &scratch->segment_capacity, &first,
                &count);
            qw_pdf_glyph_outline_free(&outline);
            if (status != QW_STATUS_OK) {
                glyph_scratch_free(scratch);
                return status;
            }
            if (scratch->glyph_count == scratch->glyph_capacity) {
                size_t next = scratch->glyph_capacity == 0u
                                  ? 16u : scratch->glyph_capacity * 2u;
                QgrPlacedGlyph *grown;
                if (next > SIZE_MAX / sizeof(*grown)) {
                    glyph_scratch_free(scratch);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                grown = (QgrPlacedGlyph *)realloc(
                    scratch->glyphs, next * sizeof(*grown));
                if (grown == NULL) {
                    glyph_scratch_free(scratch);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                scratch->glyphs = grown;
                scratch->glyph_capacity = next;
            }
            placed = &scratch->glyphs[scratch->glyph_count++];
            memset(placed, 0, sizeof(*placed));
            placed->glyph_id = src->gid;
            placed->cluster = g;
            placed->first_segment = first;
            placed->segment_count = count;
            placed->advance_1000 = src->advance;
            placed->placement.a = op->data.text.matrix.a * size;
            placed->placement.b = op->data.text.matrix.b * size;
            placed->placement.c = op->data.text.matrix.c * size;
            placed->placement.d = op->data.text.matrix.d * size;
            placed->placement.e = op->data.text.matrix.a * origin_x +
                                  op->data.text.matrix.e;
            placed->placement.f = op->data.text.matrix.b * origin_x +
                                  op->data.text.matrix.f;
        }
        origin_x += (double)src->advance / 1000.0 * size +
                    op->data.text.char_spacing;
        if (op->data.text.word_spacing != 0.0 &&
            entry->raw_length == entry->glyph_count &&
            entry->raw_offset <= pdf->strings_size &&
            entry->raw_length <= pdf->strings_size - entry->raw_offset &&
            pdf->strings[entry->raw_offset + g] == ' ')
            origin_x += op->data.text.word_spacing;
    }
    return QW_STATUS_OK;
}

static QwStatus scratch_add_placed(QwGlyphScratch *scratch,
                                   uint32_t gid, uint32_t cluster,
                                   size_t first, size_t count,
                                   uint32_t advance_1000,
                                   const QwPdfRenderMatrix *matrix) {
    QgrPlacedGlyph *placed;
    if (scratch->glyph_count == scratch->glyph_capacity) {
        size_t next = scratch->glyph_capacity == 0u
                          ? 16u : scratch->glyph_capacity * 2u;
        QgrPlacedGlyph *grown;
        if (next > SIZE_MAX / sizeof(*grown))
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        grown = (QgrPlacedGlyph *)realloc(scratch->glyphs,
                                          next * sizeof(*grown));
        if (grown == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
        scratch->glyphs = grown;
        scratch->glyph_capacity = next;
    }
    placed = &scratch->glyphs[scratch->glyph_count++];
    memset(placed, 0, sizeof(*placed));
    placed->glyph_id = gid;
    placed->cluster = cluster;
    placed->first_segment = first;
    placed->segment_count = count;
    placed->advance_1000 = advance_1000;
    placed->placement.a = matrix->a;
    placed->placement.b = matrix->b;
    placed->placement.c = matrix->c;
    placed->placement.d = matrix->d;
    placed->placement.e = matrix->e;
    placed->placement.f = matrix->f;
    return QW_STATUS_OK;
}

static QwStatus append_face_outline(
    QwGlyphScratch *scratch, const QwPdfFontDrawGlyph *draw,
    const QwPdfGraphicsOutlineCache *cache, int is_cff) {
    size_t first = scratch->segment_count, count = 0u;
    const QgrGlyphSegment *hit = NULL;
    QwStatus status = QW_STATUS_OK;
    if (cache != NULL)
        hit = cache->lookup(cache->user, scratch->font_identity,
                            scratch->font_size, draw->gid, &count);
    if (hit != NULL) {
        size_t total;
        if (!count) return QW_STATUS_OK;
        if (count > SIZE_MAX / sizeof(*hit) - first)
            return QW_STATUS_ERR_UNSUPPORTED;
        total = first + count;
        if (total > scratch->segment_capacity) {
            size_t cap = total <= SIZE_MAX / sizeof(*hit) / 2 ? 2 * total : total;
            QgrGlyphSegment *grown = (QgrGlyphSegment *)realloc(
                scratch->segments, cap * sizeof(*hit));
            if (!grown) return QW_STATUS_ERR_OUT_OF_MEMORY;
            scratch->segments = grown;
            scratch->segment_capacity = cap;
        }
        memcpy(scratch->segments + first, hit, count * sizeof(*hit));
        scratch->segment_count = total;
        return QW_STATUS_OK;
    }
    if (is_cff) {
        QwPdfCffGlyph cff = {0};
        double fm[6];
        size_t k, first_point = 0u;
        if (!qw_pdf_cff_glyph_outline(draw->program, draw->program_size,
                                      draw->gid, &cff)) {
            qw_pdf_cff_glyph_free(&cff);
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        qw_pdf_cff_font_transform(draw->program, draw->program_size, fm);
        for (k = 0u; k < cff.contour_count && status == QW_STATUS_OK;
             ++k) {
            size_t last = cff.contour_end[k], p;
            if (last >= cff.count || last < first_point) {
                status = QW_STATUS_ERR_UNSUPPORTED;
                break;
            }
            if (last == first_point) {
                first_point = last + 1u;
                continue;
            }
            for (p = first_point; p <= last; ++p) {
                double gx = cff.x[p], gy = cff.y[p];
                status = append_glyph_segment(
                    &scratch->segments, &scratch->segment_count,
                    &scratch->segment_capacity,
                    p == first_point ? QGR_GLYPH_MOVE : QGR_GLYPH_LINE,
                    gx * fm[0] + gy * fm[2] + fm[4],
                    gx * fm[1] + gy * fm[3] + fm[5],
                    0.0, 0.0, 0.0, 0.0);
                if (status != QW_STATUS_OK) break;
            }
            if (status == QW_STATUS_OK)
                status = append_glyph_segment(
                    &scratch->segments, &scratch->segment_count,
                    &scratch->segment_capacity, QGR_GLYPH_CLOSE,
                    0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
            first_point = last + 1u;
        }
        qw_pdf_cff_glyph_free(&cff);

    } else {
        QwPdfGlyphOutline outline = {0};
        if (!qw_pdf_glyph_outline(draw->program, draw->program_size,
                                  draw->gid, &outline))
            return QW_STATUS_ERR_UNSUPPORTED;
        status = append_truetype_outline(
            &outline, (double)draw->units_per_em, &scratch->segments,
            &scratch->segment_count, &scratch->segment_capacity, &first, &count);
        qw_pdf_glyph_outline_free(&outline);
    }
    count = scratch->segment_count - first;
    if (status != QW_STATUS_OK) return status;
    if (cache != NULL)
        cache->store(cache->user, scratch->font_identity, scratch->font_size,
                     draw->gid, count ? scratch->segments + first : NULL, count);
    return QW_STATUS_OK;
}

static QwStatus build_layout_run(const QwPdfDisplayList *pdf,
                                          const QwPdfRenderOp *op,
                                          QwGlyphScratch *scratch,
                                          const QwPdfGraphicsOutlineCache *cache,
                                          QwPdfGraphicsUnresolved *unresolved) {
    int missing = 0;
    const QwPdfRenderTextEntry *entry;
    uint32_t g;
    QwStatus status = QW_STATUS_OK;
    memset(scratch, 0, sizeof(*scratch));
    if (op->data.text.text_index >= pdf->text_count || pdf->layout == NULL)
        return QW_STATUS_ERR_UNSUPPORTED;
    entry = &pdf->texts[op->data.text.text_index];
    if ((entry->flags & QW_PDF_RENDER_TEXT_FLAG_LAYOUT) == 0u)
        return QW_STATUS_ERR_UNSUPPORTED;
    if (entry->layout_glyph_offset > pdf->layout_glyph_count ||
        entry->layout_glyph_count >
            pdf->layout_glyph_count - entry->layout_glyph_offset)
        return QW_STATUS_ERR_UNSUPPORTED;
    for (g = 0u; g < entry->layout_glyph_count; ++g) {
        const QwPdfRenderLayoutGlyph *record =
            &pdf->layout_glyphs[entry->layout_glyph_offset + g];
        QwPdfFontDrawGlyph draw;
        QwError glyph_error;
        size_t first_seg = scratch->segment_count;
        uint32_t provenance;
        int invisible;
        memset(&draw, 0, sizeof(draw));
        draw.struct_size = sizeof(draw);
        memset(&glyph_error, 0, sizeof(glyph_error));
        if (qw_pdf_view_layout_glyph(pdf->layout, record->glyph_id, &draw,
                                     &glyph_error) != QW_STATUS_OK) {
            ++unresolved->unknown;
            continue;
        }
        switch (draw.kind) {
        case QW_PDF_FONT_DRAW_MISSING_UNMAPPED:
            ++unresolved->unmapped;
            missing = 1;
            continue;
        case QW_PDF_FONT_DRAW_MISSING_NO_GLYPH:
            ++unresolved->no_glyph;
            missing = 1;
            continue;
        case QW_PDF_FONT_DRAW_TYPE3:
        case QW_PDF_FONT_DRAW_WHITESPACE:
            continue;
        case QW_PDF_FONT_DRAW_UNKNOWN_OPAQUE:
        case QW_PDF_FONT_DRAW_NONE:
            ++unresolved->unknown;
            continue;
        default:
            break;
        }
        invisible = record->visibility == QW_PDF_LAYOUT_VISIBILITY_INVISIBLE ||
                    record->visibility ==
                        QW_PDF_LAYOUT_VISIBILITY_SEMANTIC_ONLY ||
                    record->visibility == QW_PDF_LAYOUT_VISIBILITY_BLANK ||
                    record->visibility == QW_PDF_LAYOUT_VISIBILITY_UNKNOWN;
        if (invisible && entry->mode < 4u) continue;
        provenance = (draw.flags & (QW_PDF_FONT_DRAW_FLAG_SUBSTITUTED |
                                     QW_PDF_FONT_DRAW_FLAG_FALLBACK |
                                     QW_PDF_FONT_DRAW_FLAG_STYLE_SUBSTITUTED |
                                     QW_PDF_FONT_DRAW_FLAG_COVERAGE_FALLBACK |
                                     QW_PDF_FONT_DRAW_FLAG_EMBEDDED_PARTIAL))
                         ? QGR_GLYPH_SUBSTITUTED : 0u;
        if (draw.kind == QW_PDF_FONT_DRAW_SELF) {
            size_t first_point = 0u, contour;
            provenance |= QGR_GLYPH_SELF_DRAWN;
            for (contour = 0u; contour < draw.self_outline.contour_count;
                 ++contour) {
                size_t points = draw.self_outline.contour_counts[contour];
                size_t point;
                if (points == 0u) continue;
                if (first_point > draw.self_outline.point_count ||
                    points > draw.self_outline.point_count - first_point) {
                    glyph_scratch_free(scratch);
                    return QW_STATUS_ERR_UNSUPPORTED;
                }
                status = append_glyph_segment(
                    &scratch->segments, &scratch->segment_count,
                    &scratch->segment_capacity, QGR_GLYPH_MOVE,
                    draw.self_outline.xs[first_point] / 1000.0,
                    draw.self_outline.ys[first_point] / 1000.0,
                    0.0, 0.0, 0.0, 0.0);
                if (status != QW_STATUS_OK) goto fail;
                for (point = 1u; point < points; ++point) {
                    status = append_glyph_segment(
                        &scratch->segments, &scratch->segment_count,
                        &scratch->segment_capacity, QGR_GLYPH_LINE,
                        draw.self_outline.xs[first_point + point] / 1000.0,
                        draw.self_outline.ys[first_point + point] / 1000.0,
                        0.0, 0.0, 0.0, 0.0);
                    if (status != QW_STATUS_OK) goto fail;
                }
                status = append_glyph_segment(
                    &scratch->segments, &scratch->segment_count,
                    &scratch->segment_capacity, QGR_GLYPH_CLOSE,
                    0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
                if (status != QW_STATUS_OK) goto fail;
                first_point += points;
            }
        } else if (draw.kind == QW_PDF_FONT_DRAW_FACE &&
                   draw.program != NULL && draw.gid != 0u) {
            int is_cff = draw.program_kind == QW_PDF_FONT_PROGRAM_CFF ||
                         draw.program_kind == QW_PDF_FONT_PROGRAM_CFF2;
            uint64_t identity;
            if (!is_cff && (draw.program_kind != QW_PDF_FONT_PROGRAM_TRUETYPE ||
                            draw.units_per_em == 0u)) {
                status = QW_STATUS_ERR_UNSUPPORTED;
                goto fail;
            }
            identity = glyph_font_identity(draw.program, draw.program_size,
                                           is_cff, draw.units_per_em);
            if (scratch->has_face_identity && scratch->font_identity != identity) {
                status = QW_STATUS_ERR_UNSUPPORTED;
                goto fail;
            }
            scratch->font_identity = identity;
            scratch->font_size = draw.program_size;
            scratch->has_face_identity = 1;
            status = append_face_outline(scratch, &draw, cache, is_cff);
            if (status != QW_STATUS_OK) goto fail;
        } else {
            ++unresolved->unknown;
            continue;
        }
        /* A decoded CFF glyph may have no ink. Keep the empty cache entry,
         * but do not manufacture a placement or count a draw. */
        if (scratch->segment_count == first_seg) continue;
        status = scratch_add_placed(
            scratch, (provenance & QGR_GLYPH_SELF_DRAWN) ? record->glyph_id : draw.gid,
            record->cluster_id, first_seg, scratch->segment_count - first_seg,
            record->advance_1000, &record->matrix);
        if (status != QW_STATUS_OK) goto fail;
        scratch->glyphs[scratch->glyph_count - 1].reserved = provenance;
    }
    if (missing) ++unresolved->ops_with_missing;
    return QW_STATUS_OK;
fail:
    glyph_scratch_free(scratch);
    return status;
}

static QwStatus set_graphics_transform(QgrDisplayList *graphics,
                                       const QwPdfRenderMatrix *ctm) {
    QgrMatrix matrix;
    if (graphics == NULL || ctm == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    matrix.a = ctm->a;
    matrix.b = ctm->b;
    matrix.c = ctm->c;
    matrix.d = ctm->d;
    matrix.e = ctm->e;
    matrix.f = ctm->f;
    return qgr_display_list_set_transform(graphics, &matrix) == QGR_STATUS_OK
               ? QW_STATUS_OK
               : QW_STATUS_ERR_INVALID_ARGUMENT;
}

static int pdf_shading_resource(const QwPdfDisplayList *pdf,
                                const QwPdfRenderOp *op,
                                QgrGradientResource *gradient) {
    const QwPdfRenderRamp *ramp;
    uint32_t ramp_index;
    memset(gradient, 0, sizeof(*gradient));
    if (op->kind == QW_PDF_RENDER_OP_SHADING_AXIAL) {
        gradient->kind = QGR_GRADIENT_AXIAL;
        gradient->x0 = op->data.shading.x0;
        gradient->y0 = op->data.shading.y0;
        gradient->x1 = op->data.shading.x1;
        gradient->y1 = op->data.shading.y1;
        gradient->c0[0] = op->data.shading.r0;
        gradient->c0[1] = op->data.shading.g0;
        gradient->c0[2] = op->data.shading.b0;
        gradient->c1[0] = op->data.shading.r1;
        gradient->c1[1] = op->data.shading.g1;
        gradient->c1[2] = op->data.shading.b1;
        gradient->exponent = op->data.shading.exponent;
        gradient->extend0 = op->data.shading.extend0;
        gradient->extend1 = op->data.shading.extend1;
        ramp_index = op->data.shading.ramp_index;
    } else if (op->kind == QW_PDF_RENDER_OP_SHADING_RADIAL) {
        gradient->kind = QGR_GRADIENT_RADIAL;
        gradient->x0 = op->data.shading_radial.x0;
        gradient->y0 = op->data.shading_radial.y0;
        gradient->r0 = op->data.shading_radial.radius0;
        gradient->x1 = op->data.shading_radial.x1;
        gradient->y1 = op->data.shading_radial.y1;
        gradient->r1 = op->data.shading_radial.radius1;
        gradient->c0[0] = op->data.shading_radial.r0;
        gradient->c0[1] = op->data.shading_radial.g0;
        gradient->c0[2] = op->data.shading_radial.b0;
        gradient->c1[0] = op->data.shading_radial.r1;
        gradient->c1[1] = op->data.shading_radial.g1;
        gradient->c1[2] = op->data.shading_radial.b1;
        gradient->exponent = op->data.shading_radial.exponent;
        gradient->extend0 = op->data.shading_radial.extend0;
        gradient->extend1 = op->data.shading_radial.extend1;
        ramp_index = op->data.shading_radial.ramp_index;
    } else {
        return 0;
    }
    if (ramp_index < pdf->ramp_count) {
        if (pdf->ramps == NULL || pdf->stops == NULL) return 0;
        ramp = &pdf->ramps[ramp_index];
        if (ramp->first_stop > pdf->stop_count ||
            ramp->stop_count > pdf->stop_count - ramp->first_stop) {
            return 0;
        }
        gradient->stops = (const QgrGradientStop *)(const void *)
            &pdf->stops[ramp->first_stop];
        gradient->stop_count = ramp->stop_count;
    }
    return 1;
}

static QwStatus build_graphics_ops(
    QgrDisplayList *graphics, const QwPdfDisplayList *pdf,
    size_t begin, size_t end, int borrow_images,
    const QwPdfGraphicsOutlineCache *cache,
    QwPdfGraphicsUnresolved *unresolved, const uint32_t *pattern_map,
    size_t pattern_slots, const uint8_t *skip_ops) {
    uint32_t *image_map = NULL;
    struct {
        double fill_alpha;
        double stroke_alpha;
        int blend_mode;
    } group_saved[QGR_DISPLAY_LIST_MAX_GROUP_DEPTH];
    size_t group_depth = 0u;
    double fill_saved[QGR_DISPLAY_LIST_MAX_SAVE_DEPTH][3];
    double stroke_saved[QGR_DISPLAY_LIST_MAX_SAVE_DEPTH][3];
    double line_saved[QGR_DISPLAY_LIST_MAX_SAVE_DEPTH];
    size_t fill_depth = 0u;
    size_t i;
    double fill_rgb[3] = {0.0, 0.0, 0.0};
    double stroke_rgb[3] = {0.0, 0.0, 0.0};
    double line_width = 1.0;
    if (graphics == NULL || pdf == NULL || begin > end ||
        end > pdf->op_count) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (pdf->image_count > 0u) {
        if (pdf->image_count > SIZE_MAX / sizeof(uint32_t)) {
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        image_map = (uint32_t *)malloc(pdf->image_count * sizeof(uint32_t));
        if (image_map == NULL) {
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < pdf->image_count; ++i) image_map[i] = UINT32_MAX;
    }
    for (i = begin; i < end; ++i) {
        const QwPdfRenderOp *op = &pdf->ops[i];
        QgrStatus status = QGR_STATUS_OK;
        if (skip_ops != NULL && skip_ops[i]) continue;
        switch (op->kind) {
        case QW_PDF_RENDER_OP_SAVE:
            status = qgr_display_list_save_state(graphics);
            if (status == QGR_STATUS_OK &&
                fill_depth < QGR_DISPLAY_LIST_MAX_SAVE_DEPTH) {
                memcpy(fill_saved[fill_depth], fill_rgb, sizeof(fill_rgb));
                memcpy(stroke_saved[fill_depth], stroke_rgb, sizeof(stroke_rgb));
                line_saved[fill_depth] = line_width;
                ++fill_depth;
            }
            break;
        case QW_PDF_RENDER_OP_RESTORE:
            status = qgr_display_list_restore_state(graphics);
            if (status == QGR_STATUS_OK && fill_depth > 0u) {
                --fill_depth;
                memcpy(fill_rgb, fill_saved[fill_depth], sizeof(fill_rgb));
                memcpy(stroke_rgb, stroke_saved[fill_depth], sizeof(stroke_rgb));
                line_width = line_saved[fill_depth];
            }
            break;
        case QW_PDF_RENDER_OP_SET_TRANSFORM:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            break;
        case QW_PDF_RENDER_OP_SET_FILL_COLOR:
            status = qgr_display_list_set_fill_color(
                graphics, op->data.color.r, op->data.color.g, op->data.color.b);
            if (status == QGR_STATUS_OK) {
                fill_rgb[0] = op->data.color.r;
                fill_rgb[1] = op->data.color.g;
                fill_rgb[2] = op->data.color.b;
            }
            break;
        case QW_PDF_RENDER_OP_SET_STROKE_COLOR:
            status = qgr_display_list_set_stroke_color(
                graphics, op->data.color.r, op->data.color.g, op->data.color.b);
            if (status == QGR_STATUS_OK) {
                stroke_rgb[0] = op->data.color.r;
                stroke_rgb[1] = op->data.color.g;
                stroke_rgb[2] = op->data.color.b;
            }
            break;
        case QW_PDF_RENDER_OP_SET_LINE_WIDTH:
            status =
                qgr_display_list_set_line_width(graphics, op->data.line.width);
            if (status == QGR_STATUS_OK) line_width = op->data.line.width;
            break;
        case QW_PDF_RENDER_OP_SET_FILL_ALPHA:
            status =
                qgr_display_list_set_fill_alpha(graphics, op->data.alpha.alpha);
            break;
        case QW_PDF_RENDER_OP_SET_STROKE_ALPHA:
            status = qgr_display_list_set_stroke_alpha(graphics,
                                                       op->data.alpha.alpha);
            break;
        case QW_PDF_RENDER_OP_SET_BLEND_MODE:
            status = qgr_display_list_set_blend_mode(
                graphics, (int)op->data.blend.mode);
            break;
        case QW_PDF_RENDER_OP_SOFT_MASK_BEGIN:
            status = qgr_display_list_begin_soft_mask(
                graphics, op->data.soft_mask.luminosity);
            break;
        case QW_PDF_RENDER_OP_SOFT_MASK_END:
            status = qgr_display_list_end_soft_mask(graphics);
            break;
        case QW_PDF_RENDER_OP_GROUP_BEGIN:
            status = qgr_display_list_begin_group(
                graphics, op->data.group.isolated, op->data.group.knockout);
            if (status == QGR_STATUS_OK) {
                const QgrDisplayCommand *marker =
                    qgr_display_list_command_at(
                        graphics,
                        qgr_display_list_command_count(graphics) - 1u);
                if (marker == NULL ||
                    marker->kind != QGR_COMMAND_GROUP_BEGIN ||
                    group_depth >= QGR_DISPLAY_LIST_MAX_GROUP_DEPTH) {
                    status = QGR_STATUS_ERR_UNSUPPORTED;
                    break;
                }
                group_saved[group_depth].fill_alpha =
                    marker->data.group.fill_alpha;
                group_saved[group_depth].stroke_alpha =
                    marker->data.group.stroke_alpha;
                group_saved[group_depth].blend_mode =
                    marker->data.group.blend_mode;
                ++group_depth;
                /* The Raster legacy executor starts every group body with
                 * alpha 1 and NORMAL blend, then composites the finished
                 * group with the invocation snapshot saved above. Mirror
                 * that inside the translated stream so paints without an
                 * explicit gs inside the form resolve identically. */
                status = qgr_display_list_set_fill_alpha(graphics, 1.0);
                if (status == QGR_STATUS_OK) {
                    status =
                        qgr_display_list_set_stroke_alpha(graphics, 1.0);
                }
                if (status == QGR_STATUS_OK) {
                    status = qgr_display_list_set_blend_mode(
                        graphics, QGR_BLEND_NORMAL);
                }
            }
            break;
        case QW_PDF_RENDER_OP_GROUP_END:
            if (group_depth == 0u) goto unsupported;
            status = qgr_display_list_end_group(graphics);
            if (status == QGR_STATUS_OK) {
                --group_depth;
                status = qgr_display_list_set_fill_alpha(
                    graphics, group_saved[group_depth].fill_alpha);
                if (status == QGR_STATUS_OK) {
                    status = qgr_display_list_set_stroke_alpha(
                        graphics, group_saved[group_depth].stroke_alpha);
                }
                if (status == QGR_STATUS_OK) {
                    status = qgr_display_list_set_blend_mode(
                        graphics, group_saved[group_depth].blend_mode);
                }
            }
            break;
        case QW_PDF_RENDER_OP_SHADING_AXIAL:
        case QW_PDF_RENDER_OP_SHADING_RADIAL: {
            QgrGradientResource gradient;
            uint32_t gradient_index = 0u;
            if (!pdf_shading_resource(pdf, op, &gradient) ||
                set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = borrow_images
                         ? qgr_display_list_add_gradient_borrowed(
                               graphics, &gradient, &gradient_index)
                         : qgr_display_list_add_gradient(graphics, &gradient,
                                                         &gradient_index);
            if (status == QGR_STATUS_OK) {
                status = qgr_display_list_draw_gradient(graphics,
                                                        gradient_index);
            }
            break;
        }
        case QW_PDF_RENDER_OP_MESH_GOURAUD: {
            QgrMeshResource mesh;
            uint32_t mesh_index = 0u;
            uint32_t fv = op->data.mesh.first_vertex;
            uint32_t vc = op->data.mesh.vertex_count;
            uint32_t ft = op->data.mesh.first_triangle;
            uint32_t tc = op->data.mesh.triangle_count;
            if (pdf->mesh_vertices == NULL || pdf->mesh_triangles == NULL ||
                fv > pdf->mesh_vertex_count ||
                vc > pdf->mesh_vertex_count - fv ||
                ft > pdf->mesh_triangle_count ||
                tc > pdf->mesh_triangle_count - ft ||
                vc == 0u || tc == 0u ||
                set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            mesh.vertices = (const QgrGouraudVertex *)(const void *)
                &pdf->mesh_vertices[fv];
            mesh.vertex_count = vc;
            mesh.triangles = (const QgrMeshTriangle *)(const void *)
                &pdf->mesh_triangles[ft];
            mesh.triangle_count = tc;
            status = borrow_images
                         ? qgr_display_list_add_mesh_borrowed(
                               graphics, &mesh, &mesh_index)
                         : qgr_display_list_add_mesh(graphics, &mesh,
                                                     &mesh_index);
            if (status == QGR_STATUS_OK) {
                status = qgr_display_list_draw_mesh(graphics, mesh_index);
            }
            break;
        }
        case QW_PDF_RENDER_OP_MOVE_TO:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_move_to(graphics, op->data.point.x,
                                              op->data.point.y);
            break;
        case QW_PDF_RENDER_OP_LINE_TO:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_line_to(graphics, op->data.point.x,
                                              op->data.point.y);
            break;
        case QW_PDF_RENDER_OP_CURVE_TO:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_curve_to(
                graphics, op->data.curve.x1, op->data.curve.y1,
                op->data.curve.x2, op->data.curve.y2, op->data.curve.x3,
                op->data.curve.y3);
            break;
        case QW_PDF_RENDER_OP_CLOSE_PATH:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_close_path(graphics);
            break;
        case QW_PDF_RENDER_OP_RECT:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_rect(
                graphics, op->data.rect.x, op->data.rect.y,
                op->data.rect.width, op->data.rect.height);
            break;
        case QW_PDF_RENDER_OP_FILL:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            if (pdf->pattern_count > 0u &&
                op->data.paint.pattern_index >= 0) {
                uint32_t pattern_index =
                    (uint32_t)op->data.paint.pattern_index;
                if (pattern_map == NULL || pattern_index >= pattern_slots ||
                    pattern_map[pattern_index] == UINT32_MAX)
                    goto unsupported;
                status = qgr_display_list_fill_pattern(
                    graphics, pattern_map[pattern_index],
                    op->data.paint.rule);
            } else {
                status =
                    qgr_display_list_fill(graphics, op->data.paint.rule);
            }
            break;
        case QW_PDF_RENDER_OP_STROKE:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            if (pdf->pattern_count > 0u &&
                op->data.paint.pattern_index >= 0) {
                uint32_t pattern_index =
                    (uint32_t)op->data.paint.pattern_index;
                if (pattern_map == NULL || pattern_index >= pattern_slots ||
                    pattern_map[pattern_index] == UINT32_MAX)
                    goto unsupported;
                status = qgr_display_list_stroke_pattern(
                    graphics, pattern_map[pattern_index]);
            } else {
                status = qgr_display_list_stroke(graphics);
            }
            break;
        case QW_PDF_RENDER_OP_CLIP:
            if (set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            status = qgr_display_list_clip(graphics, op->data.paint.rule);
            break;
        case QW_PDF_RENDER_OP_END_PATH:
            status = qgr_display_list_end_path(graphics);
            break;
        case QW_PDF_RENDER_OP_IMAGE: {
            uint32_t pdf_index = op->data.image.image_index;
            const QwPdfRenderImageEntry *entry;
            if (pdf_index >= pdf->image_count ||
                set_graphics_transform(graphics, &op->ctm) != QW_STATUS_OK) {
                goto unsupported;
            }
            if (image_map[pdf_index] == UINT32_MAX) {
                QgrImageResource resource;
                uint32_t graphics_index = 0u;
                entry = &pdf->images[pdf_index];
                memset(&resource, 0, sizeof(resource));
                resource.data = entry->data;
                resource.size = entry->size;
                resource.media_type = entry->media_type;
                resource.width = entry->width;
                resource.height = entry->height;
                resource.bits_per_component = entry->bits_per_component;
                resource.color_components = entry->color_components;
                resource.mask = entry->mask;
                resource.mask_size = entry->mask_size;
                resource.mask_width = entry->mask_width;
                resource.mask_height = entry->mask_height;
                resource.has_decode = entry->has_decode;
                memcpy(resource.decode, entry->decode, sizeof(resource.decode));
                status = borrow_images
                             ? qgr_display_list_add_image_borrowed(
                                   graphics, &resource, &graphics_index)
                             : qgr_display_list_add_image(
                                   graphics, &resource, &graphics_index);
                if (status != QGR_STATUS_OK) {
                    free(image_map);
                    return status == QGR_STATUS_ERR_OUT_OF_MEMORY
                               ? QW_STATUS_ERR_OUT_OF_MEMORY
                               : QW_STATUS_ERR_UNSUPPORTED;
                }
                image_map[pdf_index] = graphics_index;
            }
            status = qgr_display_list_draw_image(
                graphics, image_map[pdf_index], op->data.image.x,
                op->data.image.y, op->data.image.width, op->data.image.height);
            break;
        }
        case QW_PDF_RENDER_OP_TEXT: {
            QwGlyphScratch scratch;
            int is_layout = 0;
            int stroke_text;
            uint32_t paint_mode;
            QwStatus text_status;
            if (op->data.text.text_index >= pdf->text_count) {
                goto unsupported;
            }
            if (pdf->texts[op->data.text.text_index].mode == 3u) {
                /* Tr 3 is invisible: it paints no glyph and changes no state. */
                status = QGR_STATUS_OK;
                break;
            }
            /* The PDF Tr values and QgrTextPaintMode share values 0..7. */
            paint_mode = pdf->texts[op->data.text.text_index].mode;
            if (paint_mode > QGR_TEXT_CLIP ||
                (op->data.text.defer_clip && paint_mode < QGR_TEXT_FILL_CLIP))
                goto unsupported;
            stroke_text = paint_mode == QGR_TEXT_STROKE ||
                          paint_mode == QGR_TEXT_FILL_STROKE ||
                          paint_mode == QGR_TEXT_STROKE_CLIP ||
                          paint_mode == QGR_TEXT_FILL_STROKE_CLIP;
            is_layout =
                (pdf->texts[op->data.text.text_index].flags &
                 QW_PDF_RENDER_TEXT_FLAG_LAYOUT) != 0u;
            text_status = is_layout
                              ? build_layout_run(pdf, op, &scratch, cache, unresolved)
                              : build_legacy_truetype_run(pdf, op, &scratch);
            if (text_status != QW_STATUS_OK) {
                glyph_scratch_free(&scratch);
                if (text_status == QW_STATUS_ERR_OUT_OF_MEMORY) {
                    free(image_map);
                    return text_status;
                }
                goto unsupported;
            }
            if (is_layout) {
                QgrMatrix identity = {1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
                if (qgr_display_list_set_transform(graphics, &identity) !=
                    QGR_STATUS_OK) {
                    glyph_scratch_free(&scratch);
                    goto unsupported;
                }
            } else if (set_graphics_transform(graphics, &op->ctm) !=
                       QW_STATUS_OK) {
                glyph_scratch_free(&scratch);
                goto unsupported;
            }
            /* The PDF text op carries its fill colour; Graphics snapshots
             * colour into the glyph run, so set it only around drawing. */
            status = qgr_display_list_set_fill_color(
                graphics,
                (double)((op->data.text.color >> 16) & 0xFFu) / 255.0,
                (double)((op->data.text.color >> 8) & 0xFFu) / 255.0,
                (double)(op->data.text.color & 0xFFu) / 255.0);
            if (status != QGR_STATUS_OK) {
                glyph_scratch_free(&scratch);
                break;
            }
            if (stroke_text) {
                const QwPdfRenderTextEntry *entry =
                    &pdf->texts[op->data.text.text_index];
                status = qgr_display_list_set_stroke_color(
                    graphics,
                    (double)((entry->stroke_color >> 16) & 0xFFu) / 255.0,
                    (double)((entry->stroke_color >> 8) & 0xFFu) / 255.0,
                    (double)(entry->stroke_color & 0xFFu) / 255.0);
                if (status == QGR_STATUS_OK)
                    status = qgr_display_list_set_line_width(
                        graphics, entry->stroke_width);
                if (status != QGR_STATUS_OK) {
                    glyph_scratch_free(&scratch);
                    break;
                }
            }
            if (scratch.glyph_count == 0u) {
                /* Dropping a clip with no outline could expose hidden pixels. */
                status = paint_mode >= QGR_TEXT_FILL_CLIP
                             ? QGR_STATUS_ERR_UNSUPPORTED : QGR_STATUS_OK;
            } else {
                status = qgr_display_list_draw_glyphs_with_font(
                    graphics, scratch.segments, scratch.segment_count,
                    scratch.glyphs, scratch.glyph_count, paint_mode,
                    QGR_GLYPH_RUN_FLAG_LEGACY_QUAD |
                        (op->data.text.defer_clip ? QGR_GLYPH_RUN_FLAG_DEFER_CLIP : 0u) |
                        (is_layout ? QGR_GLYPH_RUN_FLAG_PROVENANCE : 0u),
                    scratch.font_size,
                    scratch.font_identity);
            }
            glyph_scratch_free(&scratch);
            if (status == QGR_STATUS_OK) {
                status = qgr_display_list_set_fill_color(
                    graphics, fill_rgb[0], fill_rgb[1], fill_rgb[2]);
            }
            if (status == QGR_STATUS_OK && stroke_text) {
                status = qgr_display_list_set_stroke_color(
                    graphics, stroke_rgb[0], stroke_rgb[1], stroke_rgb[2]);
                if (status == QGR_STATUS_OK)
                    status = qgr_display_list_set_line_width(
                        graphics, line_width);
            }
            if (is_layout && status == QGR_STATUS_OK)
                (void)set_graphics_transform(graphics, &op->ctm);
            break;
        }
        default:
            goto unsupported;
        }
        if (status != QGR_STATUS_OK) {
            free(image_map);
            return status == QGR_STATUS_ERR_OUT_OF_MEMORY
                       ? QW_STATUS_ERR_OUT_OF_MEMORY
                       : QW_STATUS_ERR_UNSUPPORTED;
        }
        continue;
unsupported:
        free(image_map);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    free(image_map);
    return QW_STATUS_OK;
}

static QwStatus graphics_status_from_qgr(QgrStatus status) {
    if (status == QGR_STATUS_OK) return QW_STATUS_OK;
    if (status == QGR_STATUS_ERR_OUT_OF_MEMORY)
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    if (status == QGR_STATUS_ERR_RESOURCE_LIMIT)
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    return QW_STATUS_ERR_UNSUPPORTED;
}

static QwStatus validate_pattern_ranges(const QwPdfDisplayList *pdf) {
    size_t p, q;
    if (pdf->pattern_count > SIZE_MAX / sizeof(uint32_t) ||
        pdf->op_count == 0u || pdf->ops == NULL || pdf->patterns == NULL)
        return QW_STATUS_ERR_UNSUPPORTED;
    for (p = 0u; p < pdf->pattern_count; ++p) {
        size_t first = (size_t)pdf->patterns[p].first_op;
        size_t count = (size_t)pdf->patterns[p].op_count;
        if (first > pdf->op_count || count > pdf->op_count - first)
            return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (p = 0u; p < pdf->pattern_count; ++p) {
        size_t pf = (size_t)pdf->patterns[p].first_op;
        size_t pe = pf + (size_t)pdf->patterns[p].op_count;
        for (q = p + 1u; q < pdf->pattern_count; ++q) {
            size_t qf = (size_t)pdf->patterns[q].first_op;
            size_t qe = qf + (size_t)pdf->patterns[q].op_count;
            if (pf >= qe || qf >= pe) continue;
            if ((pf <= qf && qe <= pe) || (qf <= pf && pe <= qe)) {
                if (pf == qf && pe == qe)
                    return QW_STATUS_ERR_UNSUPPORTED;
                continue;
            }
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    return QW_STATUS_OK;
}

static int pattern_is_direct_child(const QwPdfDisplayList *pdf, size_t owner,
                                   size_t begin, size_t end,
                                   size_t candidate) {
    size_t cfirst, cend, r;
    if (candidate == owner || candidate >= pdf->pattern_count) return 0;
    cfirst = (size_t)pdf->patterns[candidate].first_op;
    cend = cfirst + (size_t)pdf->patterns[candidate].op_count;
    if (cfirst < begin || cend > end) return 0;
    for (r = 0u; r < pdf->pattern_count; ++r) {
        size_t rfirst, rend;
        if (r == owner || r == candidate) continue;
        rfirst = (size_t)pdf->patterns[r].first_op;
        rend = rfirst + (size_t)pdf->patterns[r].op_count;
        if (rfirst < begin || rend > end) continue;
        if (rfirst <= cfirst && rend >= cend &&
            (rfirst < cfirst || rend > cend))
            return 0;
    }
    return 1;
}

static QwStatus build_pattern_list(
    QgrDisplayList *graphics, const QwPdfDisplayList *pdf, size_t begin,
    size_t end, size_t owner, int borrow_images,
    const QwPdfGraphicsOutlineCache *cache,
    QwPdfGraphicsUnresolved *unresolved) {
    uint32_t *pattern_map = NULL;
    uint8_t *skip_ops = NULL;
    QwStatus status = QW_STATUS_OK;
    size_t p;
    if (pdf->pattern_count > 0u) {
        pattern_map =
            (uint32_t *)malloc(pdf->pattern_count * sizeof(uint32_t));
        skip_ops = (uint8_t *)calloc(pdf->op_count, sizeof(uint8_t));
        if (pattern_map == NULL || skip_ops == NULL) {
            free(pattern_map);
            free(skip_ops);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (p = 0u; p < pdf->pattern_count; ++p)
            pattern_map[p] = UINT32_MAX;
    }
    for (p = 0u; p < pdf->pattern_count && status == QW_STATUS_OK; ++p) {
        const QwPdfRenderPattern *cell = &pdf->patterns[p];
        QgrDisplayList *content;
        QgrPatternResource resource;
        QgrStatus qgr;
        size_t first = (size_t)cell->first_op;
        size_t count = (size_t)cell->op_count;
        size_t j;
        uint32_t index = UINT32_MAX;
        if (!pattern_is_direct_child(pdf, owner, begin, end, p)) continue;
        content = qgr_display_list_create();
        if (content == NULL) {
            status = QW_STATUS_ERR_OUT_OF_MEMORY;
            break;
        }
        status = build_pattern_list(
            content, pdf, first, first + count, p, borrow_images, cache,
            unresolved);
        if (status == QW_STATUS_OK)
            status = graphics_status_from_qgr(
                qgr_display_list_finish(content));
        if (status != QW_STATUS_OK) {
            qgr_display_list_destroy(content);
            break;
        }
        memset(&resource, 0, sizeof(resource));
        resource.content = content;
        resource.bbox[0] = cell->bbox[0];
        resource.bbox[1] = cell->bbox[1];
        resource.bbox[2] = cell->bbox[2];
        resource.bbox[3] = cell->bbox[3];
        resource.xstep = cell->xstep;
        resource.ystep = cell->ystep;
        resource.matrix.a = cell->matrix.a;
        resource.matrix.b = cell->matrix.b;
        resource.matrix.c = cell->matrix.c;
        resource.matrix.d = cell->matrix.d;
        resource.matrix.e = cell->matrix.e;
        resource.matrix.f = cell->matrix.f;
        resource.has_matrix = cell->has_matrix ? 1 : 0;
        resource.paint_type = cell->paint_type == 2
                                  ? (int)QGR_PATTERN_UNCOLORED
                                  : (int)QGR_PATTERN_COLORED;
        qgr = qgr_display_list_add_pattern(graphics, &resource, &index);
        qgr_display_list_destroy(content);
        status = graphics_status_from_qgr(qgr);
        if (status != QW_STATUS_OK) break;
        pattern_map[p] = index;
        for (j = 0u; j < count; ++j) {
            if (skip_ops[first + j] != 0u) {
                status = QW_STATUS_ERR_UNSUPPORTED;
                break;
            }
            skip_ops[first + j] = 1u;
        }
    }
    if (status == QW_STATUS_OK) {
        status = build_graphics_ops(
            graphics, pdf, begin, end, borrow_images, cache, unresolved,
            pattern_map, pdf->pattern_count, skip_ops);
    }
    free(pattern_map);
    free(skip_ops);
    return status;
}

QwStatus qw_pdf_graphics_adapter_build(const QwPdfDisplayList *pdf,
                                       int borrow_images,
                                       const QwPdfGraphicsOutlineCache *cache,
                                       QwPdfGraphicsUnresolved *unresolved,
                                       QgrDisplayList **out_graphics) {
    QgrDisplayList *page;
    QwStatus status;
    if (pdf == NULL || out_graphics == NULL)
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_graphics = NULL;
    if (pdf->pattern_count > 0u) {
        status = validate_pattern_ranges(pdf);
        if (status != QW_STATUS_OK) return status;
    }
    page = qgr_display_list_create();
    if (page == NULL) return QW_STATUS_ERR_OUT_OF_MEMORY;
    status = build_pattern_list(page, pdf, 0u, pdf->op_count, SIZE_MAX,
                                borrow_images != 0, cache, unresolved);
    if (status == QW_STATUS_OK)
        status = graphics_status_from_qgr(qgr_display_list_finish(page));
    if (status != QW_STATUS_OK) {
        qgr_display_list_destroy(page);
        return status;
    }
    *out_graphics = page;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_display_list_to_graphics(const QwPdfDisplayList *list,
                                         int borrow_images,
                                         QgrDisplayList **out_graphics) {
    return qw_pdf_display_list_to_graphics_ex(list, borrow_images, NULL, NULL,
                                               out_graphics);
}

QwStatus qw_pdf_display_list_to_graphics_ex(
    const QwPdfDisplayList *list, int borrow_images,
    const QwPdfGraphicsOutlineCache *cache, QwPdfGraphicsUnresolved *unresolved,
    QgrDisplayList **out_graphics) {
    QwPdfGraphicsUnresolved pending = {0};
    QwStatus status;
    if (out_graphics != NULL) *out_graphics = NULL;
    if (unresolved) *unresolved = pending;
    if (list == NULL || out_graphics == NULL ||
        (cache && (cache->struct_size != sizeof(*cache) ||
                   !cache->lookup || !cache->store))) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    status = qw_pdf_graphics_adapter_build(list, borrow_images != 0,
                                           cache, &pending, out_graphics);
    if (status != QW_STATUS_OK) {
        *out_graphics = NULL;
        return status == QW_STATUS_ERR_OUT_OF_MEMORY
                   ? QW_STATUS_ERR_OUT_OF_MEMORY
                   : QW_STATUS_ERR_UNSUPPORTED;
    }
    if (unresolved) *unresolved = pending;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_render_page_to_graphics(
    QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QgrDisplayList **out_graphics, QwPdfRenderDiagnostics *out_diagnostics) {
    QwPdfDisplayList list;
    QwStatus status;
    if (out_graphics == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    *out_graphics = NULL;
    if (doc == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    memset(&list, 0, sizeof(list));
    status = qw_pdf_render_page_for_purpose(doc, index, purpose, &list,
                                            out_diagnostics);
    if (status != QW_STATUS_OK) {
        qw_pdf_display_list_free(&list);
        return status;
    }
    status = qw_pdf_display_list_to_graphics(&list, 0, out_graphics);
    qw_pdf_display_list_free(&list);
    return status;
}
