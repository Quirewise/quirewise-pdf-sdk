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

/*
 * Optional observations and per-thread controls for the decoded-image cache
 * (JPEG/JP2/JBIG2). The cache is private to each OS thread; every function
 * here affects or reports only the calling thread. Disabling clears that
 * thread's entries; a zero budget restores the default 16 MiB. Shrinking the
 * budget evicts least-recently-used entries immediately. By default entries
 * are content-addressed and may be reused across documents on the same
 * thread; set_document_bound(1) opts into document scope: entries belong to
 * the document that stored them. Final release of the document synchronously
 * frees every bound image store, even on a different thread. A non-final
 * release leaves the cache intact. The next bind to a different serial, a
 * page-count or lock-state change, or an arena reset counts as a document
 * change. A missing handle or a failed observation uses one-shot decoding.
 * Toggling the mode clears this thread's entries. A small TLS binding and
 * weak token may remain until the next bind, clear or thread exit. They are
 * excluded from occupied_bytes. Keep the SDK loaded until all rendering
 * threads have exited or cleared their caches and all calls have returned.
 */
typedef struct QwPdfRasterImageCacheStats {
    size_t struct_size;       /* caller sets to sizeof(...) before the call */
    int enabled;              /* 0 disabled, 1 enabled */
    size_t budget_bytes;      /* effective payload budget */
    size_t used_bytes;        /* compressed copies + decoded payloads */
    size_t occupied_bytes;    /* used_bytes + cache-store bookkeeping */
    size_t entry_count;       /* live decoded entries (at most 64) */
    uint64_t hits;            /* draws served from a stored decoded entry */
    uint64_t misses;          /* enabled lookups without a stored entry */
    uint64_t decodes;         /* codec calls actually made */
    uint64_t decode_errors;   /* failed or invalid codec results */
    uint64_t stores;          /* decoded entries inserted */
    uint64_t evictions;       /* entries removed by LRU/budget pressure */
    uint64_t budget_denials;  /* decodes returned one-shot because too large */
    uint64_t clears;          /* clear/disable calls that removed entries */
    uint64_t document_changes;/* document-bound mode: entries dropped on doc change */
    int document_bound;       /* 1 when the optional document scope is enabled */
} QwPdfRasterImageCacheStats;

QW_API void qw_pdf_raster_image_cache_set_enabled(int enabled);
QW_API int qw_pdf_raster_image_cache_enabled(void);
/* bytes==0 restores the 16 MiB default; never changes max_pixels/budgets. */
QW_API void qw_pdf_raster_image_cache_set_budget(size_t bytes);
/* 1 = document-bound entries (cleared on document change); 0 = content only. */
QW_API void qw_pdf_raster_image_cache_set_document_bound(int enabled);
QW_API void qw_pdf_raster_image_cache_clear(void);
/* Resets counters and the incoming cache event only; keeps enabled/budget. */
QW_API void qw_pdf_raster_image_cache_reset_stats(void);
/*
 * Fills *out for the calling thread. Returns ERR_INVALID_ARGUMENT for NULL or
 * when out->struct_size != sizeof(QwPdfRasterImageCacheStats), otherwise OK.
 * Does not modify cache contents or counters.
 */
QW_API QwStatus qw_pdf_raster_image_cache_stats(
    QwPdfRasterImageCacheStats *out);

/*
 * Optional observations and per-thread controls for the glyph outline and
 * coverage-mask cache used by text rendering. The cache is private to each OS
 * thread and to the current document: switching, unlocking or closing the
 * document drops it. Every function here affects or reports only the calling
 * thread. Disabling and clear() drop that thread's glyph entries. The payload
 * budget defaults to 4 MiB; set_budget(0) restores that default, any other
 * value is used as the effective budget and shrinking it evicts cached blocks
 * immediately (a budget below the per-thread store bookkeeping makes stores
 * fail as budget denials while rendering continues). reset_stats() zeroes
 * counters while keeping the enabled state and the budget. These controls
 * never change rendered pixels, glyph selection or error handling.
 */
typedef struct QwPdfRasterGlyphCacheStats {
    size_t struct_size;        /* caller sets to sizeof(...) before the call */
    int enabled;               /* 0 disabled, 1 enabled */
    size_t budget_bytes;       /* effective payload budget */
    size_t used_bytes;         /* payload bytes in cached glyph blocks */
    size_t occupied_bytes;     /* used_bytes + per-thread store bookkeeping */
    size_t outline_entries;    /* live cached glyph outlines */
    size_t mask_entries;       /* live cached coverage masks */
    uint64_t outline_hits;     /* outline lookups served from the cache */
    uint64_t outline_misses;   /* enabled outline lookups without an entry */
    uint64_t outline_parses;   /* font outline parses actually performed */
    uint64_t mask_hits;        /* coverage lookups served from the cache */
    uint64_t mask_misses;      /* enabled coverage lookups without an entry */
    uint64_t mask_builds;      /* coverage masks built and stored */
    uint64_t evictions;        /* blocks discarded for budget pressure */
    uint64_t outline_replacements;
    uint64_t mask_replacements;
    uint64_t clears;           /* clear/disable calls that dropped entries */
    uint64_t document_changes; /* store rebuilds for a new/changed document */
    uint64_t budget_denials;   /* entries rejected because too large */
} QwPdfRasterGlyphCacheStats;

QW_API void qw_pdf_raster_glyph_cache_set_enabled(int enabled);
QW_API int qw_pdf_raster_glyph_cache_enabled(void);
QW_API void qw_pdf_raster_glyph_cache_clear(void);
/* bytes==0 restores the default 4 MiB; shrinking evicts cached blocks now. */
QW_API void qw_pdf_raster_glyph_cache_set_budget(size_t bytes);
/* Resets counters only; keeps enabled state, budget and cached entries. */
QW_API void qw_pdf_raster_glyph_cache_reset_stats(void);
/*
 * Fills *out for the calling thread. Returns ERR_INVALID_ARGUMENT for NULL or
 * when out->struct_size != sizeof(QwPdfRasterGlyphCacheStats), otherwise OK.
 * Does not modify cache contents or counters.
 */
QW_API QwStatus qw_pdf_raster_glyph_cache_stats(
    QwPdfRasterGlyphCacheStats *out);

QW_API uint32_t qw_pdf_raster_abi_version(void);

/* Bitmask of QW_PDF_RASTER_DIAG_* facts this build can report. */
QW_API uint32_t qw_pdf_raster_diagnostic_coverage(void);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_PDF_RASTER_PDF_RASTER_H */
