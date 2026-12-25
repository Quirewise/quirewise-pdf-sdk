#ifndef QUIREWISE_PDF_RASTER_PDF_RASTER_GRAPHICS_H
#define QUIREWISE_PDF_RASTER_PDF_RASTER_GRAPHICS_H

/*
 * Standalone Raster consumer for a finished Quirewise::Graphics display list.
 * Available only when the Raster SDK was built with
 * QUIREWISE_PDF_SDK_USE_GRAPHICS=ON. The caller supplies the device target;
 * the Graphics list has no PDF page/view dependency or page metadata.
 *
 * Coordinates in the list are interpreted as:
 *   device_x = (graphics_x - origin_x) * scale
 *   device_y = (origin_y - graphics_y) * scale
 * The output is top-down premultiplied RGBA8 (matching Raster's internal
 * compositing buffer; the caller background controls whether alpha is 255).
 * Supported commands are the same as the PDF
 * Graphics consumer: save/restore, transform snapshots, solid fill/stroke,
 * paths/clips, images, axial/radial gradients, Gouraud meshes, soft masks and
 * isolated/knockout groups. Text/pattern commands and unsupported states
 * return QW_STATUS_ERR_UNSUPPORTED. A failed/preflight-rejected call leaves
 * *out_image zeroed and never returns partial pixels. The list/resources may
 * be destroyed as soon as the call returns. This function allocates only
 * through this call; use qw_pdf_raster_image_free() on success.
 */

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/render/render.h"

#ifdef __cplusplus
extern "C" {
#endif

struct QgrDisplayList;

typedef struct QwPdfRasterGraphicsTarget {
    size_t struct_size;      /* sizeof(QwPdfRasterGraphicsTarget) */
    int width;               /* output device pixels > 0 */
    int height;
    double scale;            /* finite device pixels per Graphics unit > 0 */
    double origin_x;         /* Graphics x mapped to device x = 0 */
    double origin_y;         /* Graphics y mapped to device y = 0 (top-down) */
    uint32_t background;     /* 0xAABBGGRR; 0xFFFFFFFF white */
    size_t max_pixels;       /* budget; 0 = 4096*4096 */
} QwPdfRasterGraphicsTarget;

QW_API void qw_pdf_raster_graphics_target_init(
    QwPdfRasterGraphicsTarget *target);

QW_API QwStatus qw_pdf_raster_graphics_display(
    const struct QgrDisplayList *graphics,
    const QwPdfRasterGraphicsTarget *target,
    QwPdfRasterImage *out_image);

/*
 * Raster's generic Render backend. The returned object is static storage and
 * remains valid for the process lifetime. Register it explicitly with
 * qwrender_backend_register(); Render then owns the command walk (deferred
 * clipping, soft-mask recursion and scope checks) and Raster executes only
 * the pixel primitives. The backend is available in Graphics-ON builds,
 * has no PDF pointer in its public contract and exposes a new pixel buffer
 * through QwRenderFrame. The returned base belongs to a QwRenderGlyphBackend.
 * It supports resolved outlines with QGR_TEXT_FILL and nonzero winding.
 * Other text modes return ERR_UNSUPPORTED. This does not enable PDF font
 * resolution, hinting or text clipping in the Graphics adapter.
 * Unregistering it makes qwrender_graphics() return
 * ERR_BACKEND_UNAVAILABLE without a stale frame. Direct
 * qw_pdf_raster_graphics_display() remains the compatibility/reference entry.
 */
QW_API const QwRenderBackend *qw_pdf_raster_graphics_backend(void);

/*
 * Observations of the optional PDF-page Graphics route (the production
 * qw_pdf_raster_page* path that first tries a frozen Graphics list and falls
 * back to the legacy PDF executor on an unsupported page). Counters are
 * per-thread and start zero. attempts counts eligible page attempts;
 * accepted counts pages fully handled through the Graphics route with no
 * fallback; fallbacks counts rejected pages that were then rendered whole by
 * the legacy CPU executor. commands/images/borrowed_images describe accepted
 * Graphics pages only; a rejected attempt adds nothing there. enabled is 1
 * while the route is enabled (the default).
 *
 * qw_pdf_raster_graphics_stats_get requires out->struct_size to equal
 * sizeof(QwPdfRasterGraphicsStats); it changes no counters. reset_stats
 * clears counters but keeps the enabled state. These functions do not alter
 * pixels or the direct qw_pdf_raster_graphics_display()/generic Render path.
 * Text and pattern pages are currently rejected at Graphics conversion:
 * callers can observe attempts==1, accepted==0, fallbacks==1 and a complete
 * page image from the legacy route rather than a partial Graphics frame.
 */
typedef struct QwPdfRasterGraphicsStats {
    size_t struct_size;
    uint64_t attempts;
    uint64_t accepted;
    uint64_t fallbacks;
    size_t commands;
    size_t images;
    size_t borrowed_images;
    int enabled;
} QwPdfRasterGraphicsStats;

QW_API QwStatus qw_pdf_raster_graphics_stats_get(
    QwPdfRasterGraphicsStats *out);
QW_API void qw_pdf_raster_graphics_reset_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RASTER_PDF_RASTER_GRAPHICS_H */
