#ifndef QW_PDF_GLYPH_MAP_H
#define QW_PDF_GLYPH_MAP_H

/* Mapping from a character code to a simple-font glyph id. Kept separate from
 * the view so the mapping table (CFF, Type 1 and TrueType paths) has one
 * owner; provider-internal, not installed API. */

#include <stdint.h>

#include "quirewise/pdf/internal/pdf_internal.h"
#include "quirewise/pdf_view/pdf_view.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_VIEW_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_VIEW_LOCAL
#endif

QW_PDF_VIEW_LOCAL void qw_pdf_view_simple_gid(
    QwPdfDocument *document, QwPdfObj *font,
    const QwPdfViewFontProgram *program, uint32_t code, uint32_t *out_gid);

#endif /* QW_PDF_GLYPH_MAP_H */
