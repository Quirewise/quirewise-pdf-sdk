#ifndef QUIREWISE_PDF_VIEW_INTERNAL_H
#define QUIREWISE_PDF_VIEW_INTERNAL_H

/*
 * Private handle layout and helpers shared by the view translation units.
 * Not installed. The public ABI remains view/include/quirewise/pdf_view/
 * pdf_view.h; everything here is an implementation detail.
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
    QwPdfViewMetadata metadata; /* decoded once for the current snapshot */
};

/* Decodes the /Info metadata of the current snapshot into doc->metadata. */
void qw_pdf_view_metadata_load(QwPdfViewDoc *doc);

struct QwPdfViewScope {
    QwPdfViewDoc *doc;
    QwPdfObj *resources;
    const QwPdfViewScope *parent;
    size_t depth;
};

/* Helpers shared with pdf_view_annotations.c / pdf_view_oc.c. */
char *qw_pdf_view_strdup(const char *text);
QwPdfObj *qw_pdf_view_annotation_appearance(QwPdfDocument *document,
                                            QwPdfObj *annotation);
int qw_pdf_view_oc_off(QwPdfDocument *document, QwPdfObj *oc,
                       int *out_visible);
int qw_pdf_view_oc_off_for_purpose(QwPdfDocument *document, QwPdfObj *oc,
                                   QwPdfPurpose purpose, int *out_visible);

#endif /* QUIREWISE_PDF_VIEW_INTERNAL_H */
