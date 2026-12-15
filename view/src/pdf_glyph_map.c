/* Simple-font glyph-id mapping: CFF via AGL names, embedded Type 1 via its
 * charstring names, and TrueType/OpenType via cmap. The Type 1 branch is
 * compiled only when the pinned PDF library advertises QW_PDF_TYPE1_GLYPHS,
 * so a consumer pinned to an older PDF build still links. */

#include <string.h>

#include "pdf_glyph_map.h"

void qw_pdf_view_simple_gid(QwPdfDocument *document, QwPdfObj *font,
                            const QwPdfViewFontProgram *program, uint32_t code,
                            uint32_t *out_gid) {
    uint32_t gid = 0u;

    if (program->is_cff) {
        char name[64];
        if (qw_pdf_font_code_glyph_name(document, font, code, name,
                                        sizeof(name)) == QW_STATUS_OK) {
            qw_pdf_cff_gid_for_name(program->data, program->size, name, &gid);
        }
    }
#if defined(QW_PDF_TYPE1_GLYPHS)
    else if (qw_pdf_type1_probe(program->data, program->size)) {
        /* Type 1 has no cmap: the charstring index is reached through the
         * glyph name, exactly like the CFF path above. */
        char name[64];
        if (qw_pdf_font_code_glyph_name(document, font, code, name,
                                        sizeof(name)) == QW_STATUS_OK) {
            qw_pdf_type1_gid_for_name(program->data, program->size, name,
                                      &gid);
        }
    }
#endif
    else {
        uint32_t unicode = code;
        if (qw_pdf_font_code_unicode(document, font, code, &unicode) !=
            QW_STATUS_OK) {
            unicode = code;
        }
        gid = qw_pdf_glyph_gid_for_code(program->data, program->size, unicode);
        if (gid == 0u && unicode != code) {
            gid = qw_pdf_glyph_gid_for_code(program->data, program->size, code);
        }
    }
    *out_gid = gid;
}
