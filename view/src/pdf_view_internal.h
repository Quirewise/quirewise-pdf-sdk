#ifndef QUIREWISE_PDF_VIEW_INTERNAL_H
#define QUIREWISE_PDF_VIEW_INTERNAL_H

/*
 * Private handle layout shared by the view translation units.  Not installed.
 */

#include <stdatomic.h>

#include "quirewise/pdf/internal/pdf_internal.h"
#include "quirewise/pdf_view/pdf_view.h"

struct QwPdfViewFontProgramCache;

struct QwPdfViewDoc {
    QwArena *arena;
    uint8_t *bytes;
    size_t size;
    QwPdfDocument *document;
    QwPdfViewLockState lock;
    QwError error;
    QwLimits limits;
    int repair_level;
    size_t repair_count;
    struct QwPdfViewFontProgramCache *font_programs;
    atomic_int refcount;
    atomic_size_t allocated; /* bytes outstanding in caller-owned snapshots */
};

#endif /* QUIREWISE_PDF_VIEW_INTERNAL_H */
