#ifndef QUIREWISE_PDF_RENDER_PDF_RENDER_GRAPHICS_H
#define QUIREWISE_PDF_RENDER_PDF_RENDER_GRAPHICS_H

/*
 * Quirewise::PdfRender - optional output of independent Graphics display lists.
 *
 * This header is installed and its functions are exported only when the
 * component is built with QUIREWISE_PDF_SDK_USE_GRAPHICS=ON. The conversion is
 * the same producer-side adapter document/painter consumers use: no PDF, view
 * or font pointer crosses into the QgrDisplayList; unsupported PDF operations
 * fail closed with QW_STATUS_ERR_UNSUPPORTED and no partial list.
 */

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_render/pdf_render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ABI of the declarations below; independent from the core render ABI. */
#define QUIREWISE_PDF_RENDER_GRAPHICS_ABI_VERSION 1u

/*
 * Translates an already interpreted PDF display list into a finished
 * QgrDisplayList. Display-list version checks, gradient/mesh resources,
 * images, soft-mask and transparency-group scope markers follow the adapter
 * contract. `borrow_images == 0` deep-copies every distinct PDF image entry
 * into Graphics resources owned by the returned list. `borrow_images != 0`
 * borrows the PDF list's immutable image data/mask/media-type pointers: the
 * returned list must be destroyed before the PDF display list is freed.
 * Gradient stops and mesh arrays are copied by value in both modes.
 * Clipping layout text can span multiple QgrGlyphRun commands. Consumers
 * must honor QGR_GLYPH_RUN_FLAG_DEFER_CLIP to combine the glyph interiors
 * before intersecting with the current clip. Unsupported clipping runs
 * (including an empty run without a representable outline) reject the list.
 * Returns QW_STATUS_OK with a finished list owned by the caller (release with
 * qgr_display_list_destroy), QW_STATUS_ERR_UNSUPPORTED for unsupported PDF
 * operations or unbalanced state (never a partial list),
 * QW_STATUS_ERR_OUT_OF_MEMORY on allocation failure, or
 * QW_STATUS_ERR_INVALID_ARGUMENT for a NULL list/out pointer (with *out
 * cleared when out is non-NULL). No pixels are touched.
 */
QW_API QwStatus qw_pdf_display_list_to_graphics(
    const QwPdfDisplayList *list, int borrow_images,
    QgrDisplayList **out_graphics);

/* Optional synchronous conversion hooks. Lookup returns an immutable,
 * normalized outline valid until the next callback. NULL is a miss. For a
 * decoded empty outline, store receives NULL and zero, and lookup returns a
 * non-NULL pointer with count zero. Store must copy any segments it retains.
 * Cache keys include the
 * program fingerprint (including kind and units), byte length and glyph id.
 * A cache hit bypasses font outline decoding. No hook is retained.
 * Missing and unknown counts describe layout records without a placement,
 * never successful draws. Discard these counts if replay fails. */
typedef struct QwPdfGraphicsOutlineCache {
    size_t struct_size;
    void *user;
    const QgrGlyphSegment *(*lookup)(void *user, uint64_t font, size_t bytes,
                                     uint32_t gid, size_t *count);
    void (*store)(void *user, uint64_t font, size_t bytes, uint32_t gid,
                  const QgrGlyphSegment *segments, size_t count);
} QwPdfGraphicsOutlineCache;

typedef struct QwPdfGraphicsUnresolved {
    size_t unmapped, no_glyph, unknown, ops_with_missing;
} QwPdfGraphicsUnresolved;

/* As above, with optional cache and unresolved record counts. */
QW_API QwStatus qw_pdf_display_list_to_graphics_ex(
    const QwPdfDisplayList *list, int borrow_images,
    const QwPdfGraphicsOutlineCache *cache, QwPdfGraphicsUnresolved *unresolved,
    QgrDisplayList **out_graphics);

/*
 * Interprets page `index` with `purpose` semantics (the same filtering as
 * qw_pdf_render_page_for_purpose) and converts the result into a finished
 * QgrDisplayList. The intermediate PDF display list is freed before return,
 * so images are always deep-copied (no borrowing). `out_diagnostics` may be
 * NULL and is filled by the page interpretation as in the core API.
 * Returns QW_STATUS_OK with a caller-owned Graphics list, the render error
 * (invalid argument, security, cancellation, resource limit, OOM) from page
 * interpretation, QW_STATUS_ERR_UNSUPPORTED when the page uses operations
 * outside the Graphics subset (including unsupported PDF ops that the render
 * itself accepted), or QW_STATUS_ERR_OUT_OF_MEMORY when conversion runs out
 * of memory. On any failure *out_graphics is NULL and no partial list is
 * returned; NULL out_graphics or doc returns QW_STATUS_ERR_INVALID_ARGUMENT.
 */
QW_API QwStatus qw_pdf_render_page_to_graphics(
    QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    QgrDisplayList **out_graphics, QwPdfRenderDiagnostics *out_diagnostics);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RENDER_PDF_RENDER_GRAPHICS_H */
