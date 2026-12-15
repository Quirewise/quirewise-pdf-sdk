/*
 * Diagnostic coverage query for the RGBA8 page rasterizer.
 *
 * Kept apart from pdf_raster.c (a historical over-limit file) so the coverage
 * contract can grow without increasing that file.
 */

#include "quirewise/pdf_raster/pdf_raster.h"

uint32_t qw_pdf_raster_diagnostic_coverage(void) {
    return QW_PDF_RASTER_DIAG_OPERATIONS |
           QW_PDF_RASTER_DIAG_IMAGE_DECODE |
           QW_PDF_RASTER_DIAG_TRUNCATION |
           QW_PDF_RASTER_DIAG_COMPLETE_ACCOUNTING;
}
