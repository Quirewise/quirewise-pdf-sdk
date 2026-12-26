#ifndef QUIREWISE_PDF_RENDER_GRAPHICS_ADAPTER_H
#define QUIREWISE_PDF_RENDER_GRAPHICS_ADAPTER_H

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_render/pdf_render_graphics.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Internal single-source PDF display-list -> independent Graphics list
 * adapter shared by the optional Raster Graphics route and the Render bridge
 * test. Not a public SDK header.
 *
 * borrow_images==0 deep-copies each distinct PDF image entry into Graphics
 * (independent ownership, useful for bridge/ownership tests).
 * borrow_images!=0 borrows the PDF display list's immutable image storage;
 * the returned Graphics list must be destroyed before the PDF list is freed.
 *
 * Returns OK with *out_graphics owned by the caller, or an error with
 * *out_graphics set to NULL. Unsupported ops/state fail closed. Conversion
 * never writes pixels and does not retain PDF ops/ramps/meshes; gradient stop
 * and mesh arrays are copied into Graphics resources, images follow the
 * policy above.
 */
QwStatus qw_pdf_graphics_adapter_build(const QwPdfDisplayList *pdf,
                                       int borrow_images,
                                       const QwPdfGraphicsOutlineCache *cache,
                                       QwPdfGraphicsUnresolved *unresolved,
                                       QgrDisplayList **out_graphics);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RENDER_GRAPHICS_ADAPTER_H */
