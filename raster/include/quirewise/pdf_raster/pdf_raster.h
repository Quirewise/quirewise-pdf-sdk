/*
 * RGBA8 page rasterizer for Quirewise PDF display lists.
 *
 * v1 covers paths (fills, non-zero/even-odd), rectangular clipping and axial
 * gradients. Text, images and mesh shadings are counted as skipped for now;
 * their ops stay in the display list for higher-level consumers.
 */

#ifndef QUIREWISE_PDF_RASTER_PDF_RASTER_H
#define QUIREWISE_PDF_RASTER_PDF_RASTER_H

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/types/api.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_PDF_RASTER_ABI_VERSION 3u

typedef struct QwPdfRasterOptions {
    size_t struct_size;     /* sizeof(QwPdfRasterOptions) */
    double scale;           /* device pixels per PDF point (default 1) */
    double origin_x;        /* page point mapped to device (0, 0) */
    double origin_y;
    uint32_t background;    /* 0xAABBGGRR, default 0xFFFFFFFF (white) */
    size_t max_pixels;      /* budget; 0 = 4096x4096 default */
    /* Optional page-space viewport (PDF user space). When set, the image covers
     * exactly this rectangle instead of the page CropBox. */
    int has_viewport;
    double viewport_x0;
    double viewport_y0;
    double viewport_x1;
    double viewport_y1;
    /* When the pixel budget cannot cover the extent: 0 reports
     * ERR_RESOURCE_LIMIT, 1 renders the top part and marks the image
     * truncated. */
    int allow_truncated;
} QwPdfRasterOptions;

typedef struct QwPdfRasterImage {
    size_t struct_size;     /* sizeof(QwPdfRasterImage) */
    uint8_t *pixels;        /* malloc-owned, RGBA byte order, top-down */
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;
    int truncated;          /* 1 when the budget clipped the extent */
} QwPdfRasterImage;

/* Fills options with the defaults above. */
QW_API QwStatus qw_pdf_raster_options_init(QwPdfRasterOptions *options);

/*
 * Rasterizes page `index` into an RGBA8 image. The page MediaBox (with rotation
 * applied) defines the extent, scaled by options->scale. Locked documents report
 * ERR_SECURITY. Release with qw_pdf_raster_image_free().
 */
/*
 * Renders a thumbnail that fits within max_width x max_height device pixels.
 * The page is never upscaled beyond options->scale (default 1). Values below 1
 * are rejected. Release with qw_pdf_raster_image_free().
 */
QW_API QwStatus qw_pdf_raster_thumbnail(const struct QwPdfViewDoc *doc,
                                        size_t index, uint32_t max_width,
                                        uint32_t max_height,
                                        const QwPdfRasterOptions *options,
                                        QwPdfRasterImage *out_image);

QW_API QwStatus qw_pdf_raster_page(const struct QwPdfViewDoc *doc, size_t index,
                                   const QwPdfRasterOptions *options,
                                   QwPdfRasterImage *out_image);

QW_API void qw_pdf_raster_image_free(QwPdfRasterImage *image);

QW_API uint32_t qw_pdf_raster_abi_version(void);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RASTER_PDF_RASTER_H */
