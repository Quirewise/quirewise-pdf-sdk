/*
 * Adapter: SDK path coverage through standalone Quirewise::Raster.
 * Built only with QUIREWISE_PDF_SDK_USE_RASTER=ON (default OFF retains
 * pdf_scan.c). SDK path transform and cancellation polling stay SDK-owned;
 * the analytic coverage core lives in Raster.
 */
#include "pdf_raster_private.h"

#include <stdlib.h>
#include <string.h>

#include "quirewise/raster/raster.h"

static int rasterlib_cancel(void *user_data) {
    return qw_raster_cancelled((RasterCtx *)user_data);
}

QW_PDF_RASTER_LOCAL int qw_raster_mask_path(
    RasterCtx *ctx, uint8_t *mask, int rule, const QwPdfRenderMatrix *m,
    RasterBounds *bounds) {
    QwrCoveragePoint *points;
    QwrCoverageBounds converted;
    size_t i;
    int result;
    if (ctx == NULL || bounds == NULL) {
        return 0;
    }
    memset(bounds, 0, sizeof(*bounds));
    if (ctx->path_count < 2u) {
        return 1;
    }
    if (mask == NULL || m == NULL ||
        ctx->path_count > SIZE_MAX / sizeof(*points)) {
        return 0;
    }
    points = (QwrCoveragePoint *)malloc(ctx->path_count * sizeof(*points));
    if (points == NULL) {
        return 0;
    }
    for (i = 0u; i < ctx->path_count; i++) {
        points[i].move = ctx->path[i].move;
        qw_raster_point(ctx, m, ctx->path[i].x, ctx->path[i].y,
                        &points[i].x, &points[i].y);
    }
    result = qwr_path_coverage_cancellable(
        points, ctx->path_count, ctx->width, ctx->height, rule, mask,
        &converted, rasterlib_cancel, ctx);
    free(points);
    if (result) {
        bounds->left = converted.left;
        bounds->top = converted.top;
        bounds->right = converted.right;
        bounds->bottom = converted.bottom;
    }
    return result;
}
