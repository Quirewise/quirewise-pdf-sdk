#ifndef QW_VIEW_PRIVATE_H
#define QW_VIEW_PRIVATE_H

#include "quirewise/pdf_view/pdf_view.h"

#include "quirewise/pdf/internal/pdf_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>


#define QW_PDF_VIEW_ARENA_BLOCK (64u * 1024u)

/*
 * One decoded font program per embedded stream.
 *
 * The arena never rewinds, and the renderer asks for a font program once per
 * text run, so copying the decoded stream into the arena on every request grew
 * a document by about the size of its fonts on every page render. Memoise the
 * copy for the lifetime of the arena instead: one entry per program stream,
 * keyed by the stream object, released with the arena (the nodes themselves
 * are malloc-owned because the arena cannot free individually).
 */
struct QwPdfViewFontProgramCache {
    QwPdfObj *stream;
    uint8_t *data;
    size_t size;
    int is_cff;
    uint32_t units_per_em;
    struct QwPdfViewFontProgramCache *next;
};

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

struct QwPdfViewScope {
    QwPdfViewDoc *doc;
    QwPdfObj *resources;
    const QwPdfViewScope *parent;
    size_t depth;
};

/* Internal entry points shared by the view implementation only. */
#if defined(__GNUC__) && !defined(_WIN32)
#define QW_VIEW_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_VIEW_LOCAL
#endif
QW_VIEW_LOCAL int qw_pdf_view_budget_ok(const QwPdfViewDoc *doc, size_t extra);
QW_VIEW_LOCAL void qw_pdf_view_budget_charge(QwPdfViewDoc *doc, size_t bytes);
QW_VIEW_LOCAL void qw_pdf_view_budget_release(QwPdfViewDoc *doc, size_t bytes);
QW_VIEW_LOCAL char *qw_pdf_view_strdup(const char *text);
QW_VIEW_LOCAL void qw_pdf_icc_convert_rgb(uint8_t *samples, size_t count,
                                   const uint8_t *profile, size_t size);
QW_VIEW_LOCAL void qw_pdf_lab_to_rgb(double L, double a, double b,
                              const double white[3], uint8_t out[3]);
QW_VIEW_LOCAL int qw_pdf_icc_convert_cmyk(uint8_t *cmyk, size_t count,
                                   const uint8_t *profile, size_t size);
QW_VIEW_LOCAL int qw_pdf_icc_convert_gray(uint8_t *gray, size_t count,
                                   const uint8_t *profile, size_t size);
QW_VIEW_LOCAL void qw_pdf_calrgb_convert(uint8_t *samples, size_t count,
                                  QwPdfDocument *document, QwPdfObj *dict);
QW_VIEW_LOCAL void qw_pdf_calgray_convert(const uint8_t *gray, uint8_t *rgb,
                                   size_t count,
                                   QwPdfDocument *document, QwPdfObj *dict);
QW_VIEW_LOCAL int qw_pdf_icc_convert_rgb_mab(uint8_t *rgb, size_t count,
                                      const uint8_t *profile, size_t size);
QW_VIEW_LOCAL QwStatus qw_pdf_view_scope_alloc(QwPdfViewDoc *doc,
                                        const QwPdfViewScope *parent,
                                        QwPdfObj *resources,
                                        QwPdfViewScope **out_scope);
QW_VIEW_LOCAL QwPdfObj *qw_pdf_view_scope_dict(QwPdfDocument *document,
                                        const QwPdfPage *page,
                                        const QwPdfViewScope *scope);
QW_VIEW_LOCAL QwPdfObj *qw_pdf_view_annotation_appearance(QwPdfDocument *document,
                                                   QwPdfObj *annotation);
QW_VIEW_LOCAL int qw_pdf_view_oc_off(QwPdfDocument *document, QwPdfObj *oc,
                              int *out_visible);

#endif
