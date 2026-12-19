/*
 * PDF raster paths and images: curve flattening, area-coverage masks, text
 * clipping, fills, clips and image sampling.
 */

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/jbig2/jbig2.h"
#include "quirewise/jp2/jp2.h"
#include "quirewise/jpeg/jpeg.h"
#include "pdf_raster_private.h"
#include "pdf_sample.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

QW_PDF_RASTER_LOCAL int qw_raster_push(RasterCtx *ctx, double x, double y) {
    if (ctx->oom) return 0;
    if (ctx->path_count == ctx->path_capacity) {
        if (ctx->path_capacity > SIZE_MAX / sizeof(RasterPoint) / 2u) {
            ctx->oom = 1;
            return 0;
        }
        size_t next = ctx->path_capacity == 0u ? 32u : ctx->path_capacity * 2u;
        RasterPoint *grown = (RasterPoint *)realloc(
            ctx->path, next * sizeof(RasterPoint));
        if (grown == NULL) {
            ctx->oom = 1;
            return 0;
        }
        ctx->path = grown;
        ctx->path_capacity = next;
    }
    ctx->path[ctx->path_count].x = x;
    ctx->path[ctx->path_count].y = y;
    ctx->path[ctx->path_count].move = ctx->path_count == ctx->subpath_start;
    ++ctx->path_count;
    return 1;
}

void qw_raster_reset_path(RasterCtx *ctx) {
    ctx->path_count = 0u;
    ctx->has_subpath = 0;
    ctx->subpath_start = 0u;
}

void qw_raster_point(const RasterCtx *ctx, const QwPdfRenderMatrix *m,
                     double x, double y, double *out_x, double *out_y) {
    double ux = m->a * x + m->c * y + m->e;
    double uy = m->b * x + m->d * y + m->f;
    *out_x = (ux - ctx->x0) * ctx->scale - ctx->device_offset_x;
    *out_y = (ctx->y1 - uy) * ctx->scale - ctx->device_offset_y;
}

void qw_raster_flatten_curve(RasterCtx *ctx, const QwPdfRenderMatrix *m,
                             double x0, double y0, double x1, double y1,
                             double x2, double y2, double x3, double y3,
                             int depth) {
    /* Bound chord error by max |B''| / 8 in device space. This also
     * handles loops whose chord has zero length. */
    double ax = x0 - 2.0 * x1 + x2, ay = y0 - 2.0 * y1 + y2;
    double bx = x1 - 2.0 * x2 + x3, by = y1 - 2.0 * y2 + y3;
    double da = hypot(m->a * ax + m->c * ay, m->b * ax + m->d * ay);
    double db = hypot(m->a * bx + m->c * by, m->b * bx + m->d * by);
    if (ctx->oom) return;
    if (depth >= 12 || 0.75 * ctx->scale * fmax(da, db) <= 1.0 / 32.0) {
        (void)qw_raster_push(ctx, x3, y3);
        return;
    }
    {
        double x01 = (x0 + x1) / 2.0, y01 = (y0 + y1) / 2.0;
        double x12 = (x1 + x2) / 2.0, y12 = (y1 + y2) / 2.0;
        double x23 = (x2 + x3) / 2.0, y23 = (y2 + y3) / 2.0;
        double x012 = (x01 + x12) / 2.0, y012 = (y01 + y12) / 2.0;
        double x123 = (x12 + x23) / 2.0, y123 = (y12 + y23) / 2.0;
        double xm = (x012 + x123) / 2.0, ym = (y012 + y123) / 2.0;
        qw_raster_flatten_curve(ctx, m, x0, y0, x01, y01, x012, y012, xm, ym,
                                depth + 1);
        qw_raster_flatten_curve(ctx, m, xm, ym, x123, y123, x23, y23, x3, y3,
                                depth + 1);
    }
}

static void qw_raster_apply_mask(RasterCtx *ctx, RasterBounds bounds,
                                 const double *rgb, double alpha, int clip) {
    int x, y;
    for (y = bounds.top; y < bounds.bottom; ++y) {
        if (qw_raster_cancelled(ctx)) break;
        for (x = bounds.left; x < bounds.right; ++x) {
            size_t at = (size_t)y * ctx->width + x;
            uint8_t coverage = ctx->paint_mask[at];
            if (ctx->glyph && ctx->glyph->hint > 0.0)
                coverage = ctx->gamma[coverage];
            if (clip && ctx->text_clip != NULL && coverage > ctx->text_clip[at]) {
                ctx->text_clip[at] = coverage;
            }
            if (rgb != NULL && coverage != 0u) {
                qw_raster_blend(ctx, x, y, rgb, (int)(coverage * alpha + 0.5));
            }
        }
    }
}

/* The scan converter overwrites only the current bounds. Reuse this
 * buffer for every fill and stroke without clearing the entire page. */
void qw_raster_paint(RasterCtx *ctx, const QwPdfRenderOp *op, int rule,
                     const double *rgb, double alpha, int clip) {
    RasterBounds bounds;
    if (ctx->path_count < 2u) return;
    if (ctx->paint_mask == NULL) {
        ctx->paint_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (ctx->paint_mask == NULL) { ctx->oom = 1; return; }
    }
    if (!qw_raster_mask_path(ctx, ctx->paint_mask, rule, &op->ctm, &bounds)) {
        ctx->oom = 1;
        return;
    }
    if (ctx->glyph && !ctx->cancelled) qw_glyph_store_mask(ctx, bounds);
    qw_raster_apply_mask(ctx, bounds, rgb, alpha, clip);
}

static void qw_raster_text_clip_begin(RasterCtx *ctx) {
    if (ctx->text_clip != NULL) return;
    ctx->text_clip = (uint8_t *)calloc((size_t)ctx->width * ctx->height, 1u);
    if (!ctx->text_clip) ctx->oom = 1;
}

static void qw_raster_text_clip_finish(RasterCtx *ctx) {
    size_t i;
    if (ctx->text_clip == NULL) {
        return;
    }
    if (ctx->clip == NULL) {
        ctx->clip = ctx->text_clip;
        ctx->text_clip = NULL;
        return;
    }
    for (i = 0u; i < (size_t)ctx->width * (size_t)ctx->height; ++i) {
        if (ctx->text_clip[i] < ctx->clip[i]) {
            ctx->clip[i] = ctx->text_clip[i];
        }
    }
    free(ctx->text_clip);
    ctx->text_clip = NULL;
}

/* Draws the self-authored Symbol/ZapfDingbats polygon glyph: 1000/em units,
 * y up, nonzero winding. `local` carries the layout placement matrix in
 * data.text.matrix and an identity CTM. */
static void qw_raster_layout_self_path(RasterCtx *ctx,
                                       const QwPdfRenderOp *local,
                                       const QwPdfFontDrawGlyph *draw) {
    const QwPdfRenderMatrix *m = &local->data.text.matrix;
    size_t first = 0u;
    size_t contour;
    for (contour = 0u; contour < draw->self_outline.contour_count; ++contour) {
        size_t points = draw->self_outline.contour_counts[contour];
        size_t last = first + points;
        size_t i;
        if (last > draw->self_outline.point_count)
            break;
        if (points == 0u) {
            first = last;
            continue;
        }
        ctx->has_subpath = 1;
        ctx->subpath_start = ctx->path_count;
        for (i = first; i < last; ++i) {
            double fx = (double)draw->self_outline.xs[i] / 1000.0;
            double fy = (double)draw->self_outline.ys[i] / 1000.0;
            (void)qw_raster_push(ctx, m->a * fx + m->c * fy + m->e,
                                 m->b * fx + m->d * fy + m->f);
        }
        first = last;
    }
}

/* layout-driven text op: every glyph carries its own page placement matrix and is
 * resolved through the 内置 font bridge. Diagnostics count missing,
 * substituted, invisible and unknown glyphs per glyph and per operation, so a
 * valid operation that also contains a missing glyph is still reported. */
void qw_raster_layout_text(RasterCtx *ctx, const QwPdfRenderOp *op,
                           const QwPdfDisplayList *list) {
    const QwPdfRenderTextEntry *entry;
    QwPdfRasterDiagnostics *diag = ctx->diag;
    double rgb[3];
    double stroke_rgb[3];
    int mode;
    int paint_fill;
    int paint_stroke;
    int want_clip;
    double saved_width;
    double saved_stroke[3];
    uint32_t color;
    int op_missing = 0;
    int op_substituted = 0;
    size_t g;

    entry = &list->texts[op->data.text.text_index];
    if (list->layout == NULL || list->layout_glyphs == NULL ||
        (size_t)entry->layout_glyph_offset + entry->layout_glyph_count >
            list->layout_glyph_count) {
        ++ctx->skipped;
        return;
    }
    mode = (int)entry->mode;
    paint_fill = mode == 0 || mode == 2 || mode == 4 || mode == 6;
    paint_stroke = mode == 1 || mode == 2 || mode == 5 || mode == 6;
    want_clip = mode >= 4;
    if (!paint_fill && !paint_stroke && !want_clip)
        return;
    color = op->data.text.color;
    if (color == 0u) {
        rgb[0] = ctx->fill[0];
        rgb[1] = ctx->fill[1];
        rgb[2] = ctx->fill[2];
    } else {
        rgb[0] = (double)((color >> 16) & 0xFFu) / 255.0;
        rgb[1] = (double)((color >> 8) & 0xFFu) / 255.0;
        rgb[2] = (double)(color & 0xFFu) / 255.0;
    }
    stroke_rgb[0] = (double)((entry->stroke_color >> 16) & 0xFFu) / 255.0;
    stroke_rgb[1] = (double)((entry->stroke_color >> 8) & 0xFFu) / 255.0;
    stroke_rgb[2] = (double)(entry->stroke_color & 0xFFu) / 255.0;
    saved_width = ctx->line_width;
    memcpy(saved_stroke, ctx->stroke, sizeof(saved_stroke));
    if (want_clip)
        qw_raster_text_clip_begin(ctx);
    if (!ctx->paint_mask) {
        ctx->paint_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (!ctx->paint_mask) {
            ctx->oom = 1;
            return;
        }
    }
    for (g = 0u; g < entry->layout_glyph_count; ++g) {
        const QwPdfRenderLayoutGlyph *record =
            &list->layout_glyphs[entry->layout_glyph_offset + g];
        QwPdfFontDrawGlyph draw;
        QwPdfRenderOp local = *op;
        QwError glyph_error;
        int invisible;
        int draw_actions;
        if (qw_raster_cancelled(ctx))
            break;
        memset(&draw, 0, sizeof(draw));
        draw.struct_size = sizeof(draw);
        memset(&glyph_error, 0, sizeof(glyph_error));
        if (qw_pdf_view_layout_glyph(list->layout, record->glyph_id, &draw,
                                     &glyph_error) != QW_STATUS_OK) {
            if (diag != NULL)
                ++diag->text_glyphs_unknown;
            continue;
        }
        switch (draw.kind) {
        case QW_PDF_FONT_DRAW_MISSING_UNMAPPED:
            if (diag != NULL) {
                ++diag->text_glyphs_missing;
                ++diag->text_missing_unmapped;
            }
            op_missing = 1;
            continue;
        case QW_PDF_FONT_DRAW_MISSING_NO_GLYPH:
            if (diag != NULL) {
                ++diag->text_glyphs_missing;
                ++diag->text_missing_no_glyph;
            }
            op_missing = 1;
            continue;
        case QW_PDF_FONT_DRAW_WHITESPACE:
        case QW_PDF_FONT_DRAW_TYPE3:
            continue;
        case QW_PDF_FONT_DRAW_UNKNOWN_OPAQUE:
        case QW_PDF_FONT_DRAW_NONE:
            if (diag != NULL)
                ++diag->text_glyphs_unknown;
            continue;
        default:
            break;
        }
        invisible = record->visibility == QW_PDF_LAYOUT_VISIBILITY_INVISIBLE ||
                    record->visibility == QW_PDF_LAYOUT_VISIBILITY_SEMANTIC_ONLY ||
                    record->visibility == QW_PDF_LAYOUT_VISIBILITY_BLANK ||
                    record->visibility == QW_PDF_LAYOUT_VISIBILITY_UNKNOWN;
        draw_actions = mode != 3 && (!invisible || want_clip);
        if (draw_actions) {
            int substituted =
                (draw.flags & (QW_PDF_FONT_DRAW_FLAG_SUBSTITUTED |
                               QW_PDF_FONT_DRAW_FLAG_FALLBACK |
                               QW_PDF_FONT_DRAW_FLAG_STYLE_SUBSTITUTED |
                               QW_PDF_FONT_DRAW_FLAG_COVERAGE_FALLBACK |
                               QW_PDF_FONT_DRAW_FLAG_EMBEDDED_PARTIAL)) != 0u;
            local.ctm = (QwPdfRenderMatrix){1.0, 0.0, 0.0, 1.0, 0.0, 0.0};
            local.data.text.matrix = record->matrix;
            local.data.text.size = 1.0;
            if (diag != NULL) {
                ++diag->text_glyphs_drawn;
                if (substituted) {
                    ++diag->text_glyphs_substituted;
                    op_substituted = 1;
                }
            }
            if (draw.kind == QW_PDF_FONT_DRAW_SELF) {
                qw_raster_layout_self_path(ctx, &local, &draw);
                if (paint_stroke) {
                    ctx->line_width = entry->stroke_width;
                    memcpy(ctx->stroke, stroke_rgb, sizeof(stroke_rgb));
                    qw_raster_stroke(ctx, &local);
                    ctx->line_width = saved_width;
                    memcpy(ctx->stroke, saved_stroke, sizeof(saved_stroke));
                }
                if (paint_fill || want_clip)
                    qw_raster_paint(ctx, &local, QW_PDF_FILL_RULE_NONZERO,
                                    paint_fill ? rgb : NULL, ctx->fill_alpha,
                                    want_clip);
                qw_raster_reset_path(ctx);
            } else if (draw.program != NULL && draw.gid != 0u) {
                QwPdfRenderFontEntry font;
                QwPdfRenderGlyph glyph;
                GlyphPlacement pos;
                RasterBounds bounds;
                int stroke_only =
                    paint_stroke && !want_clip && !paint_fill;
                memset(&font, 0, sizeof(font));
                font.data = (uint8_t *)draw.program;
                font.size = draw.program_size;
                font.is_cff = draw.program_kind == QW_PDF_FONT_PROGRAM_CFF ||
                              draw.program_kind == QW_PDF_FONT_PROGRAM_CFF2;
                font.units_per_em = (uint16_t)draw.units_per_em;
                glyph.gid = draw.gid;
                glyph.advance = record->advance_1000 < 65536u
                                    ? (uint16_t)record->advance_1000
                                    : 1000u;
                if (qw_glyph_placement(ctx, &local, &font, &glyph, 0.0,
                                       paint_stroke ? fabs(entry->stroke_width)
                                                    : -1.0,
                                       &pos))
                    ctx->glyph = &pos;
                if (ctx->glyph && (!paint_stroke || stroke_only) &&
                    qw_glyph_load_mask(ctx, &bounds)) {
                    if (pos.hint > 0.0)
                        qw_glyph_hint(ctx, &local.ctm);
                    qw_raster_apply_mask(
                        ctx, bounds,
                        stroke_only ? stroke_rgb : (paint_fill ? rgb : NULL),
                        stroke_only ? ctx->stroke_alpha : ctx->fill_alpha,
                        want_clip);
                } else {
                    qw_raster_glyph_path(ctx, &local, &font, &glyph, 0.0, 1.0,
                                         paint_stroke);
                    if (paint_stroke && !stroke_only)
                        ctx->glyph = NULL;
                    if (want_clip || paint_fill) {
                        if (ctx->glyph && pos.hint > 0.0)
                            qw_glyph_hint(ctx, &local.ctm);
                        qw_raster_paint(ctx, &local,
                                        QW_PDF_FILL_RULE_NONZERO,
                                        paint_fill ? rgb : NULL,
                                        ctx->fill_alpha, want_clip);
                    }
                    if (paint_stroke) {
                        ctx->line_width = entry->stroke_width;
                        memcpy(ctx->stroke, stroke_rgb, sizeof(stroke_rgb));
                        qw_raster_stroke(ctx, &local);
                        ctx->line_width = saved_width;
                        memcpy(ctx->stroke, saved_stroke,
                               sizeof(saved_stroke));
                    }
                    qw_raster_reset_path(ctx);
                }
                ctx->glyph = NULL;
            } else {
                if (diag != NULL) {
                    --diag->text_glyphs_drawn;
                    if (substituted)
                        --diag->text_glyphs_substituted;
                    ++diag->text_glyphs_unknown;
                }
            }
        }
    }
    memcpy(ctx->stroke, saved_stroke, sizeof(saved_stroke));
    if (want_clip && !op->data.text.defer_clip)
        qw_raster_text_clip_finish(ctx);
    if (diag != NULL) {
        if (op_missing)
            ++diag->text_ops_with_missing;
        if (op_substituted)
            ++diag->text_ops_with_substitution;
    }
}

void qw_raster_text(RasterCtx *ctx, const QwPdfRenderOp *op,
                    const QwPdfDisplayList *list) {
    const QwPdfRenderTextEntry *entry;
    const QwPdfRenderFontEntry *font;
    double size = op->data.text.size;
    double origin_x = 0.0;
    double rgb[3];
    double stroke_rgb[3];
    int mode;
    int paint_fill;
    int paint_stroke;
    int want_clip;
    double saved_width;
    double saved_stroke[3];
    uint32_t color;
    size_t g;

    if (op->data.text.text_index >= list->text_count) { ++ctx->skipped; return; }
    entry = &list->texts[op->data.text.text_index];
    if ((entry->flags & QW_PDF_RENDER_TEXT_FLAG_LAYOUT) != 0u) {
        qw_raster_layout_text(ctx, op, list);
        return;
    }
    if (entry->font_index >= list->font_count || entry->glyph_count == 0u ||
        (size_t)entry->glyph_offset + entry->glyph_count > list->glyph_count) {
        /* No usable font program or glyph table (for example a non-embedded
         * font): report the text op as skipped rather than dropping it. */
        ++ctx->skipped;
        return;
    }
    font = &list->fonts[entry->font_index];
    mode = (int)entry->mode;
    paint_fill = mode == 0 || mode == 2 || mode == 4 || mode == 6;
    paint_stroke = mode == 1 || mode == 2 || mode == 5 || mode == 6;
    want_clip = mode >= 4;
    if (!paint_fill && !paint_stroke && !want_clip) return;
    color = op->data.text.color;
    if (color == 0u) {
        rgb[0] = ctx->fill[0];
        rgb[1] = ctx->fill[1];
        rgb[2] = ctx->fill[2];
    } else {
        rgb[0] = (double)((color >> 16) & 0xFFu) / 255.0;
        rgb[1] = (double)((color >> 8) & 0xFFu) / 255.0;
        rgb[2] = (double)(color & 0xFFu) / 255.0;
    }
    stroke_rgb[0] = (double)((entry->stroke_color >> 16) & 0xFFu) / 255.0;
    stroke_rgb[1] = (double)((entry->stroke_color >> 8) & 0xFFu) / 255.0;
    stroke_rgb[2] = (double)(entry->stroke_color & 0xFFu) / 255.0;
    saved_width = ctx->line_width;
    memcpy(saved_stroke, ctx->stroke, sizeof(saved_stroke));
    if (want_clip) {
        qw_raster_text_clip_begin(ctx);
    }
    if (!ctx->paint_mask) {
        ctx->paint_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (!ctx->paint_mask) { ctx->oom = 1; return; }
    }
    for (g = 0u; g < entry->glyph_count; ++g) {
        const QwPdfRenderGlyph *glyph =
            &list->glyphs[entry->glyph_offset + g];
        if (qw_raster_cancelled(ctx)) break;
        if (glyph->gid != 0u) {
            GlyphPlacement pos;
            RasterBounds bounds;
            int stroke_only = paint_stroke && !want_clip && !paint_fill;
            if (qw_glyph_placement(ctx, op, font, glyph, origin_x,
                                   paint_stroke ? fabs(entry->stroke_width)
                                                : -1.0, &pos))
                ctx->glyph = &pos;
            if (ctx->glyph && (!paint_stroke || stroke_only) &&
                qw_glyph_load_mask(ctx, &bounds)) {
                if (pos.hint > 0.0) qw_glyph_hint(ctx, &op->ctm);
                qw_raster_apply_mask(
                    ctx, bounds,
                    stroke_only ? stroke_rgb : (paint_fill ? rgb : NULL),
                    stroke_only ? ctx->stroke_alpha : ctx->fill_alpha,
                    want_clip);
            } else {
                qw_raster_glyph_path(ctx, op, font, glyph, origin_x, size,
                                     paint_stroke);
                if (paint_stroke && !stroke_only) ctx->glyph = NULL;
                if (want_clip || paint_fill) {
                    if (ctx->glyph && pos.hint > 0.0)
                        qw_glyph_hint(ctx, &op->ctm);
                    qw_raster_paint(ctx, op, QW_PDF_FILL_RULE_NONZERO,
                                    paint_fill ? rgb : NULL, ctx->fill_alpha,
                                    want_clip);
                }
                if (paint_stroke) {
                    ctx->line_width = entry->stroke_width;
                    memcpy(ctx->stroke, stroke_rgb, sizeof(stroke_rgb));
                    qw_raster_stroke(ctx, op);
                    ctx->line_width = saved_width;
                }
                qw_raster_reset_path(ctx);
            }
            ctx->glyph = NULL;
        }
        origin_x += (double)glyph->advance / 1000.0 * size;
        origin_x += op->data.text.char_spacing;
        if (op->data.text.word_spacing != 0.0 &&
            entry->raw_length == entry->glyph_count &&
            entry->raw_offset <= list->strings_size &&
            entry->raw_length <= list->strings_size - entry->raw_offset &&
            list->strings[entry->raw_offset + g] == ' ') {
            origin_x += op->data.text.word_spacing;
        }
    }
    memcpy(ctx->stroke, saved_stroke, sizeof(saved_stroke));
    if (want_clip && !op->data.text.defer_clip) {
        qw_raster_text_clip_finish(ctx);
    }
}

void qw_raster_clip(RasterCtx *ctx, const QwPdfRenderOp *op, int rule) {
    size_t i, count = (size_t)ctx->width * ctx->height;
    RasterBounds bounds;
    uint8_t *mask = (uint8_t *)calloc(count, 1u);
    if (!mask || !qw_raster_mask_path(ctx, mask, rule, &op->ctm, &bounds)) {
        free(mask);
        ctx->oom = 1;
        return;
    }
    if (ctx->clip != NULL) {
        for (i = 0; i < count; ++i) {
            if ((i & 0xFFFFu) == 0u && qw_raster_cancelled(ctx)) break;
            if (ctx->clip[i] < mask[i]) mask[i] = ctx->clip[i];
        }
        free(ctx->clip);
    }
    ctx->clip = mask;
}

/* Integrate ink over a reduced scan pixel. JBIG2 stores 1 for ink, whereas
 * the subsequent PDF DeviceGray Decode mapping expects 0 for black. */
static double qw_raster_bilevel_gray(const uint8_t *bits, size_t stride,
                                     size_t width, size_t height,
                                     double x, double y, double dx, double dy) {
    double x0 = fmax(0.0, x - dx * 0.5);
    double y0 = fmax(0.0, y - dy * 0.5);
    double x1 = fmin((double)width, x + dx * 0.5);
    double y1 = fmin((double)height, y + dy * 0.5);
    double ink = 0.0;
    size_t row;
    for (row = (size_t)y0; row < y1; ++row) {
        const uint8_t *line = bits + row * stride;
        double weight = fmin(y1, row + 1.0) - fmax(y0, (double)row);
        size_t col;
        for (col = (size_t)x0; col < x1; ++col) {
            if (line[col >> 3] & (0x80u >> (col & 7u))) {
                ink += weight * (fmin(x1, col + 1.0) - fmax(x0, (double)col));
            }
        }
    }
    return 1.0 - ink / ((x1 - x0) * (y1 - y0));
}

/* Integrate opaque gray/RGB samples over a reduced pixel. The input
 * coordinates refer to the complete placement, even on a cropped tile. */
static void qw_raster_box_rgb(const uint8_t *data, size_t width, size_t height,
                              size_t channels, double x, double y,
                              double dx, double dy, double rgb[3]) {
    double x0 = fmax(0.0, x - dx * 0.5), x1 = fmin(width, x + dx * 0.5);
    double y0 = fmax(0.0, y - dy * 0.5), y1 = fmin(height, y + dy * 0.5);
    double area = (x1 - x0) * (y1 - y0);
    double sum[3] = {0};
    size_t row;
    if (!(area > 0.0)) {
        rgb[0] = rgb[1] = rgb[2] = 1.0;
        return;
    }
    for (row = (size_t)y0; row < y1; ++row) {
        const uint8_t *line = data + row * width * channels;
        double weight = fmin(y1, row + 1.0) - fmax(y0, row);
        size_t col;
        for (col = (size_t)x0; col < x1; ++col) {
            double w = weight * (fmin(x1, col + 1.0) - fmax(x0, col));
            size_t c;
            for (c = 0u; c < channels; ++c)
                sum[c] += w * line[col * channels + c];
        }
    }
    for (size_t c = 0u; c < 3u; ++c)
        rgb[c] = sum[channels == 1u ? 0 : c] / (255.0 * area);
}

void qw_raster_image(RasterCtx *ctx, const QwPdfRenderOp *op,
                     const QwPdfDisplayList *list) {
    const QwPdfRenderImageEntry *entry;
    const uint8_t *samples;
    size_t sample_width;
    size_t sample_height;
    size_t components;
    uint8_t *decoded_pixels = NULL;
    uint8_t *bilevel = NULL;
    size_t stride = 0u;
    double box_width = 0.0, box_height = 0.0;
    QwPageImage jp2_image;
    int has_jp2 = 0;
    int rgba_samples = 0;
    int reduce_rgb = 0;
    int filtered;
    ImageFilter filter;
    QwRasterSampleSource sample_source;
    QwRasterSampleAffine sample_affine;
    int generic_sample = 0;
    int decoded = 0;
    uint32_t index = op->data.image.image_index;
    double width;
    double height;
    double ax;
    double ay;
    double bx;
    double by;
    double det;
    double min_x;
    double max_x;
    double min_y;
    double max_y;
    int left;
    int right;
    int top;
    int bottom;
    int x;
    int y;

    if (index >= list->image_count) { ++ctx->skipped; return; }
    entry = &list->images[index];
    if (entry->data == NULL || entry->media_type == NULL ||
        entry->width == 0u || entry->height == 0u) { ++ctx->skipped; return; }
    samples = entry->data;
    sample_width = entry->width;
    sample_height = entry->height;
    components = (size_t)entry->color_components;
    if (strcmp(entry->media_type, "image/jpeg") == 0) {
        uint32_t jpeg_width = 0u;
        uint32_t jpeg_height = 0u;
        if (qwjpeg_decode_rgb8(entry->data, entry->size, &decoded_pixels,
                               &jpeg_width, &jpeg_height) != QW_STATUS_OK) {
            ++ctx->skipped;
            return;
        }
        samples = decoded_pixels;
        sample_width = jpeg_width;
        sample_height = jpeg_height;
        components = 3u;
        decoded = 1;
    } else if (strcmp(entry->media_type, "image/jp2") == 0) {
        memset(&jp2_image, 0, sizeof(jp2_image));
        if (qwjp2_decode(entry->data, entry->size, &jp2_image) !=
            QW_STATUS_OK) {
            ++ctx->skipped;
            return;
        }
        if (jp2_image.kind == QW_PAGE_IMAGE_RGBA32) {
            components = 4u;
            rgba_samples = 1;
        } else if (jp2_image.kind == QW_PAGE_IMAGE_RGB24) {
            components = 3u;
        } else if (jp2_image.kind == QW_PAGE_IMAGE_GRAY8) {
            components = 1u;
        } else {
            qwjp2_free(&jp2_image); ++ctx->skipped; return;
        }
        samples = jp2_image.data;
        sample_width = jp2_image.width;
        sample_height = jp2_image.height;
        has_jp2 = 1;
    } else if (strcmp(entry->media_type, "image/jbig2") == 0) {
        if (sample_width > 262144u || sample_height > 262144u ||
            sample_width > (size_t)268435456u / sample_height) {
            ++ctx->skipped;
            return;
        }
        stride = qwjbig2_row_bytes(entry->width);
        components = 1u;
    } else if (strcmp(entry->media_type, "application/octet-stream") == 0) {
        if (entry->bits_per_component != 8 ||
            (components != 1u && components != 3u && components != 4u) ||
            entry->size < sample_width * sample_height * components) {
            ++ctx->skipped;
            return;
        }
    } else { ++ctx->skipped; return; }
    width = op->data.image.width;
    height = op->data.image.height;
    if (width == 0.0 || height == 0.0) {
        if (decoded == 1) qwjpeg_free(decoded_pixels);
        if (has_jp2) qwjp2_free(&jp2_image);
        return;
    }
    ax = ctx->scale * op->ctm.a * width;
    ay = -ctx->scale * op->ctm.b * width;
    bx = ctx->scale * op->ctm.c * height;
    by = -ctx->scale * op->ctm.d * height;
    det = ax * by - ay * bx;
    if (!isfinite(det) || fabs(det) < 1e-9) {
        if (decoded == 1) qwjpeg_free(decoded_pixels);
        if (has_jp2) qwjp2_free(&jp2_image);
        return;
    }
    if (stride != 0u) {
        size_t capacity = stride * sample_height;
        bilevel = (uint8_t *)malloc(capacity);
        if (bilevel == NULL ||
            qwjbig2_decode(entry->data, entry->size, entry->width, entry->height,
                           bilevel, capacity, NULL, NULL) != QW_STATUS_OK) {
            free(bilevel);
            if (decoded == 1) qwjpeg_free(decoded_pixels);
            if (has_jp2) qwjp2_free(&jp2_image);
            ++ctx->skipped;
            return;
        }
    }
    {
        /* Convert the image origin with the same device mapping as paths,
         * glyphs and shadings.  The band origin is subtracted in device
         * space, so an image in a device-aligned band lands on the same
         * pixels as its full-page crop (the old viewport path is
         * self-consistent because its page origin already moves). */
        double ex;
        double ey;
        qw_raster_point(ctx, &op->ctm, op->data.image.x, op->data.image.y,
                        &ex, &ey);
        if (bilevel != NULL && !entry->mask &&
            ((ay == 0.0 && bx == 0.0) || (ax == 0.0 && by == 0.0))) {
            /* Fit reduced scans to their device-pixel bounds before filtering.
             * Otherwise a fractional final row or column can lose its ink.
             * Snap the full placement, independent of the viewport clip. */
            if (fabs(ax) >= 1.0 && fabs(by) >= 1.0 &&
                fabs(ax) < sample_width && fabs(by) < sample_height) {
                double x1 = ex + ax, y1 = ey + by;
                ex = ax > 0.0 ? floor(ex + 0.001) : ceil(ex - 0.001);
                ey = by > 0.0 ? floor(ey + 0.001) : ceil(ey - 0.001);
                ax = (ax > 0.0 ? ceil(x1 - 0.001) : floor(x1 + 0.001)) - ex;
                by = (by > 0.0 ? ceil(y1 - 0.001) : floor(y1 + 0.001)) - ey;
                det = ax * by - ay * bx;
            }
            box_width = sample_width / fabs(ax + ay);
            box_height = sample_height / fabs(bx + by);
        }
        if (!bilevel && !entry->mask &&
            (components == 1u || components == 3u) &&
            ((ay == 0.0 && bx == 0.0) || (ax == 0.0 && by == 0.0))) {
            box_width = sample_width / fabs(ax + ay);
            box_height = sample_height / fabs(bx + by);
            reduce_rgb = box_width > 1.0 || box_height > 1.0;
        }
        /* Map a pixel footprint into top-down normalized source space.
         * Keep the exact area integrator for axis-aligned opaque scans. */
        {
            int aligned = (ay == 0.0 && bx == 0.0) ||
                          (ax == 0.0 && by == 0.0);
            double w;
            double h;
            filtered = !aligned || entry->mask || rgba_samples;
            /* Generic straight RGB / RGBA / grey payloads go through the 通用
             * device sampler (AREA + transparent outside): the locked Alpha
             * and centre-based affine conventions live in pdf_sample.h.
             * Masks, CMYK, bilevel and decode arrays keep the 既有采样 path. */
            generic_sample =
                filtered && bilevel == NULL && entry->mask == NULL &&
                !entry->has_decode &&
                (components == 1u || components == 3u ||
                 (components == 4u && rgba_samples));
            w = fmax((double)sample_width, (double)entry->mask_width);
            h = fmax((double)sample_height, (double)entry->mask_height);
            if (filtered) {
                double sx = hypot(by * w / det, ay * h / det);
                double sy = hypot(bx * w / det, ax * h / det);
                filter = (ImageFilter){
                    entry, samples, bilevel, sample_width, sample_height,
                    components, stride, rgba_samples,
                    by / det, ay / det, -bx / det, -ax / det,
                    (int)fmin(16, fmax(1, ceil(sx))),
                    (int)fmin(16, fmax(1, ceil(sy)))};
            }
        }
        if (filtered && generic_sample) {
            memset(&sample_source, 0, sizeof(sample_source));
            sample_source.pixels = samples;
            sample_source.width = sample_width;
            sample_source.height = sample_height;
            sample_source.channels = components;
            sample_source.has_alpha = rgba_samples;
            sample_affine.m00 = (double)sample_width * by / det;
            sample_affine.m01 = -(double)sample_width * bx / det;
            sample_affine.m02 =
                (double)sample_width * (bx * ey - by * ex) / det;
            sample_affine.m10 = (double)sample_height * ay / det;
            sample_affine.m11 = -(double)sample_height * ax / det;
            sample_affine.m12 =
                (double)sample_height -
                (double)sample_height * (ay * ex - ax * ey) / det;
        }
        min_x = ex;
        max_x = ex;
        min_y = ey;
        max_y = ey;
        {
            double corners[4][2] = {
                {ex + ax, ey + ay},
                {ex + bx, ey + by},
                {ex + ax + bx, ey + ay + by},
            };
            size_t c;
            for (c = 0u; c < 3u; ++c) {
                if (corners[c][0] < min_x) min_x = corners[c][0];
                if (corners[c][0] > max_x) max_x = corners[c][0];
                if (corners[c][1] < min_y) min_y = corners[c][1];
                if (corners[c][1] > max_y) max_y = corners[c][1];
            }
        }
        left = (int)floor(fmin(ctx->width, fmax(0, min_x)));
        right = (int)ceil(fmin(ctx->width, fmax(0, max_x)));
        top = (int)floor(fmin(ctx->height, fmax(0, min_y)));
        bottom = (int)ceil(fmin(ctx->height, fmax(0, max_y)));
        /* Common scan: axis-aligned opaque JPEG with no compositing.
         * Use the same inverse transform and pixel centers as the general
         * path, but compute horizontal sample offsets only once. */
        if (decoded == 1 && !reduce_rgb && ax > 0.0 && by < 0.0 &&
            bx == 0.0 && ay == 0.0 && ctx->fill_alpha == 1.0 && !ctx->clip &&
            !ctx->mask && !entry->mask && !entry->has_decode &&
            ctx->blend_mode == QW_PDF_BLEND_NORMAL &&
            right > left && bottom > top) {
            size_t *columns = malloc((size_t)(right - left) * sizeof(*columns));
            if (columns != NULL) {
                for (x = left; x < right; ++x) {
                    double s = by * ((double)x + 0.5 - ex) / det;
                    columns[x - left] = s < 0.0 || s >= 1.0
                        ? (size_t)-1 : (size_t)(s * (double)sample_width) * 3u;
                }
                for (y = top; y < bottom; ++y) {
                    if (qw_raster_cancelled(ctx)) break;
                    double t = ax * ((double)y + 0.5 - ey) / det;
                    const uint8_t *src;
                    uint8_t *dst;
                    if (t < 0.0 || t >= 1.0) continue;
                    src = samples + (sample_height - 1u - (size_t)(t * (double)sample_height))
                                      * sample_width * 3u;
                    dst = ctx->pixels + ((size_t)y * (size_t)ctx->width + (size_t)left) * 4u;
                    for (x = left; x < right; ++x, dst += 4) {
                        size_t col = columns[x - left];
                        if (col == (size_t)-1) continue;
                        memcpy(dst, src + col, 3u);
                        dst[3] = 255u;
                    }
                }
                free(columns);
                qwjpeg_free(decoded_pixels);
                return;
            }
        }
        for (y = top; y < bottom; ++y) {
            if (qw_raster_cancelled(ctx)) break;
            for (x = left; x < right; ++x) {
                double dx = (double)x + 0.5 - ex;
                double dy = (double)y + 0.5 - ey;
                double s = (by * dx - bx * dy) / det;
                double t = (-ay * dx + ax * dy) / det;
                size_t column;
                size_t row;
                size_t offset;
                const uint8_t *sample;
                double rgb[3];
                if (filtered) {
                    double alpha;
                    if (generic_sample) {
                        if (!qw_raster_sample_pixel(
                                &sample_source, &sample_affine, x, y,
                                QW_RASTER_SAMPLE_AREA,
                                QW_RASTER_SAMPLE_TRANSPARENT, rgb, &alpha))
                            continue;
                    } else {
                        alpha = qw_filter_image(&filter, s, 1.0 - t, rgb);
                    }
                    if (alpha > 0.0)
                        qw_raster_blend(ctx, x, y, rgb,
                                        qw_raster_channel(alpha *
                                                          ctx->fill_alpha));
                    continue;
                }
                if (s < 0.0 || s >= 1.0 || t < 0.0 || t >= 1.0) {
                    continue;
                }
                column = (size_t)(s * (double)sample_width);
                row = (size_t)(t * (double)sample_height);
                if (column >= sample_width) column = sample_width - 1u;
                if (row >= sample_height) row = sample_height - 1u;
                /* All PDF images store the top scanline first. The inverse
                 * CTM already accounts for reflection on either axis. */
                row = sample_height - 1u - row;
                offset = (row * sample_width + column) * components;
                sample = bilevel != NULL ? NULL : samples + offset;
                if (bilevel != NULL) {
                    if (box_width > 1.0 || box_height > 1.0) {
                        rgb[0] = qw_raster_bilevel_gray(
                            bilevel, stride, sample_width, sample_height,
                            s * sample_width, (1.0 - t) * sample_height,
                            box_width, box_height);
                    } else {
                        rgb[0] = (bilevel[row * stride + (column >> 3)] &
                                  (0x80u >> (column & 7u))) ? 0.0 : 1.0;
                    }
                    rgb[1] = rgb[2] = rgb[0];
                } else if (reduce_rgb) {
                    qw_raster_box_rgb(samples, sample_width, sample_height,
                                      components, s * sample_width,
                                      (1.0 - t) * sample_height,
                                      box_width, box_height, rgb);
                } else if (components == 1u) {
                    rgb[0] = (double)sample[0] / 255.0;
                    rgb[1] = rgb[0];
                    rgb[2] = rgb[0];
                } else if (components == 3u || rgba_samples) {
                    rgb[0] = (double)sample[0] / 255.0;
                    rgb[1] = (double)sample[1] / 255.0;
                    rgb[2] = (double)sample[2] / 255.0;
                } else {
                    double c = (double)sample[0] / 255.0;
                    double m = (double)sample[1] / 255.0;
                    double yy = (double)sample[2] / 255.0;
                    double k = (double)sample[3] / 255.0;
                    rgb[0] = (1.0 - c) * (1.0 - k);
                    rgb[1] = (1.0 - m) * (1.0 - k);
                    rgb[2] = (1.0 - yy) * (1.0 - k);
                }
                if (entry->has_decode) {
                    size_t channel;
                    for (channel = 0u; channel < 3u; ++channel) {
                        size_t pair = components == 1u ? 0u : channel * 2u;
                        double low = entry->decode[pair];
                        double high = entry->decode[pair + 1u];
                        double value = low + (high - low) * rgb[channel];
                        if (value < 0.0) value = 0.0;
                        if (value > 1.0) value = 1.0;
                        rgb[channel] = value;
                    }
                }
                qw_raster_blend(ctx, x, y, rgb,
                                (int)(255.0 * ctx->fill_alpha));
            }
        }
    }
    free(bilevel);
    if (decoded == 1) {
        qwjpeg_free(decoded_pixels);
    }
    if (has_jp2) {
        qwjp2_free(&jp2_image);
    }
}
