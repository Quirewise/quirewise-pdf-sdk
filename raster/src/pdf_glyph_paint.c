/* Text glyph outline construction: CFF, TrueType and Type 1 programs are
 * flattened into the rasteriser's current path. */

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "pdf_raster_private.h"

static void qw_raster_text_point(RasterCtx *ctx, const QwPdfRenderMatrix *tm,
                                 double scale, double origin_x, double fx,
                                 double fy) {
    double gx = fx * scale + origin_x;
    double gy = fy * scale;
    qw_raster_push(ctx, tm->a * gx + tm->c * gy + tm->e,
                   tm->b * gx + tm->d * gy + tm->f);
}

static void qw_raster_text_quad(RasterCtx *ctx, const QwPdfRenderOp *op,
                                double scale, double origin_x, double cx,
                                double cy, double ex, double ey,
                                double *last_x, double *last_y) {
    const QwPdfRenderMatrix *tm = &op->data.text.matrix;
    double sx = *last_x;
    double sy = *last_y;
    /* A quadratic's maximum deviation from its chord is |P0-2P1+P2|/4.
     * Uniform subdivision by n reduces that error by n squared. */
    double dx = (sx - 2.0 * cx + ex) * scale;
    double dy = (sy - 2.0 * cy + ey) * scale;
    double tx = tm->a * dx + tm->c * dy;
    double ty = tm->b * dx + tm->d * dy;
    const QwPdfRenderMatrix *m = &op->ctm;
    double error = 0.25 * ctx->scale * hypot(m->a * tx + m->c * ty,
                                            m->b * tx + m->d * ty);
    int steps = (int)fmin(256.0, fmax(1.0, ceil(sqrt(error * 64.0))));
    int step;
    for (step = 1; step <= steps; ++step) {
        double u = (double)step / steps;
        double v = 1.0 - u;
        double x = v * v * sx + 2.0 * v * u * cx + u * u * ex;
        double y = v * v * sy + 2.0 * v * u * cy + u * u * ey;
        qw_raster_text_point(ctx, tm, scale, origin_x, x, y);
    }
    *last_x = ex;
    *last_y = ey;
}

static void qw_raster_text_contour(RasterCtx *ctx,
                                   const QwPdfGlyphOutline *outline,
                                   const QwPdfRenderOp *op, double scale,
                                   double origin_x, size_t first, size_t last) {
    const QwPdfRenderMatrix *tm = &op->data.text.matrix;
    size_t start = first, end = last + 1u, i;
    int pending = 0;
    double px = 0.0, py = 0.0;
    double sx, sy, lx, ly;

    /* The point between consecutive off-curve controls is implicit, including
     * the last/first pair. An all-off-curve contour must visit every control. */
    if (outline->on_curve[first]) {
        sx = outline->x[first];
        sy = outline->y[first];
        ++start;
    } else if (outline->on_curve[last]) {
        sx = outline->x[last];
        sy = outline->y[last];
        --end;
    } else {
        sx = 0.5 * (outline->x[last] + outline->x[first]);
        sy = 0.5 * (outline->y[last] + outline->y[first]);
    }
    lx = sx;
    ly = sy;
    ctx->has_subpath = 1;
    ctx->subpath_start = ctx->path_count;
    qw_raster_text_point(ctx, tm, scale, origin_x, sx, sy);
    for (i = start; i < end; ++i) {
        double x = outline->x[i];
        double y = outline->y[i];
        if (outline->on_curve[i]) {
            if (pending) {
                qw_raster_text_quad(ctx, op, scale, origin_x, px, py, x, y,
                                    &lx, &ly);
                pending = 0;
            } else {
                qw_raster_text_point(ctx, tm, scale, origin_x, x, y);
                lx = x;
                ly = y;
            }
        } else {
            if (pending) {
                double mx = 0.5 * (px + x);
                double my = 0.5 * (py + y);
                qw_raster_text_quad(ctx, op, scale, origin_x, px, py, mx, my,
                                    &lx, &ly);
            }
            pending = 1;
            px = x;
            py = y;
        }
    }
    if (pending) {
        qw_raster_text_quad(ctx, op, scale, origin_x, px, py, sx, sy, &lx,
                            &ly);
    }
}

static void qw_raster_close_glyph_contour(RasterCtx *ctx) {
    if (ctx->path_count > ctx->subpath_start + 1u) {
        RasterPoint first = ctx->path[ctx->subpath_start];
        RasterPoint last = ctx->path[ctx->path_count - 1u];
        if (last.x != first.x || last.y != first.y) {
            (void)qw_raster_push(ctx, first.x, first.y);
        }
    }
}

/* Type 1 outlines are already polylines in 1/1000 em font units. */
#if defined(QW_PDF_TYPE1_GLYPHS)
static void qw_raster_glyph_type1(RasterCtx *ctx, const QwPdfRenderOp *op,
                                  const QwPdfRenderFontEntry *font,
                                  const QwPdfRenderGlyph *glyph,
                                  double origin_x, double size,
                                  int paint_stroke) {
    QwPdfType1Glyph outline;
    memset(&outline, 0, sizeof(outline));
    if (qw_pdf_type1_glyph_outline(font->data, font->size, glyph->gid,
                                   &outline)) {
        size_t contour;
        size_t first = 0u;
        double scale = size / 1000.0;
        for (contour = 0u; contour < outline.contour_count; ++contour) {
            size_t last = outline.contour_end[contour];
            size_t i;
            if (last >= outline.count) break;
            ctx->has_subpath = 1;
            ctx->subpath_start = ctx->path_count;
            for (i = first; i <= last; ++i) {
                qw_raster_text_point(ctx, &op->data.text.matrix, 1.0, origin_x,
                                     (double)outline.x[i] * scale,
                                     (double)outline.y[i] * scale);
            }
            if (paint_stroke) qw_raster_close_glyph_contour(ctx);
            first = last + 1u;
        }
    }
    qw_pdf_type1_glyph_free(&outline);
}
#endif

QW_PDF_RASTER_LOCAL void qw_raster_build_glyph(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin_x, double size,
    int paint_stroke) {
    if (font->is_cff) {
        QwPdfCffGlyph outline;
        double font_matrix[6];
        size_t i;
        qw_pdf_cff_font_transform(font->data, font->size, font_matrix);
        for (i = 0; i < 6u; ++i) font_matrix[i] *= size;
        memset(&outline, 0, sizeof(outline));
        if (qw_pdf_cff_glyph_outline(font->data, font->size, glyph->gid,
                                     &outline)) {
            size_t contour;
            size_t first = 0u;
            for (contour = 0u; contour < outline.contour_count; ++contour) {
                size_t last = outline.contour_end[contour];
                size_t point;
                if (last >= outline.count) break;
                ctx->has_subpath = 1;
                ctx->subpath_start = ctx->path_count;
                for (point = first; point <= last; ++point) {
                    double x = outline.x[point], y = outline.y[point];
                    qw_raster_text_point(
                        ctx, &op->data.text.matrix, 1.0, origin_x,
                        x * font_matrix[0] + y * font_matrix[2] + font_matrix[4],
                        x * font_matrix[1] + y * font_matrix[3] + font_matrix[5]);
                }
                if (paint_stroke) qw_raster_close_glyph_contour(ctx);
                first = last + 1u;
            }
        }
        qw_pdf_cff_glyph_free(&outline);
    }
#if defined(QW_PDF_TYPE1_GLYPHS)
    else if (qw_pdf_type1_probe(font->data, font->size)) {
        qw_raster_glyph_type1(ctx, op, font, glyph, origin_x, size,
                              paint_stroke);
    }
#endif
    else {
        QwPdfGlyphOutline outline;
        double scale = font->units_per_em != 0u
                           ? size / (double)font->units_per_em
                           : 1.0;
        memset(&outline, 0, sizeof(outline));
        if (qw_pdf_glyph_outline(font->data, font->size, glyph->gid,
                                 &outline)) {
            size_t contour;
            size_t first = 0u;
            for (contour = 0u; contour < outline.contour_count; ++contour) {
                size_t last = outline.contour_end[contour];
                if (last >= outline.count) break;
                qw_raster_text_contour(ctx, &outline, op, scale, origin_x,
                                       first, last);
                if (paint_stroke) qw_raster_close_glyph_contour(ctx);
                first = last + 1u;
            }
        }
        qw_pdf_glyph_outline_free(&outline);
    }
}
