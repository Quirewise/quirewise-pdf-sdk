#ifndef QUIREWISE_PDF_RASTER_INTERNAL_H
#define QUIREWISE_PDF_RASTER_INTERNAL_H

/*
 * Private entry point shared by pdf_raster.c and pdf_raster_entry.c.
 * Not installed; the public ABI is pdf_raster.h.
 */

#include "quirewise/pdf_raster/pdf_raster.h"

#include <stddef.h>

#define QW_RASTER_DEFAULT_PIXELS ((size_t)4096u * 4096u)

QwStatus qw_pdf_raster_page_impl(const QwPdfViewDoc *doc, size_t index,
                                 int legacy_purpose, QwPdfPurpose purpose,
                                 const QwPdfRasterOptions *options,
                                 QwPdfRasterImage *out_image,
                                 QwPdfRasterDiagnostics *out_diag);

#endif /* QUIREWISE_PDF_RASTER_INTERNAL_H */
