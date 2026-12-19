/*
 * RGBA8 page rasterizer for Quirewise PDF display lists.
 *
 * Paths, glyphs and clipping masks use grayscale area coverage in device
 * space. Images, shadings and transparency groups are composited into the
 * same top-down RGBA8 buffer.
 */

#ifndef QUIREWISE_PDF_RASTER_PDF_RASTER_H
#define QUIREWISE_PDF_RASTER_PDF_RASTER_H

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/types/api.h"
#include "quirewise/types/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define QUIREWISE_PDF_RASTER_ABI_VERSION 4u

typedef struct QwPdfRasterOptions {
    size_t struct_size;     /* sizeof(QwPdfRasterOptions) */
    double scale;           /* device pixels per PDF point (default 1) */
    double origin_x;        /* page point mapped to device (0, 0) */
    double origin_y;
    uint32_t background;    /* 0xAABBGGRR, default 0xFFFFFFFF (white) */
    size_t max_pixels;      /* budget; 0 = 4096x4096 default */
    /* Optional page-space viewport (PDF user space). When set, the image covers
     * exactly this rectangle instead of the page CropBox. */
    int has_viewport;
    double viewport_x0;
    double viewport_y0;
    double viewport_x1;
    double viewport_y1;
    /* When the pixel budget cannot cover the extent: 0 reports
     * ERR_RESOURCE_LIMIT, 1 renders the top part and marks the image
     * truncated. */
    int allow_truncated;
    /*
     * Optional device-aligned band. When set, has_viewport/viewport_* are
     * ignored and the image covers exactly the integer device rectangle
     * [device_x0, device_x1) x [device_y0, device_y1) of the full-page raster
     * at options->scale (top-down pixels, clipped to the page extent). The
     * extent comes from the device boundaries, not from a display -> user ->
     * rotated round trip, so a band of a rotated /UserUnit page at a
     * fractional scale is exactly as tall as requested and produces the same
     * pixels as the corresponding crop of the full-page render. The legacy
     * has_viewport path keeps its contract: the extent is
     * ceil(mapped user extent * UserUnit * scale), which can be one pixel
     * larger for endpoints that are not display/device aligned.
     */
    int has_device_rect;
    int device_x0;
    int device_y0;
    int device_x1;
    int device_y1;
} QwPdfRasterOptions;

typedef struct QwPdfRasterImage {
    size_t struct_size;     /* sizeof(QwPdfRasterImage) */
    uint8_t *pixels;        /* malloc-owned, RGBA byte order, top-down */
    int width;
    int height;
    size_t bytes;
    size_t ops_applied;
    size_t ops_skipped;     /* unknown ops, undecodable images, and legacy text
                             * ops without a usable font program or glyph
                             * table. Text carried by the unified unified layout
                             * is never counted here; missing glyphs, blanks
                             * and invisible glyphs are reported by the text
                             * fields of QwPdfRasterDiagnostics. */
    int truncated;          /* 1 when the budget clipped the extent */
} QwPdfRasterImage;

/*
 * Diagnostic coverage reported by qw_pdf_raster_diagnostic_coverage().
 *
 * The bits describe which incomplete-render conditions this build accounts
 * for. They are additive and do not change the ABI of the structures above.
 * Zero-length or otherwise degenerate geometry is not counted; allocation
 * failures are reported as errors and are not part of ops_skipped.
 *
 * QW_PDF_RASTER_DIAG_COMPLETE_ACCOUNTING means every display-list operation
 * this rasterizer wholly declines to apply (unknown op kinds, unsupported or
 * failed image payloads, and legacy TEXT ops without a usable font program or
 * glyph table: an invalid font index, an empty glyph table or an out-of-range
 * glyph slice, including inside soft-mask groups) is included in
 * QwPdfRasterImage.ops_skipped. Each such TEXT op counts once, not once per
 * missing glyph. It does NOT cover glyph-level outline failures or empty
 * glyphs (spaces, .notdef), allocation failures, or content the renderer
 * omits before producing the display list. Text resolved through the unified
 * unified layout is instead reported by the text_* fields below: a text op that
 * draws some glyphs and lacks others is not a skipped operation. It does not
 * mean every PDF feature is supported.
 */
#define QW_PDF_RASTER_DIAG_OPERATIONS 1u
#define QW_PDF_RASTER_DIAG_IMAGE_DECODE 2u
#define QW_PDF_RASTER_DIAG_TRUNCATION 4u
#define QW_PDF_RASTER_DIAG_COMPLETE_ACCOUNTING 8u

/*
 * Completeness information for qw_pdf_raster_page_for_purpose(). The legacy
 * page/thumbnail entry points do not produce this structure. A nonzero
 * annotations_missing_appearance count (QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE)
 * means the bitmap omits content that the requested purpose should show; the
 * caller must not treat it as a faithful render.
 */
#define QW_PDF_RASTER_DIAG_FLAG_PURPOSE_APPLIED 1u
#define QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE 2u
#define QW_PDF_RASTER_DIAG_FLAG_NEEDS_APPEARANCES 4u
#define QW_PDF_RASTER_DIAG_FLAG_TEXT_LAYOUT 8u /* unified layout text was applied */

typedef struct QwPdfRasterDiagnostics {
    size_t struct_size;                    /* sizeof(QwPdfRasterDiagnostics) */
    QwPdfPurpose purpose;                  /* requested purpose */
    uint32_t flags;                        /* QW_PDF_RASTER_DIAG_FLAG_* */
    size_t annotations_missing_appearance; /* paint but no usable /AP /N */
    size_t widgets_missing_appearance;     /* Widget subset above */
    int needs_appearances;                 /* /AcroForm /NeedAppearances */
    /*
     * Text completeness. These counts come from the unified unified layout and the
     * font resolution of every glyph; they are filled by
     * qw_pdf_raster_page_for_purpose() (zero for legacy text ops, Type 3
     * CharProcs, annotation appearances and pattern tiles, which keep the
     * legacy path). A mapped glyph is not necessarily visible: Tr 3/7 are
     * counted as invisible, never as missing. A text op may draw its valid
     * glyphs and still report missing ones; text_ops_with_missing counts such
     * operations. missings are real glyph gaps (no Unicode/symbol mapping or
     * no available glyph); unknown covers opaque embedded programs and
     * unresolved fonts and is not a missing-glyph count.
     */
    size_t text_clusters_total;
    size_t text_clusters_invisible;   /* layout INVISIBLE (Tr 3/7) */
    size_t text_clusters_blank;       /* whitespace clusters */
    size_t text_clusters_semantic_only; /* glyphless SEMANTIC_ONLY (not drawn) */
    size_t text_clusters_unknown_visibility;
    size_t text_glyphs_total;
    size_t text_glyphs_drawn;          /* resolved to a face/self outline and painted */
    size_t text_glyphs_substituted;    /* drawn through a substitute/fallback face */
    size_t text_glyphs_missing;        /* missing_unmapped + missing_no_glyph */
    size_t text_missing_unmapped;
    size_t text_missing_no_glyph;
    size_t text_glyphs_unmapped;       /* no Unicode mapping (may still be drawn) */
    size_t text_glyphs_unknown;        /* opaque/unresolved, not missing */
    size_t text_ops_with_missing;      /* text ops that drew and missed glyphs */
    size_t text_ops_with_substitution; /* text ops with a substitute/fallback glyph */
} QwPdfRasterDiagnostics;

/* Fills options with the defaults above. */
QW_API QwStatus qw_pdf_raster_options_init(QwPdfRasterOptions *options);

/*
 * Rasterizes page `index` into an RGBA8 image. The effective CropBox (with
 * /Rotate and /UserUnit applied) defines the extent, scaled by options->scale.
 * Locked documents report ERR_SECURITY (-13). Release with
 * qw_pdf_raster_image_free().
 */
QW_API QwStatus qw_pdf_raster_page(const struct QwPdfViewDoc *doc, size_t index,
                                   const QwPdfRasterOptions *options,
                                   QwPdfRasterImage *out_image);

/*
 * Renders a thumbnail that fits within max_width x max_height device pixels.
 * The page is never upscaled beyond options->scale (default 1). Values below 1
 * are rejected. Locked documents report ERR_SECURITY (-13) and the output is
 * zeroed first. Release with qw_pdf_raster_image_free().
 */
QW_API QwStatus qw_pdf_raster_thumbnail(const struct QwPdfViewDoc *doc,
                                        size_t index, uint32_t max_width,
                                        uint32_t max_height,
                                        const QwPdfRasterOptions *options,
                                        QwPdfRasterImage *out_image);

/*
 * Rasterizes page `index` for an explicit output purpose. VIEW applies
 * annotation Hidden/NoView flags and optional-content viewing states; PRINT
 * applies annotation Hidden/Print flags and optional-content printing states.
 * Options, default background and pixel budget are the same as
 * qw_pdf_raster_page(). `out_diagnostics` may be NULL; when present it reports
 * annotations that should have been painted for the purpose but had no usable
 * appearance. The historical qw_pdf_raster_page() keeps legacy behaviour.
 * Output purpose is independent of print authorization: callers check the
 * effective print permission separately and must not treat a successful
 * PRINT render as permission to print.
 */
QW_API QwStatus qw_pdf_raster_page_for_purpose(
    const struct QwPdfViewDoc *doc, size_t index, QwPdfPurpose purpose,
    const QwPdfRasterOptions *options, QwPdfRasterImage *out_image,
    QwPdfRasterDiagnostics *out_diagnostics);

/*
 * Same as qw_pdf_raster_page(), but runs under one single-operation id (see
 * qw_pdf_view_op_open() in pdf_view.h). The render interpreter and the raster
 * executor poll the bound cancel token; on cancellation they return
 * QW_STATUS_ERR_CANCELLED, release every pixel and display-list buffer and
 * leave *out_image zeroed. A pre-cancelled operation returns before any page
 * work or pixel allocation. The document handle is unchanged and remains
 * usable. QW_PDF_VIEW_OP_NONE behaves exactly like qw_pdf_raster_page().
 */
QW_API QwStatus qw_pdf_raster_page_op(const struct QwPdfViewDoc *doc,
                                      size_t index,
                                      const QwPdfRasterOptions *options,
                                      QwPdfViewOpId op,
                                      QwPdfRasterImage *out_image);

QW_API void qw_pdf_raster_image_free(QwPdfRasterImage *image);

QW_API uint32_t qw_pdf_raster_abi_version(void);

/* Bitmask of QW_PDF_RASTER_DIAG_* facts this build can report. */
QW_API uint32_t qw_pdf_raster_diagnostic_coverage(void);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RASTER_PDF_RASTER_H */
