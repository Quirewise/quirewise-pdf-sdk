#ifndef QUIREWISE_PDF_VIEW_INTERNAL_H
#define QUIREWISE_PDF_VIEW_INTERNAL_H

/*
 * Private handle layout and cross-unit helpers shared by the view translation
 * units. Not installed API; the public contract lives in
 * quirewise/pdf_view/pdf_view.h.
 *
 * The glyph mapping header is included first so the internal units read the
 * PDF object model through the same module boundary as the public mapping
 * helper, and so the only private PDF include in this component stays in that
 * header.
 */

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "pdf_glyph_map.h"

/* The arena block size used for every open/unlock path in the view. */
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
    uint64_t serial;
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
    QwPdfViewReleaseWatch *release_watches;
    atomic_size_t allocated; /* bytes outstanding in caller-owned snapshots */
    QwPdfViewMetadata metadata; /* decoded once for the current snapshot */
    /* Document-level font policy (owned copies of the configured directories). */
    uint32_t font_flags;
    char **font_user_dirs;
    size_t font_user_dir_count;
    char **font_system_dirs;
    size_t font_system_dir_count;
};

/* A resource chain entry; page, form and annotation scopes share this layout. */
struct QwPdfViewScope {
    QwPdfViewDoc *doc;
    QwPdfObj *resources;
    const QwPdfViewScope *parent;
    size_t depth;
};

/* Handle lifecycle and budget helpers shared by the snapshot producers. */
QW_PDF_VIEW_LOCAL int qw_pdf_view_budget_ok(const QwPdfViewDoc *doc,
                                            size_t extra);
QW_PDF_VIEW_LOCAL void qw_pdf_view_budget_charge(QwPdfViewDoc *doc,
                                                 size_t bytes);
QW_PDF_VIEW_LOCAL void qw_pdf_view_budget_release(QwPdfViewDoc *doc,
                                                  size_t bytes);
QW_PDF_VIEW_LOCAL char *qw_pdf_view_strdup(const char *text);
QW_PDF_VIEW_LOCAL void qw_pdf_view_font_config_clear(QwPdfViewDoc *doc);

/* Resource scope helpers shared by the content, image and drawing units. */
QW_PDF_VIEW_LOCAL QwStatus qw_pdf_view_scope_alloc(
    QwPdfViewDoc *doc, const QwPdfViewScope *parent, QwPdfObj *resources,
    QwPdfViewScope **out_scope);
QW_PDF_VIEW_LOCAL QwPdfObj *qw_pdf_view_scope_dict(
    QwPdfDocument *document, const QwPdfPage *page,
    const QwPdfViewScope *scope);

/* Optional-content defaults shared by the form, annotation and image units. */
QW_PDF_VIEW_LOCAL int qw_pdf_view_oc_off(QwPdfDocument *document,
                                         QwPdfObj *oc, int *out_visible);
QW_PDF_VIEW_LOCAL int qw_pdf_view_oc_off_for_purpose(
    QwPdfDocument *document, QwPdfObj *oc, QwPdfPurpose purpose,
    int *out_visible);

/* Snapshot helpers owned by the view handle units. */
void qw_pdf_view_metadata_load(QwPdfViewDoc *doc);
QwPdfObj *qw_pdf_view_annotation_appearance(QwPdfDocument *document,
                                            QwPdfObj *annotation);

/*
 * Colour conversion outputs consumed while decoding image samples. The
 * conversion tables stay internal to the colour unit; these entry points are
 * the only cross-unit calls.
 */
QW_PDF_VIEW_LOCAL void qw_pdf_lab_to_rgb(double L, double a, double b,
                                         const double white[3],
                                         uint8_t out[3]);
QW_PDF_VIEW_LOCAL void qw_pdf_icc_convert_rgb(uint8_t *samples, size_t count,
                                              const uint8_t *profile,
                                              size_t size);
QW_PDF_VIEW_LOCAL int qw_pdf_icc_convert_cmyk(uint8_t *cmyk, size_t count,
                                              const uint8_t *profile,
                                              size_t size);
QW_PDF_VIEW_LOCAL int qw_pdf_icc_convert_gray(uint8_t *gray, size_t count,
                                              const uint8_t *profile,
                                              size_t size);
QW_PDF_VIEW_LOCAL void qw_pdf_calrgb_convert(uint8_t *samples, size_t count,
                                             QwPdfDocument *document,
                                             QwPdfObj *dict);
QW_PDF_VIEW_LOCAL void qw_pdf_calgray_convert(const uint8_t *gray,
                                              uint8_t *rgb, size_t count,
                                              QwPdfDocument *document,
                                              QwPdfObj *dict);
QW_PDF_VIEW_LOCAL int qw_pdf_icc_convert_rgb_mab(uint8_t *rgb, size_t count,
                                                 const uint8_t *profile,
                                                 size_t size);

#endif /* QUIREWISE_PDF_VIEW_INTERNAL_H */
