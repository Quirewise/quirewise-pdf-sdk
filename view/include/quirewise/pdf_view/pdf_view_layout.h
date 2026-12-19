#ifndef QUIREWISE_PDF_VIEW_PDF_VIEW_LAYOUT_H
#define QUIREWISE_PDF_VIEW_PDF_VIEW_LAYOUT_H

/*
 * Quirewise::PdfView - page text layout access for the display list.
 *
 * This additive transfer header exposes the unified page layout (the page
 * layout producer refined by the complex-text layer) and its built-in font
 * resolver to the render and raster components of this SDK. It is not part
 * of the reader interaction contract (pdf_view.h / pdf_view_semantic.h);
 * later integration may absorb or replace it when the public view headers
 * are finalized.
 *
 * Ownership and lifetime
 * - The layout handle owns a scratch arena with mapping handles, the layout
 *   snapshot and the built-in font resolver. It is independent of the view
 *   handle except that it uses the view's document and arena during creation;
 *   the caller must keep the view handle alive until
 *   qw_pdf_view_page_layout() returns. Release the layout with
 *   qw_pdf_view_layout_free() before closing the view handle.
 * - The layout snapshot and every glyph result are borrowed and valid until the
 *   layout is freed.
 * - A page without text still succeeds: the snapshot is NULL and
 *   qw_pdf_view_layout_glyph() reports an invalid glyph.
 * - Vertical or multi-source pages return the unrefined base layout (their
 *   writing mode, direction and selection quads are preserved); the complex
 *   text layer is only applied to the horizontal one-to-one subset. Callers
 *   that need the fallback warning use the PDF page-layout extraction entry
 *   with a report directly.
 * - Font selection follows the handle's document-level font options. The
 *   default policy keeps system fonts off and uses only embedded programs and
 *   built-in assets (offline deterministic behaviour). Explicit user/system
 *   directories are used only when configured.
 */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/core/core.h"
#include "quirewise/pdf/pdf_font_render.h"
#include "quirewise/pdf/pdf_layout.h"
#include "quirewise/pdf_view/pdf_view.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_PDF_VIEW_LAYOUT_ABI_VERSION 2u

/* Opaque layout + font resolver for one page. */
typedef struct QwPdfViewLayout QwPdfViewLayout;

/*
 * Extracts the unified layout of page `page_index`. Returns QW_STATUS_OK with
 * *out_layout set (even when the page has no text), or the first stable error
 * token with *out_layout NULL. Locked documents report ERR_SECURITY.
 */
QW_API QwStatus qw_pdf_view_page_layout(const QwPdfViewDoc *doc,
                                        size_t page_index,
                                        QwPdfViewLayout **out_layout,
                                        QwError *error);

/* Releases a layout. NULL is accepted. */
QW_API void qw_pdf_view_layout_free(QwPdfViewLayout *layout);

/* Borrowed layout snapshot; NULL when the page has no text. */
QW_API const QwPdfLayoutSnapshot *qw_pdf_view_layout_snapshot(
    const QwPdfViewLayout *layout);

/*
 * Resolves layout glyph `glyph_id` through the font selection/fallback engine
 * under the handle's font policy.
 * `out_glyph` must be non-NULL with struct_size 0 or sizeof(*out_glyph).
 * Reports the first stable error token for invalid arguments.
 */
QW_API int qw_pdf_view_layout_glyph(QwPdfViewLayout *layout,
                                    uint32_t glyph_id,
                                    QwPdfFontDrawGlyph *out_glyph,
                                    QwError *error);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_VIEW_PDF_VIEW_LAYOUT_H */
