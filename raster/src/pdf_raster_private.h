#ifndef QW_PDF_RASTER_PRIVATE_H
#define QW_PDF_RASTER_PRIVATE_H

/* Rasteriser state and the text-glyph helpers shared by the raster units.
 * Provider-internal, not installed API. */

#include <stddef.h>
#include <stdint.h>

#include "quirewise/pdf/pdf.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"
#include "quirewise/pdf_raster/pdf_raster.h"

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RASTER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RASTER_LOCAL
#endif

#define QW_RASTER_MAX_SAVE 16
#define QW_RASTER_DEFAULT_PIXELS ((size_t)4096u * 4096u)

typedef struct RasterPoint {
    double x;
    double y;
    int move;
} RasterPoint;

typedef struct RasterMask {
    uint8_t *bytes;
    int references;
} RasterMask;

typedef struct RasterState {
    double fill[3];
    double stroke[3];
    double line_width;
    uint8_t *clip;
    int has_clip;
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    RasterMask *mask;
} RasterState;

typedef struct RasterBounds {
    int left, top, right, bottom;
} RasterBounds;

typedef struct ImageFilter {
    const QwPdfRenderImageEntry *entry;
    const uint8_t *samples;
    const uint8_t *bits;
    size_t width, height, channels, stride;
    int rgba;
    double du_dx, dv_dx, du_dy, dv_dy;
    int nx, ny;
} ImageFilter;

typedef struct GlyphKey {
    uint64_t font_hash;
    uint64_t doc_token;
    size_t font_size;
    uint32_t gid;
    double size, scale;
    double tm[4], ctm[4];
    double phase_x, phase_y, stroke, hint;
} GlyphKey;

/* Lifetime counters for the raster-owned glyph cache. They are process-local
 * diagnostics for stress tools and tests; the public API does not expose them.
 * `outline_parses` counts every call that actually parsed a font program for a
 * glyph outline, so repeated parses after a cache miss are visible directly.
 * `mask_builds` counts coverage masks that were stored (a mask clipped by a
 * viewport is never stored). */
typedef struct QwGlyphCacheStats {
    uint64_t outline_hits;
    uint64_t outline_misses;
    uint64_t outline_parses;
    uint64_t mask_hits;
    uint64_t mask_misses;
    uint64_t mask_builds;
    uint64_t evictions;
    uint64_t outline_replacements;
    uint64_t mask_replacements;
    uint64_t clears;
    uint64_t doc_changes;
    uint64_t budget_denials;
    uint64_t doc_token;
    size_t outline_entries;
    size_t mask_entries;
    size_t bytes;
    size_t occupied_bytes;
    size_t budget;
    int enabled;
} QwGlyphCacheStats;

/*
 * Thread-local decoded JPEG/JP2/JBIG2 cache. Entries are content-addressed by
 * the exact compressed bytes plus declared dimensions and codec kind; they
 * never retain PDF, view or display-list pointers. The byte budget bounds the
 * copied source plus decoded payloads and evicts least-recently-used entries.
 * These are private stress/test diagnostics, not public raster ABI.
 */
typedef struct QwImageDecodeStats {
    uint64_t hits;
    uint64_t misses;
    uint64_t decodes;       /* codec calls actually made */
    uint64_t decode_errors; /* failed decodes or invalid sample extents */
    uint64_t stores;
    uint64_t evictions;
    uint64_t budget_denials;
    uint64_t clears;
    size_t entries;
    size_t bytes;
    size_t occupied_bytes;
    size_t budget;
    uint64_t doc_changes; /* document-bound mode: document changes dropped entries */
    int enabled;
    int document_bound;   /* optional document scope is on */
} QwImageDecodeStats;

/* One acquired decode. `cached` results are borrowed until a later cache
 * mutation on this thread or thread exit; `owned` non-cached results must be
 * passed to qw_image_decode_release(). */
typedef struct RasterDecodedImage {
    uint8_t *data;
    size_t data_size;
    uint32_t width;
    uint32_t height;
    size_t components;
    size_t stride;
    int rgba;
    int kind;
    int cached;
    int owned;
} RasterDecodedImage;

typedef struct GlyphPlacement {
    GlyphKey key;
    int x, y;
    size_t slot;
    double hint;
} GlyphPlacement;

#define QW_RASTER_FONT_HASH_SLOTS 16u

typedef struct RasterFontHash {
    const uint8_t *data;
    size_t size;
    uint64_t hash;
} RasterFontHash;

typedef struct RasterCtx {
    int width;
    int height;
    uint8_t *pixels;
    double scale;
    double x0; /* crop box left */
    double y1; /* crop box top */
    double device_offset_x; /* device-aligned band origin (pixels) */
    double device_offset_y;
    double fill[3];
    double stroke[3];
    double fill_alpha;
    double stroke_alpha;
    int blend_mode;
    double line_width;
    uint8_t *clip;
    RasterPoint *path;
    size_t path_count;
    size_t path_capacity;
    size_t subpath_start;
    int has_subpath;
    RasterState saves[QW_RASTER_MAX_SAVE];
    size_t save_depth;
    size_t applied;
    size_t skipped;
    const QwPdfViewDoc *doc;
    size_t page_index;
    RasterMask *mask;
    uint8_t *paint_mask;
    int oom;
    const GlyphPlacement *glyph;
    RasterFontHash font_hashes[QW_RASTER_FONT_HASH_SLOTS];
    size_t font_hash_count;
    double gamma_strength;
    uint8_t gamma[256];
    uint8_t *text_clip;
    uint8_t *group_parent[8];
    uint8_t *group_buffers[8];
    uint8_t *group_backdrops[8];
    int group_knockout[8];
    double group_alpha[8];
    double group_stroke_alpha[8];
    int group_blend[8];
    int group_isolated[8];
    size_t group_depth;
    int cancelled;
    QwPdfRasterDiagnostics *diag; /* optional  text diagnostics */
} RasterCtx;

QW_PDF_RASTER_LOCAL int qw_raster_cancelled(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_mask_release(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_ctx_release(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL int qw_raster_push(RasterCtx *ctx, double x, double y);
QW_PDF_RASTER_LOCAL void qw_raster_save_state(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_restore_state(RasterCtx *ctx);
/* Transparency-group transaction shared by the legacy executor and the
 * optional Graphics replay: begin installs a transparent/isolated or
 * backdrop-seeded group buffer (knockout additionally snapshots the backdrop),
 * end composites it back with the invoking state's alpha/blend. The knockout
 * helpers wrap a single paint while inside a knockout group. */
QW_PDF_RASTER_LOCAL void qw_raster_group_begin(RasterCtx *ctx, int isolated,
                                               int knockout);
QW_PDF_RASTER_LOCAL void qw_raster_group_end(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL int qw_raster_knockout_active(const RasterCtx *ctx);
QW_PDF_RASTER_LOCAL uint8_t *qw_raster_knockout_begin(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_knockout_end(RasterCtx *ctx,
                                                uint8_t *layer);

/* Glyph outline caching, coverage caching and light automatic hinting. */
QW_PDF_RASTER_LOCAL void qw_glyph_cache_begin(const QwPdfViewDoc *doc);
QW_PDF_RASTER_LOCAL void qw_glyph_cache_set_enabled(int enabled);
QW_PDF_RASTER_LOCAL int qw_glyph_cache_enabled(void);
QW_PDF_RASTER_LOCAL void qw_glyph_cache_set_budget(size_t bytes);
QW_PDF_RASTER_LOCAL void qw_glyph_cache_stats(QwGlyphCacheStats *out);
QW_PDF_RASTER_LOCAL void qw_glyph_cache_reset_stats(void);
QW_PDF_RASTER_LOCAL void qw_glyph_cache_release(void);
QW_PDF_RASTER_LOCAL int qw_image_decode_acquire(
    const QwPdfViewDoc *doc, const QwPdfRenderImageEntry *entry,
    RasterDecodedImage *out_image);
QW_PDF_RASTER_LOCAL void qw_image_decode_release(RasterDecodedImage *image);
QW_PDF_RASTER_LOCAL void qw_image_cache_set_enabled(int enabled);
QW_PDF_RASTER_LOCAL int qw_image_cache_enabled(void);
QW_PDF_RASTER_LOCAL void qw_image_cache_set_budget(size_t bytes);
QW_PDF_RASTER_LOCAL void qw_image_cache_set_document_bound(int enabled);
QW_PDF_RASTER_LOCAL void qw_image_cache_reset_stats(void);
QW_PDF_RASTER_LOCAL void qw_image_cache_stats(QwImageDecodeStats *out);
QW_PDF_RASTER_LOCAL void qw_image_cache_release(void);
#ifdef QUIREWISE_PDF_USE_GRAPHICS
struct QwPdfGraphicsOutlineCache;
QW_PDF_RASTER_LOCAL void qw_glyph_outline_cache_init(
    RasterCtx *ctx, struct QwPdfGraphicsOutlineCache *cache);
struct QgrDisplayList;
typedef struct QwRasterGraphicsStats {
    uint64_t attempts;
    uint64_t accepted;
    uint64_t fallbacks;
    size_t commands;
    size_t images;
    size_t borrowed_images;
    int enabled;
} QwRasterGraphicsStats;

QW_PDF_RASTER_LOCAL QwStatus qw_raster_graphics_attempt(
    RasterCtx *ctx, const QwPdfDisplayList *pdf);
QW_PDF_RASTER_LOCAL void qw_raster_graphics_set_enabled(int enabled);
QW_PDF_RASTER_LOCAL void qw_raster_graphics_set_text_enabled(int enabled);
QW_PDF_RASTER_LOCAL void qw_raster_graphics_reset_stats(void);
QW_PDF_RASTER_LOCAL void qw_raster_graphics_stats(QwRasterGraphicsStats *out);
/* Wrap an existing page RasterCtx for one generic Render replay. The wrapper
 * owns only its temporary image views; detach writes the mutated RasterCtx
 * back and never releases caller-owned pixels/scratch. */
QW_PDF_RASTER_LOCAL QwStatus qw_raster_render_backend_attach(
    RasterCtx *raster, const struct QgrDisplayList *graphics,
    void **out_ctx);
QW_PDF_RASTER_LOCAL void qw_raster_render_backend_detach(void *ctx);
#endif
QW_PDF_RASTER_LOCAL int qw_glyph_placement(
    RasterCtx *ctx, const QwPdfRenderOp *op,
    const QwPdfRenderFontEntry *font, const QwPdfRenderGlyph *glyph,
    double origin, double stroke, GlyphPlacement *pos);
QW_PDF_RASTER_LOCAL int qw_glyph_load_mask(RasterCtx *ctx, RasterBounds *bounds);
QW_PDF_RASTER_LOCAL void qw_glyph_store_mask(RasterCtx *ctx,
                                             RasterBounds bounds);
QW_PDF_RASTER_LOCAL void qw_glyph_hint(RasterCtx *ctx,
                                       const QwPdfRenderMatrix *m);
QW_PDF_RASTER_LOCAL void qw_raster_build_glyph(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin_x, double size,
    int paint_stroke);
QW_PDF_RASTER_LOCAL void qw_raster_glyph_path(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin_x, double size,
    int paint_stroke);
/* Generic glyph-run cache parity: same Coverage slots/keys as legacy layout
 * text when the producer supplies the resolved font program identity. */
QW_PDF_RASTER_LOCAL int qw_generic_glyph_placement(
    RasterCtx *ctx, const QwPdfRenderMatrix *combined, uint64_t font_hash,
    size_t font_size, uint32_t gid, uint32_t advance_1000,
    double stroke, GlyphPlacement *pos);
QW_PDF_RASTER_LOCAL void qw_glyph_apply_cached(RasterCtx *ctx,
                                               RasterBounds bounds,
                                               const double *rgb, double alpha);
QW_PDF_RASTER_LOCAL void qw_glyph_text_clip_begin(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_glyph_text_clip_finish(RasterCtx *ctx);

/* Colour and blend helpers shared by the path, paint and group units. */
QW_PDF_RASTER_LOCAL uint8_t qw_raster_channel(double value);
QW_PDF_RASTER_LOCAL void qw_raster_blend_mode(int mode,
                                              const double backdrop[3],
                                              const double source[3],
                                              double out[3]);
QW_PDF_RASTER_LOCAL void qw_raster_blend(RasterCtx *ctx, int x, int y,
                                         const double rgb[3], int coverage);

/* Area coverage scan converter (pdf_scan.c) and image resampler. */
QW_PDF_RASTER_LOCAL int qw_raster_mask_path(RasterCtx *ctx, uint8_t *mask,
                                            int rule, const QwPdfRenderMatrix *m,
                                            RasterBounds *bounds);
QW_PDF_RASTER_LOCAL double qw_filter_image(const ImageFilter *f, double u,
                                           double v, double rgb[3]);

/* Path, text and image operators invoked by the raster executor. */
QW_PDF_RASTER_LOCAL void qw_raster_reset_path(RasterCtx *ctx);
QW_PDF_RASTER_LOCAL void qw_raster_point(const RasterCtx *ctx,
                                         const QwPdfRenderMatrix *m,
                                         double x, double y, double *out_x,
                                         double *out_y);
QW_PDF_RASTER_LOCAL void qw_raster_flatten_curve(
    RasterCtx *ctx, const QwPdfRenderMatrix *m, double x0, double y0,
    double x1, double y1, double x2, double y2, double x3, double y3,
    int depth);
QW_PDF_RASTER_LOCAL void qw_raster_text(RasterCtx *ctx,
                                        const QwPdfRenderOp *op,
                                        const QwPdfDisplayList *list);
/* layout-driven text drawing (pdf_raster_path.c / pdf_raster_text.c). */
QW_PDF_RASTER_LOCAL void qw_raster_layout_text(RasterCtx *ctx,
                                               const QwPdfRenderOp *op,
                                               const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_paint(RasterCtx *ctx,
                                         const QwPdfRenderOp *op, int rule,
                                         const double *rgb, double alpha,
                                         int clip);
QW_PDF_RASTER_LOCAL QwStatus qw_raster_pattern_fill(
    RasterCtx *ctx, const QwPdfDisplayList *list, const QwPdfRenderOp *op,
    size_t *work);
QW_PDF_RASTER_LOCAL void qw_raster_clip(RasterCtx *ctx,
                                        const QwPdfRenderOp *op, int rule);
QW_PDF_RASTER_LOCAL void qw_raster_image(RasterCtx *ctx,
                                         const QwPdfRenderOp *op,
                                         const QwPdfDisplayList *list);

/* Shading and stroke painters invoked by the raster executor and text unit. */
QW_PDF_RASTER_LOCAL void qw_raster_axial(RasterCtx *ctx,
                                         const QwPdfRenderOp *op,
                                         const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_radial(RasterCtx *ctx,
                                          const QwPdfRenderOp *op,
                                          const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_mesh(RasterCtx *ctx,
                                        const QwPdfRenderOp *op,
                                        const QwPdfDisplayList *list);
QW_PDF_RASTER_LOCAL void qw_raster_stroke(RasterCtx *ctx,
                                          const QwPdfRenderOp *op);
QW_PDF_RASTER_LOCAL int qw_raster_stroke_mask(
    RasterCtx *ctx, const QwPdfRenderOp *op, int rule, uint8_t *mask,
    RasterBounds *bounds);

#endif /* QW_PDF_RASTER_PRIVATE_H */
