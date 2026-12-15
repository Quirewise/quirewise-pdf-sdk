/*
 * PDF raster paths and images: curve flattening, scan-conversion masks, text
 * clipping, fills, clips and image sampling.
 */

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/jbig2/jbig2.h"
#include "quirewise/jp2/jp2.h"
#include "quirewise/jpeg/jpeg.h"
#include "pdf_raster_private.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

QW_PDF_RASTER_LOCAL int qw_raster_push(RasterCtx *ctx, double x, double y) {
    if (ctx->path_count == ctx->path_capacity) {
        size_t next = ctx->path_capacity == 0u ? 32u : ctx->path_capacity * 2u;
        RasterPoint *grown = (RasterPoint *)realloc(
            ctx->path, next * sizeof(RasterPoint));
        if (grown == NULL) {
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

void qw_raster_point(const RasterCtx *ctx,
                            const QwPdfRenderMatrix *m, double x, double y,
                            double *out_x, double *out_y) {
    double ux = m->a * x + m->c * y + m->e;
    double uy = m->b * x + m->d * y + m->f;
    *out_x = (ux - ctx->x0) * ctx->scale;
    *out_y = (ctx->y1 - uy) * ctx->scale;
}

void qw_raster_flatten_curve(RasterCtx *ctx, const QwPdfRenderMatrix *m,
                                    double x0, double y0, double x1, double y1,
                                    double x2, double y2, double x3, double y3,
                                    int depth) {
    double dx = x3 - x0;
    double dy = y3 - y0;
    double d1 = fabs((x1 - x3) * dy - (y1 - y3) * dx);
    double d2 = fabs((x2 - x3) * dy - (y2 - y3) * dx);
    double length = sqrt(dx * dx + dy * dy);
    if (depth >= 8 || (d1 + d2) <= 0.25 * (length + 1.0)) {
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

typedef struct RasterEdge {
    double x0, y0, x1, y1;
    int direction;
} RasterEdge;

typedef struct RasterCrossing {
    double x;
    int direction;
} RasterCrossing;

typedef struct RasterBounds {
    int left, top, right, bottom;
} RasterBounds;

static int qw_raster_edge_order(const void *a, const void *b) {
    double y = ((const RasterEdge *)a)->y0;
    double other = ((const RasterEdge *)b)->y0;
    return (y > other) - (y < other);
}

/* Glyphs integrate horizontal coverage at subpixel heights. Round only once
 * per pixel so adjacent filled intervals cannot introduce seams. */
#define QW_GLYPH_SAMPLES 16

static int qw_raster_mask_path(RasterCtx *ctx, uint8_t *mask,
                               int rule, const QwPdfRenderMatrix *m,
                               RasterBounds *glyph) {
    int samples = glyph != NULL ? QW_GLYPH_SAMPLES : 1;
    size_t count = 0u, first = 0u, active = 0u, end = 0u, i;
    double left = ctx->width, right = 0.0, top = ctx->height, bottom = 0.0;
    double *coverage = NULL;
    RasterEdge *edges;
    RasterCrossing *crossings;
    RasterBounds bounds;
    int y;
    if (glyph != NULL) memset(glyph, 0, sizeof(*glyph));
    if (ctx->path_count < 2u) return 1;
    if (ctx->path_count > SIZE_MAX / sizeof(*edges)) return 0;
    edges = (RasterEdge *)malloc(ctx->path_count * sizeof(*edges));
    crossings = (RasterCrossing *)malloc(ctx->path_count * sizeof(*crossings));
    if (edges == NULL || crossings == NULL) goto fail;
    for (i = 0u; i < ctx->path_count; ++i) {
        size_t next = i + 1u;
        double ax, ay, bx, by;
        if (ctx->path[i].move) first = i;
        /* Each contour closes on itself, never on the next move-to. */
        if (next == ctx->path_count || ctx->path[next].move) next = first;
        qw_raster_point(ctx, m, ctx->path[i].x, ctx->path[i].y, &ax, &ay);
        qw_raster_point(ctx, m, ctx->path[next].x, ctx->path[next].y, &bx, &by);
        if (ay == by || !isfinite(ax) || !isfinite(ay) ||
            !isfinite(bx) || !isfinite(by)) continue;
        if (ay < by) {
            edges[count] = (RasterEdge){ax, ay, bx, by, 1};
        } else {
            edges[count] = (RasterEdge){bx, by, ax, ay, -1};
        }
        left = fmin(left, fmin(ax, bx));
        right = fmax(right, fmax(ax, bx));
        top = fmin(top, edges[count].y0);
        bottom = fmax(bottom, edges[count].y1);
        ++count;
    }
    bounds.left = (int)floor(fmax(0.0, left));
    bounds.right = (int)ceil(fmin(ctx->width, right));
    bounds.top = (int)floor(fmax(0.0, top));
    bounds.bottom = (int)ceil(fmin(ctx->height, bottom));
    if (bounds.left >= bounds.right || bounds.top >= bounds.bottom) goto done;
    if (glyph != NULL) {
        *glyph = bounds;
        coverage = (double *)malloc((size_t)(bounds.right - bounds.left) *
                                    sizeof(*coverage));
        if (coverage == NULL) goto fail;
    }
    /* Only revisit edges intersecting this scanline. In particular, curves
     * flattened into many short segments stay cheap at high sample counts. */
    qsort(edges, count, sizeof(*edges), qw_raster_edge_order);
    for (y = bounds.top; y < bounds.bottom; ++y) {
        uint8_t *row = mask + (size_t)y * ctx->width;
        int sub, x;
        if (qw_raster_cancelled(ctx)) goto done;
        if (coverage != NULL) {
            memset(coverage, 0, (size_t)(bounds.right - bounds.left) * sizeof(*coverage));
        }
        for (sub = 0; sub < samples; ++sub) {
            double scan = y + (sub + 0.5) / samples;
            size_t n = 0u;
            int winding = 0;
            while (end < count && edges[end].y0 <= scan) ++end;
            for (i = active; i < end; ++i) {
                const RasterEdge *edge = &edges[i];
                size_t j;
                double at;
                if (edge->y1 <= scan) {
                    /* The displaced edge has already contributed this line. */
                    edges[i] = edges[active++];
                    continue;
                }
                at = edge->x0 + (scan - edge->y0) * (edge->x1 - edge->x0) /
                                     (edge->y1 - edge->y0);
                j = n++;
                while (j > 0u && crossings[j - 1u].x > at) {
                    crossings[j] = crossings[j - 1u];
                    --j;
                }
                crossings[j] = (RasterCrossing){at, edge->direction};
            }
            for (i = 0u; i + 1u < n; ++i) {
                double lo, hi;
                winding += crossings[i].direction;
                if (rule == QW_PDF_FILL_RULE_EVEN_ODD ? winding % 2 == 0
                                                     : winding == 0) continue;
                lo = fmax(bounds.left, crossings[i].x);
                hi = fmin(bounds.right, crossings[i + 1u].x);
                if (!(lo < hi)) continue;
                if (coverage == NULL) {
                    int last = (int)floor(hi - 0.5);
                    for (x = (int)ceil(lo - 0.5); x <= last; ++x) row[x] = 255u;
                } else {
                    for (x = (int)lo; x < hi; ++x) {
                        coverage[x - bounds.left] += fmin(hi, x + 1.0) - fmax(lo, x);
                    }
                }
            }
        }
        if (coverage != NULL) {
            for (x = bounds.left; x < bounds.right; ++x) {
                row[x] = qw_raster_channel(coverage[x - bounds.left] / samples);
            }
        }
    }
done:
    free(coverage);
    free(edges);
    free(crossings);
    return 1;
fail:
    free(edges);
    free(crossings);
    return 0;
}

static void qw_raster_text_clip_begin(RasterCtx *ctx) {
    if (ctx->text_clip != NULL) return;
    ctx->text_clip = (uint8_t *)calloc((size_t)ctx->width * ctx->height, 1u);
}

/* Use one non-zero mask for painting and clipping. Overlapping strokes add
 * winding while an oppositely wound counter remains open. */
static void qw_raster_text_mask(RasterCtx *ctx, const QwPdfRenderOp *op,
                                const double *rgb, int clip) {
    RasterBounds bounds;
    int x, y;
    if (ctx->path_count < 2u) return;
    if (ctx->glyph_mask == NULL) {
        ctx->glyph_mask = (uint8_t *)malloc((size_t)ctx->width * ctx->height);
        if (ctx->glyph_mask == NULL) return;
    }
    if (!qw_raster_mask_path(ctx, ctx->glyph_mask, QW_PDF_FILL_RULE_NONZERO,
                             &op->ctm, &bounds)) return;
    for (y = bounds.top; y < bounds.bottom; ++y) {
        if (qw_raster_cancelled(ctx)) break;
        for (x = bounds.left; x < bounds.right; ++x) {
            size_t at = (size_t)y * ctx->width + x;
            uint8_t coverage = ctx->glyph_mask[at];
            if (clip && ctx->text_clip != NULL && coverage > ctx->text_clip[at]) {
                ctx->text_clip[at] = coverage;
            }
            if (rgb != NULL && coverage != 0u) {
                qw_raster_blend(ctx, x, y, rgb, (int)(coverage * ctx->fill_alpha));
            }
        }
    }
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
    for (g = 0u; g < entry->glyph_count; ++g) {
        const QwPdfRenderGlyph *glyph =
            &list->glyphs[entry->glyph_offset + g];
        if (qw_raster_cancelled(ctx)) break;
        if (glyph->gid != 0u) {
            qw_raster_glyph_path(ctx, op, font, glyph, origin_x, size,
                                 paint_stroke);
            if (want_clip || paint_fill) {
                qw_raster_text_mask(ctx, op, paint_fill ? rgb : NULL, want_clip);
            }
            if (paint_stroke) {
                ctx->line_width = entry->stroke_width;
                memcpy(ctx->stroke, stroke_rgb, sizeof(stroke_rgb));
                qw_raster_stroke(ctx, op);
                ctx->line_width = saved_width;
            }
            qw_raster_reset_path(ctx);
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

void qw_raster_fill(RasterCtx *ctx, const QwPdfRenderOp *op,
                           int rule) {
    uint8_t *mask = (uint8_t *)calloc((size_t)ctx->width * (size_t)ctx->height,
                                      1u);
    int x;
    int y;
    if (mask == NULL) {
        return;
    }
    if (!qw_raster_mask_path(ctx, mask, rule, &op->ctm, NULL)) {
        free(mask);
        return;
    }
    for (y = 0; y < ctx->height; ++y) {
        if (qw_raster_cancelled(ctx)) break;
        for (x = 0; x < ctx->width; ++x) {
            if (mask[(size_t)y * (size_t)ctx->width + (size_t)x] != 0u) {
                qw_raster_blend(ctx, x, y, ctx->fill,
                                (int)(255.0 * ctx->fill_alpha));
            }
        }
    }
    free(mask);
}

void qw_raster_clip(RasterCtx *ctx, const QwPdfRenderOp *op, int rule) {
    uint8_t *mask = (uint8_t *)calloc((size_t)ctx->width * (size_t)ctx->height,
                                      1u);
    size_t i;
    if (mask == NULL) {
        return;
    }
    if (!qw_raster_mask_path(ctx, mask, rule, &op->ctm, NULL)) {
        free(mask);
        return;
    }
    if (ctx->clip == NULL) {
        ctx->clip = (uint8_t *)malloc((size_t)ctx->width * (size_t)ctx->height);
        if (ctx->clip == NULL) {
            free(mask);
            return;
        }
        memset(ctx->clip, 255, (size_t)ctx->width * (size_t)ctx->height);
    }
    for (i = 0u; i < (size_t)ctx->width * (size_t)ctx->height; ++i) {
        if (mask[i] == 0u && ctx->clip[i] != 0u) {
            ctx->clip[i] = 0u;
        }
    }
    free(mask);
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
    if (fabs(det) < 1e-9) {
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
            ++ctx->skipped;
            return;
        }
    }
    {
        double ex = ctx->scale * (op->ctm.a * op->data.image.x +
                                  op->ctm.c * op->data.image.y + op->ctm.e -
                                  ctx->x0);
        double ey = -ctx->scale * (op->ctm.b * op->data.image.x +
                                   op->ctm.d * op->data.image.y + op->ctm.f -
                                   ctx->y1);
        if (bilevel != NULL && ((ay == 0.0 && bx == 0.0) ||
                                (ax == 0.0 && by == 0.0))) {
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
                det = ax * by;
            }
            box_width = sample_width / fabs(ax + ay);
            box_height = sample_height / fabs(bx + by);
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
        left = (int)floor(min_x);
        right = (int)ceil(max_x);
        top = (int)floor(min_y);
        bottom = (int)ceil(max_y);
        if (left < 0) left = 0;
        if (top < 0) top = 0;
        if (right > ctx->width) right = ctx->width;
        if (bottom > ctx->height) bottom = ctx->height;
        /* Common scan: axis-aligned opaque JPEG with no compositing.
         * Use the same inverse transform and pixel centers as the general
         * path, but compute horizontal sample offsets only once. */
        if (decoded == 1 && ax > 0.0 && by < 0.0 && bx == 0.0 && ay == 0.0 &&
            ctx->fill_alpha == 1.0 && !ctx->clip && !ctx->mask &&
            !entry->mask && !entry->has_decode &&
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
                {
                    int coverage = (int)(255.0 * ctx->fill_alpha);
                    if (rgba_samples) {
                        coverage = coverage * (int)sample[3] / 255;
                    }
                    if (entry->mask != NULL && entry->mask_width > 0u &&
                        entry->mask_height > 0u) {
                        size_t mask_column = (size_t)(
                            s * (double)entry->mask_width);
                        size_t mask_row = (size_t)(
                            t * (double)entry->mask_height);
                        if (mask_column >= entry->mask_width) {
                            mask_column = entry->mask_width - 1u;
                        }
                        if (mask_row >= entry->mask_height) {
                            mask_row = entry->mask_height - 1u;
                        }
                        mask_row = entry->mask_height - 1u - mask_row;
                        coverage = coverage *
                                   (int)entry->mask[mask_row *
                                                        entry->mask_width +
                                                    mask_column] /
                                   255;
                    }
                    qw_raster_blend(ctx, x, y, rgb, coverage);
                }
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
