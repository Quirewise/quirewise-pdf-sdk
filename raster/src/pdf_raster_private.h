#ifndef QW_PDF_RASTER_PRIVATE_H
#define QW_PDF_RASTER_PRIVATE_H

/* Rasteriser state and the text-glyph helpers shared by the raster units.
 * Provider-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf/internal/pdf_internal.h"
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
} RasterCtx;

QW_PDF_RASTER_LOCAL int qw_raster_push(RasterCtx *ctx, double x, double y);
QW_PDF_RASTER_LOCAL void qw_raster_glyph_path(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin_x, double size,
    int paint_stroke);

#endif /* QW_PDF_RASTER_PRIVATE_H */
