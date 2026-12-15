#ifndef QW_PDF_RASTER_PRIVATE_H
#define QW_PDF_RASTER_PRIVATE_H

/* Rasteriser state and the text-glyph helpers shared by the raster units.
 * Provider-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf/pdf.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RASTER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RASTER_LOCAL
#endif

#define QW_RASTER_MAX_SAVE 16
#define QW_RASTER_DEFAULT_PIXELS ((size_t)4096u * 4096u)

typedef struct RasterPoint {
    double x;
    double y;
    int move;
} RasterPoint;

typedef struct RasterMask {
    uint8_t *bytes;
    int references;
} RasterMask;

typedef struct RasterState {
    double fill[3];
    double stroke[3];
    double line_width;
    uint8_t *clip;
    int has_clip;
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    RasterMask *mask;
} RasterState;

typedef struct RasterCtx {
    int width;
    int height;
    uint8_t *pixels;
    double scale;
    double x0; /* crop box left */
    double y1; /* crop box top */
    double fill[3];
    double stroke[3];
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    double line_width;
    uint8_t *clip;
    RasterPoint *path;
    size_t path_count;
    size_t path_capacity;
    size_t subpath_start;
    int has_subpath;
    RasterState saves[QW_RASTER_MAX_SAVE];
    size_t save_depth;
    size_t applied;
    size_t skipped;
    const QwPdfViewDoc *doc;
    size_t page_index;
    RasterMask *mask;
    uint8_t *glyph_mask;
    uint8_t *text_clip;
    uint8_t *group_parent[8];
    uint8_t *group_buffers[8];
    uint8_t *group_backdrops[8];
    int group_knockout[8];
    double group_alpha[8];
    int group_blend[8];
    int group_isolated[8];
    size_t group_depth;
    int cancelled;
} RasterCtx;

QW_PDF_RASTER_LOCAL int qw_raster_cancelled(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL int qw_raster_push(RasterCtx *ctx, double x, double y);
QW_PDF_RASTER_LOCAL void qw_raster_glyph_path(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin_x, double size,
    int paint_stroke);

/* Colour and blend helpers shared by the path, paint and group units. */
QW_PDF_RASTER_LOCAL uint8_t qw_raster_channel(double value);
QW_PDF_RASTER_LOCAL void qw_raster_blend_mode(int mode,
                                              const double backdrop[3],
                                              const double source[3],
                                              double out[3]);
QW_PDF_RASTER_LOCAL void qw_raster_blend(RasterCtx *ctx, int x, int y,
                                         const double rgb[3], int coverage);

/* Path, text and image operators invoked by the raster executor. */
QW_PDF_RASTER_LOCAL void qw_raster_reset_path(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_point(const RasterCtx *ctx,
                                         const QwPdfRenderMatrix *m,
                                         double x, double y, double *out_x,
                                         double *out_y);
QW_PDF_RASTER_LOCAL void qw_raster_flatten_curve(
    RasterCtx *ctx, const QwPdfRenderMatrix *m, double x0, double y0,
    double x1, double y1, double x2, double y2, double x3, double y3,
    int depth);
QW_PDF_RASTER_LOCAL void qw_raster_text(RasterCtx *ctx,
                                        const QwPdfRenderOp *op,
                                        const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_fill(RasterCtx *ctx,
                                        const QwPdfRenderOp *op, int rule);
QW_PDF_RASTER_LOCAL void qw_raster_clip(RasterCtx *ctx,
                                        const QwPdfRenderOp *op, int rule);
QW_PDF_RASTER_LOCAL void qw_raster_image(RasterCtx *ctx,
                                         const QwPdfRenderOp *op,
                                         const QwPdfDisplayList *list);

/* Shading and stroke painters invoked by the raster executor and text unit. */
QW_PDF_RASTER_LOCAL void qw_raster_axial(RasterCtx *ctx,
                                         const QwPdfRenderOp *op,
                                         const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_radial(RasterCtx *ctx,
                                          const QwPdfRenderOp *op,
                                          const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_mesh(RasterCtx *ctx,
                                        const QwPdfRenderOp *op,
                                        const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_stroke(RasterCtx *ctx,
                                          const QwPdfRenderOp *op);

#endif /* QW_PDF_RASTER_PRIVATE_H */
