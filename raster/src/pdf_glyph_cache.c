/* Raster-owned glyph outline and coverage cache.
 *
 * The cache belongs to the raster component. Every entry is keyed by a
 * fingerprint of the font program bytes, the document token, the glyph id,
 * the effective transform, the subpixel phase, the stroke width and the
 * automatic-hinting strength. The document token and the per-document font
 * table are dropped whenever another document, an unlock/rebuild or a closed
 * handle is observed, so entries never cross a document or a font policy.
 *
 * Entries stay valid across page renders in the same thread. They are released
 * when another document is rendered, when the 4 MiB budget evicts them, when
 * the owning qwv handle closes/unlocks/refreshes fonts, or at thread exit. A
 * render interrupted by cancellation never stores a partial outline or mask.
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "pdf_raster_private.h"
#ifdef QUIREWISE_PDF_USE_GRAPHICS
#include "quirewise/pdf_render/pdf_render_graphics.h"
#endif

#define GLYPH_SLOTS 1024u
#define HALF_SLOTS (GLYPH_SLOTS / 2u)
#define GLYPH_CACHE_BUDGET (4u * 1024u * 1024u)
#define GLYPH_BLOCK_MAX (128u * 1024u)
#define GLYPH_FONT_HASH_SLOTS 64u

#if defined(_MSC_VER)
#define QW_RASTER_TLS __declspec(thread)
#else
#define QW_RASTER_TLS _Thread_local
#endif

typedef struct Outline {
    GlyphKey key;
    size_t count;
    RasterPoint points[];
} Outline;

typedef struct Coverage {
    GlyphKey key;
    int dx, dy, width, height;
    uint8_t pixels[];
} Coverage;

typedef struct GlyphBlock {
    void *data;
    size_t size;
    int normalized;
} GlyphBlock;

typedef struct GlyphFontHash {
    const uint8_t *data;
    size_t size;
    uint64_t hash;
    uint64_t sample; /* content sample re-checked before a memoised hash is reused */
} GlyphFontHash;

typedef struct GlyphStore {
    const QwPdfViewDoc *doc;
    uint64_t doc_serial;
    size_t doc_pages;
    size_t arena_high; /* high-water arena bytes; it only grows until close */
    int lock_state;
    uint64_t token;
    size_t bytes; /* payload bytes in blocks; the store itself is charged too */
    GlyphBlock blocks[GLYPH_SLOTS];
    GlyphFontHash font_hashes[GLYPH_FONT_HASH_SLOTS];
    size_t font_hash_count;
} GlyphStore;

typedef struct GlyphCounters {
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
    uint64_t next_token;
    size_t budget; /* 0 restores GLYPH_CACHE_BUDGET */
    int disabled;
} GlyphCounters;

static QW_RASTER_TLS GlyphCounters qw_glyph_counters;

static size_t glyph_cache_budget(void) {
    return qw_glyph_counters.budget != 0u ? qw_glyph_counters.budget
                                          : (size_t)GLYPH_CACHE_BUDGET;
}

/* A cheap content sample (first, middle and last bytes) used only to reject a
 * stale memoised fingerprint if a freed font program's address is reused by a
 * different document. The full FNV fingerprint is recomputed on any mismatch. */
static uint64_t font_sample(const QwPdfRenderFontEntry *font) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i, start;
    if (font == NULL || font->data == NULL || font->size == 0u)
        return 0u;
    for (i = 0u; i < font->size && i < 32u; ++i) {
        h ^= (uint64_t)font->data[i];
        h *= UINT64_C(1099511628211);
    }
    start = font->size > 64u ? (font->size - 32u) / 2u : 0u;
    for (i = start; i < font->size && i < start + 32u; ++i) {
        h ^= (uint64_t)font->data[i];
        h *= UINT64_C(1099511628211);
    }
    start = font->size > 32u ? font->size - 32u : 0u;
    for (i = start; i < font->size; ++i) {
        h ^= (uint64_t)font->data[i];
        h *= UINT64_C(1099511628211);
    }
    h ^= (uint64_t)font->size;
    h *= UINT64_C(1099511628211);
    return h;
}

static void glyph_store_clear(GlyphStore *store) {
    size_t i;
    for (i = 0u; i < GLYPH_SLOTS; ++i) {
        free(store->blocks[i].data);
        store->blocks[i].data = NULL;
        store->blocks[i].size = 0u;
    }
    store->bytes = 0u;
    store->font_hash_count = 0u;
    memset(store->font_hashes, 0, sizeof(store->font_hashes));
}

/* The per-thread store is held in an OS TLS slot so it can be released when
 * a thread exits, including threads that never call the qwv close/unlock
 * hooks. The counters stay in C thread-local storage: they are plain values,
 * so thread exit has nothing to free. */
static void glyph_store_destroy(GlyphStore *store) {
    if (store == NULL)
        return;
    glyph_store_clear(store);
    free(store);
}

#if defined(_WIN32)
static DWORD glyph_tls_key = FLS_OUT_OF_INDEXES;
static INIT_ONCE glyph_tls_once = INIT_ONCE_STATIC_INIT;

static VOID WINAPI glyph_tls_destroy(PVOID data) {
    glyph_store_destroy((GlyphStore *)data);
}

static BOOL CALLBACK glyph_tls_init(PINIT_ONCE once, PVOID param,
                                    PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    glyph_tls_key = FlsAlloc(glyph_tls_destroy);
    return glyph_tls_key != FLS_OUT_OF_INDEXES;
}

static GlyphStore *glyph_tls_store_get(void) {
    (void)InitOnceExecuteOnce(&glyph_tls_once, glyph_tls_init, NULL, NULL);
    if (glyph_tls_key == FLS_OUT_OF_INDEXES)
        return NULL;
    return (GlyphStore *)FlsGetValue(glyph_tls_key);
}

static int glyph_tls_store_set(GlyphStore *store) {
    (void)InitOnceExecuteOnce(&glyph_tls_once, glyph_tls_init, NULL, NULL);
    if (glyph_tls_key == FLS_OUT_OF_INDEXES)
        return 0;
    return FlsSetValue(glyph_tls_key, store) ? 1 : 0;
}
#else
static pthread_key_t glyph_tls_key;
static pthread_once_t glyph_tls_once = PTHREAD_ONCE_INIT;
static int glyph_tls_ready;

static void glyph_tls_destroy(void *data) {
    glyph_store_destroy((GlyphStore *)data);
}

static void glyph_tls_init(void) {
    glyph_tls_ready =
        pthread_key_create(&glyph_tls_key, glyph_tls_destroy) == 0 ? 1 : 0;
}

static GlyphStore *glyph_tls_store_get(void) {
    (void)pthread_once(&glyph_tls_once, glyph_tls_init);
    if (!glyph_tls_ready)
        return NULL;
    return (GlyphStore *)pthread_getspecific(glyph_tls_key);
}

static int glyph_tls_store_set(GlyphStore *store) {
    (void)pthread_once(&glyph_tls_once, glyph_tls_init);
    if (!glyph_tls_ready)
        return 0;
    return pthread_setspecific(glyph_tls_key, store) == 0 ? 1 : 0;
}
#endif

/* Returns the store for `doc`, creating it or switching documents as needed.
 * The page count and lock state let an unlock/rebuild invalidate the store
 * even when the handle address is unchanged. The view arena never shrinks
 * while a document is open, so a drop in `qw_pdf_view_document_bytes` means
 * the address now belongs to a re-opened (or unlocked) document. The view
 * handle serial additionally catches allocator address reuse after close. */
static GlyphStore *glyph_store_ensure(const QwPdfViewDoc *doc) {
    GlyphStore *store = glyph_tls_store_get();
    size_t arena;
    if (doc == NULL || qw_glyph_counters.disabled)
        return NULL;
    arena = qw_pdf_view_document_bytes(doc);
    if (store == NULL) {
        store = (GlyphStore *)calloc(1u, sizeof(*store));
        if (store == NULL)
            return NULL;
        store->doc = doc;
        store->doc_serial = qw_pdf_view_document_serial(doc);
        store->doc_pages = qw_pdf_view_page_count(doc);
        store->arena_high = arena;
        store->lock_state = (int)qw_pdf_view_lock_state(doc);
        store->token = ++qw_glyph_counters.next_token;
        if (!glyph_tls_store_set(store)) {
            free(store);
            return NULL;
        }
        return store;
    }
    if (store->doc != doc ||
        store->doc_serial != qw_pdf_view_document_serial(doc) ||
        arena < store->arena_high ||
        store->doc_pages != qw_pdf_view_page_count(doc) ||
        store->lock_state != (int)qw_pdf_view_lock_state(doc)) {
        glyph_store_clear(store);
        store->doc = doc;
        store->doc_serial = qw_pdf_view_document_serial(doc);
        store->doc_pages = qw_pdf_view_page_count(doc);
        store->arena_high = arena;
        store->lock_state = (int)qw_pdf_view_lock_state(doc);
        store->token = ++qw_glyph_counters.next_token;
        ++qw_glyph_counters.doc_changes;
    } else if (arena > store->arena_high) {
        store->arena_high = arena;
    }
    return store;
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_begin(const QwPdfViewDoc *doc) {
    (void)glyph_store_ensure(doc);
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_release(void) {
    GlyphStore *store = glyph_tls_store_get();
    if (store != NULL) {
        (void)glyph_tls_store_set(NULL);
        glyph_store_destroy(store);
        ++qw_glyph_counters.clears;
    }
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_set_enabled(int enabled) {
    if (enabled) {
        qw_glyph_counters.disabled = 0;
    } else {
        qw_glyph_counters.disabled = 1;
        qw_glyph_cache_release();
    }
}

QW_PDF_RASTER_LOCAL int qw_glyph_cache_enabled(void) {
    return !qw_glyph_counters.disabled;
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_set_budget(size_t bytes) {
    GlyphStore *store;
    size_t i;
    size_t budget;
    qw_glyph_counters.budget = bytes;
    budget = glyph_cache_budget();
    store = glyph_tls_store_get();
    if (store == NULL)
        return;
    for (i = 0u; i < GLYPH_SLOTS; ++i) {
        GlyphBlock *slot;
        if (sizeof(*store) + store->bytes <= budget)
            break;
        slot = &store->blocks[i];
        if (slot->data == NULL)
            continue;
        free(slot->data);
        store->bytes -= slot->size;
        *slot = (GlyphBlock){0};
        ++qw_glyph_counters.evictions;
    }
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_reset_stats(void) {
    int disabled = qw_glyph_counters.disabled;
    uint64_t token = qw_glyph_counters.next_token;
    size_t budget = qw_glyph_counters.budget;
    memset(&qw_glyph_counters, 0, sizeof(qw_glyph_counters));
    qw_glyph_counters.disabled = disabled;
    qw_glyph_counters.next_token = token;
    qw_glyph_counters.budget = budget;
}

QW_PDF_RASTER_LOCAL void qw_glyph_cache_stats(QwGlyphCacheStats *out) {
    GlyphStore *store = glyph_tls_store_get();
    size_t i, outline = 0u, masks = 0u;
    if (out == NULL)
        return;
    memset(out, 0, sizeof(*out));
    out->outline_hits = qw_glyph_counters.outline_hits;
    out->outline_misses = qw_glyph_counters.outline_misses;
    out->outline_parses = qw_glyph_counters.outline_parses;
    out->mask_hits = qw_glyph_counters.mask_hits;
    out->mask_misses = qw_glyph_counters.mask_misses;
    out->mask_builds = qw_glyph_counters.mask_builds;
    out->evictions = qw_glyph_counters.evictions;
    out->outline_replacements = qw_glyph_counters.outline_replacements;
    out->mask_replacements = qw_glyph_counters.mask_replacements;
    out->clears = qw_glyph_counters.clears;
    out->doc_changes = qw_glyph_counters.doc_changes;
    out->budget_denials = qw_glyph_counters.budget_denials;
    out->enabled = qw_glyph_counters.disabled ? 0 : 1;
    out->budget = glyph_cache_budget();
    if (store != NULL) {
        out->doc_token = store->token;
        out->bytes = store->bytes;
        out->occupied_bytes = store->bytes + sizeof(*store);
        for (i = 0u; i < GLYPH_SLOTS; ++i) {
            if (store->blocks[i].data == NULL)
                continue;
            if (i < HALF_SLOTS)
                ++outline;
            else
                ++masks;
        }
    }
    out->outline_entries = outline;
    out->mask_entries = masks;
}

/* A zero size retrieves an existing block; other sizes replace the slot. */
static void *glyph_store_get(const QwPdfViewDoc *doc, size_t index,
                             size_t bytes) {
    GlyphStore *store;
    GlyphBlock *slot;
    void *data;
    size_t budget;
    if (doc == NULL || index >= GLYPH_SLOTS || bytes > GLYPH_BLOCK_MAX)
        return NULL;
    store = glyph_store_ensure(doc);
    if (store == NULL)
        return NULL;
    slot = &store->blocks[index];
    if (!bytes) return slot->normalized ? NULL : slot->data;
    budget = glyph_cache_budget();
    if (sizeof(*store) + store->bytes - slot->size + bytes > budget) {
        /* Discard old entries in cyclic order. Leave the requested block
         * intact until its replacement has been allocated. */
        size_t i;
        for (i = 1u; i < GLYPH_SLOTS; ++i) {
            GlyphBlock *old = &store->blocks[(index + i) % GLYPH_SLOTS];
            if (old->data == NULL)
                continue;
            free(old->data);
            store->bytes -= old->size;
            *old = (GlyphBlock){0};
            ++qw_glyph_counters.evictions;
            if (sizeof(*store) + store->bytes - slot->size + bytes <=
                budget)
                break;
        }
        if (sizeof(*store) + store->bytes - slot->size + bytes >
            budget) {
            ++qw_glyph_counters.budget_denials;
            return NULL;
        }
    }
    data = realloc(slot->data, bytes);
    if (!data) return NULL;
    store->bytes = store->bytes - slot->size + bytes;
    slot->normalized = 0;
    slot->data = data;
    slot->size = bytes;
    return data;
}

#ifdef QUIREWISE_PDF_USE_GRAPHICS
/* Normalized outlines occupy the same budget and outline slots as legacy
 * paths. They are independent of placement, scale, stroke and subpixel phase.
 * Keep the two payload layouts disjoint even on an exact slot collision. */
typedef struct GenericOutline {
    uint64_t font;
    size_t bytes;
    uint32_t gid;
    size_t count;
    QgrGlyphSegment segments[];
} GenericOutline;

static size_t generic_slot(uint64_t font, uint32_t gid) {
    return (size_t)((font ^ (font >> 32) ^ gid) % HALF_SLOTS);
}

static const QgrGlyphSegment *generic_lookup(void *user, uint64_t font,
                                            size_t bytes, uint32_t gid,
                                            size_t *count) {
    RasterCtx *ctx = (RasterCtx *)user;
    GlyphStore *store = glyph_store_ensure(ctx->doc);
    size_t slot = generic_slot(font, gid);
    if (store && store->blocks[slot].normalized) {
        const GenericOutline *o = store->blocks[slot].data;
        if (o && o->font == font && o->bytes == bytes && o->gid == gid) {
            ++qw_glyph_counters.outline_hits;
            *count = o->count;
            return o->segments;
        }
    }
    /* The adapter decodes the font immediately on a miss. */
    ++qw_glyph_counters.outline_misses;
    ++qw_glyph_counters.outline_parses;
    return NULL;
}

static void generic_store(void *user, uint64_t font, size_t bytes, uint32_t gid,
                          const QgrGlyphSegment *segments, size_t count) {
    RasterCtx *ctx = (RasterCtx *)user;
    size_t slot = generic_slot(font, gid);
    GlyphStore *store;
    GenericOutline *o;
    int replaced;
    if (ctx->oom || qw_raster_cancelled(ctx) ||
        count > (GLYPH_BLOCK_MAX - sizeof(*o)) / sizeof(*segments)) return;
    store = glyph_store_ensure(ctx->doc);
    if (!store) return;
    replaced = store->blocks[slot].data != NULL;
    o = glyph_store_get(ctx->doc, slot, sizeof(*o) + count * sizeof(*segments));
    if (!o) return;
    store->blocks[slot].normalized = 1;
    if (replaced) ++qw_glyph_counters.outline_replacements;
    o->font = font;
    o->bytes = bytes;
    o->gid = gid;
    o->count = count;
    if (count) memcpy(o->segments, segments, count * sizeof(*segments));
}

QW_PDF_RASTER_LOCAL void qw_glyph_outline_cache_init(
    RasterCtx *ctx, QwPdfGraphicsOutlineCache *cache) {
    cache->struct_size = sizeof(*cache);
    cache->user = ctx;
    cache->lookup = generic_lookup;
    cache->store = generic_store;
}
#endif

/* FNV-1a of the font program bytes plus interpretation flags. Identical font
 * bytes reuse entries across pages and documents; different streams miss. */
static int font_fingerprint(RasterCtx *ctx, const QwPdfRenderFontEntry *font,
                            uint64_t *out) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    GlyphStore *store;
    uint64_t sample;
    if (font == NULL || font->data == NULL || font->size == 0u) return 0;
    for (i = 0u; i < ctx->font_hash_count; ++i) {
        if (ctx->font_hashes[i].data == font->data &&
            ctx->font_hashes[i].size == font->size) {
            *out = ctx->font_hashes[i].hash;
            return 1;
        }
    }
    store = glyph_store_ensure(ctx->doc);
    if (store != NULL) {
        sample = font_sample(font);
        for (i = 0u; i < store->font_hash_count; ++i) {
            if (store->font_hashes[i].data == font->data &&
                store->font_hashes[i].size == font->size &&
                store->font_hashes[i].sample == sample) {
                h = store->font_hashes[i].hash;
                if (ctx->font_hash_count < QW_RASTER_FONT_HASH_SLOTS) {
                    ctx->font_hashes[ctx->font_hash_count].data = font->data;
                    ctx->font_hashes[ctx->font_hash_count].size = font->size;
                    ctx->font_hashes[ctx->font_hash_count].hash = h;
                    ++ctx->font_hash_count;
                }
                *out = h;
                return 1;
            }
        }
    } else {
        sample = 0u;
    }
    for (i = 0u; i < font->size; ++i) {
        h ^= (uint64_t)font->data[i];
        h *= UINT64_C(1099511628211);
    }
    h ^= (uint64_t)font->size;
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)(font->is_cff != 0);
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)font->units_per_em;
    h *= UINT64_C(1099511628211);
    if (ctx->font_hash_count < QW_RASTER_FONT_HASH_SLOTS) {
        ctx->font_hashes[ctx->font_hash_count].data = font->data;
        ctx->font_hashes[ctx->font_hash_count].size = font->size;
        ctx->font_hashes[ctx->font_hash_count].hash = h;
        ++ctx->font_hash_count;
    }
    if (store != NULL && store->font_hash_count < GLYPH_FONT_HASH_SLOTS) {
        store->font_hashes[store->font_hash_count].data = font->data;
        store->font_hashes[store->font_hash_count].size = font->size;
        store->font_hashes[store->font_hash_count].hash = h;
        store->font_hashes[store->font_hash_count].sample = sample;
        ++store->font_hash_count;
    }
    *out = h;
    return 1;
}

/* Slot selection hashes the complete key (document token, font, glyph,
 * transform, phase, stroke and hint) so variants of one glyph coexist instead
 * of overwriting each other's single direct-mapped slot. */
static uint64_t glyph_key_hash(const GlyphKey *key) {
    const unsigned char *bytes = (const unsigned char *)key;
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < sizeof(*key); ++i) {
        h ^= (uint64_t)bytes[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

QW_PDF_RASTER_LOCAL int qw_glyph_placement(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin, double stroke,
    GlyphPlacement *pos) {
    const QwPdfRenderMatrix *tm = &op->data.text.matrix, *m = &op->ctm;
    double x, y, size = op->data.text.size;
    double xx = m->a * tm->a + m->c * tm->b;
    double yy = m->b * tm->c + m->d * tm->d;
    double ppem = fabs(size * yy * ctx->scale);
    uint64_t font_hash;
    GlyphStore *store;
    qw_raster_point(ctx, m, tm->a * origin + tm->e, tm->b * origin + tm->f, &x, &y);
    if (ctx->doc == NULL || !(fabs(x) < 1e8 && fabs(y) < 1e8) ||
        !font_fingerprint(ctx, font, &font_hash))
        return 0;
    store = glyph_store_ensure(ctx->doc);
    memset(pos, 0, sizeof(*pos));
    pos->x = (int)floor(x);
    pos->y = (int)floor(y);
    /* The readable text projection may contain subset codes. Use the
     * full-em advance and effective transform, independent of encoding. */
    if (stroke < 0.0 && glyph->advance >= 900 && glyph->advance <= 1100 &&
        ppem >= 6 && ppem < 21 && fabs(xx) > 0.75 * fabs(yy) &&
        fabs(xx) < 1.25 * fabs(yy) && tm->b == 0 && tm->c == 0 &&
        m->b == 0 && m->c == 0)
        pos->hint = fmin(1.0, (21.0 - ppem) / 8.0);
    pos->key = (GlyphKey){font_hash, store != NULL ? store->token : 0u,
                          font->size, glyph->gid, size, ctx->scale,
                          {tm->a, tm->b, tm->c, tm->d},
                          {m->a, m->b, m->c, m->d},
                          x - pos->x, y - pos->y, stroke, pos->hint};
    pos->slot = (size_t)(glyph_key_hash(&pos->key) % HALF_SLOTS);
    return 1;
}

/* Generic glyph commands carry resolved outlines and a program fingerprint
 * instead of raw font tables. Use the same Coverage slots, key layout and
 * document token as layout text so hits are shared across both executors. */
QW_PDF_RASTER_LOCAL int qw_generic_glyph_placement(
    RasterCtx *ctx, const QwPdfRenderMatrix *combined, uint64_t font_hash,
    size_t font_size, uint32_t gid, uint32_t advance_1000,
    double stroke, GlyphPlacement *pos) {
    GlyphStore *store;
    double x, y, ppem;
    if (ctx == NULL || ctx->doc == NULL || combined == NULL || pos == NULL ||
        font_hash == 0u || font_size == 0u || gid == 0u)
        return 0;
    store = glyph_store_ensure(ctx->doc);
    qw_raster_point(ctx, combined, 0.0, 0.0, &x, &y);
    if (!(fabs(x) < 1e8 && fabs(y) < 1e8)) return 0;
    memset(pos, 0, sizeof(*pos));
    pos->x = (int)floor(x);
    pos->y = (int)floor(y);
    ppem = fabs(combined->d * ctx->scale);
    if (stroke < 0.0 && advance_1000 >= 900u && advance_1000 <= 1100u &&
        ppem >= 6.0 && ppem < 21.0 &&
        fabs(combined->a) > 0.75 * fabs(combined->d) &&
        fabs(combined->a) < 1.25 * fabs(combined->d) &&
        combined->b == 0.0 && combined->c == 0.0)
        pos->hint = fmin(1.0, (21.0 - ppem) / 8.0);
    pos->key = (GlyphKey){font_hash, store != NULL ? store->token : 0u,
                          font_size, gid, 1.0, ctx->scale,
                          {combined->a, combined->b, combined->c, combined->d},
                          {1.0, 0.0, 0.0, 1.0},
                          x - pos->x, y - pos->y, stroke, pos->hint};
    pos->slot = (size_t)(glyph_key_hash(&pos->key) % HALF_SLOTS);
    return 1;
}

static int same_shape(const GlyphKey *a, const GlyphKey *b) {
    return a->font_hash == b->font_hash && a->doc_token == b->doc_token &&
           a->font_size == b->font_size && a->gid == b->gid &&
           a->size == b->size && a->scale == b->scale &&
           memcmp(a->tm, b->tm, sizeof(a->tm)) == 0 &&
           memcmp(a->ctm, b->ctm, sizeof(a->ctm)) == 0 &&
           (a->stroke >= 0) == (b->stroke >= 0);
}

QW_PDF_RASTER_LOCAL void qw_raster_glyph_path(
    RasterCtx *ctx, const QwPdfRenderOp *op, const QwPdfRenderFontEntry *font,
    const QwPdfRenderGlyph *glyph, double origin, double size, int stroke) {
    const GlyphPlacement *pos = ctx->glyph;
    const QwPdfRenderMatrix *tm = &op->data.text.matrix;
    Outline *o;
    if (!pos) {
        ++qw_glyph_counters.outline_misses;
        ++qw_glyph_counters.outline_parses;
        qw_raster_build_glyph(ctx, op, font, glyph, origin, size, stroke);
        return;
    }
    o = glyph_store_get(ctx->doc, pos->slot, 0u);
    if (o && same_shape(&o->key, &pos->key)) {
        ++qw_glyph_counters.outline_hits;
        for (size_t i = 0; i < o->count; ++i) {
            if (o->points[i].move) ctx->subpath_start = ctx->path_count;
            qw_raster_push(ctx, o->points[i].x, o->points[i].y);
        }
    } else {
        int replace = o != NULL;
        ++qw_glyph_counters.outline_misses;
        ++qw_glyph_counters.outline_parses;
        QwPdfRenderOp local = *op;
        local.data.text.matrix.e = local.data.text.matrix.f = 0.0;
        qw_raster_build_glyph(ctx, &local, font, glyph, 0.0, size, stroke);
        if (!ctx->oom && !ctx->cancelled && ctx->path_count &&
            ctx->path_count <= 4096u) {
            size_t bytes = ctx->path_count * sizeof(RasterPoint);
            o = glyph_store_get(ctx->doc, pos->slot, sizeof(*o) + bytes);
            if (o) {
                if (replace)
                    ++qw_glyph_counters.outline_replacements;
                o->key = pos->key;
                o->count = ctx->path_count;
                memcpy(o->points, ctx->path, bytes);
            }
        }
    }
    for (size_t i = 0; i < ctx->path_count; ++i) {
        ctx->path[i].x += tm->a * origin + tm->e;
        ctx->path[i].y += tm->b * origin + tm->f;
    }
}

QW_PDF_RASTER_LOCAL int qw_glyph_load_mask(RasterCtx *ctx, RasterBounds *b) {
    const GlyphPlacement *p = ctx->glyph;
    const Coverage *c;
    if (ctx->cancelled) {
        ++qw_glyph_counters.mask_misses;
        return 0;
    }
    c = glyph_store_get(ctx->doc, HALF_SLOTS + p->slot, 0u);
    if (!c || !same_shape(&c->key, &p->key) || c->key.stroke != p->key.stroke ||
        c->key.hint != p->key.hint || c->key.phase_x != p->key.phase_x ||
        c->key.phase_y != p->key.phase_y) {
        ++qw_glyph_counters.mask_misses;
        return 0;
    }
    ++qw_glyph_counters.mask_hits;
    b->left = p->x + c->dx;
    b->top = p->y + c->dy;
    b->right = b->left + c->width;
    b->bottom = b->top + c->height;
    if (b->left < 0 || b->top < 0 ||
        b->right > ctx->width || b->bottom > ctx->height) return 0;
    for (int y = 0; y < c->height; ++y)
        memcpy(ctx->paint_mask + (size_t)(b->top + y) * ctx->width + b->left,
               c->pixels + (size_t)y * c->width, (size_t)c->width);
    return 1;
}

QW_PDF_RASTER_LOCAL void qw_glyph_store_mask(RasterCtx *ctx, RasterBounds b) {
    const GlyphPlacement *p = ctx->glyph;
    int w = b.right - b.left, h = b.bottom - b.top;
    Coverage *c;
    if (ctx->cancelled || ctx->oom) return;
    /* A viewport may cut away an entire contour. Never cache a partial glyph. */
    if (!w || !h || b.left <= 0 || b.top <= 0 ||
        b.right >= ctx->width || b.bottom >= ctx->height ||
        (size_t)w * h > 120u * 1024u) return;
    if (glyph_store_get(ctx->doc, HALF_SLOTS + p->slot, 0u) != NULL)
        ++qw_glyph_counters.mask_replacements;
    c = glyph_store_get(ctx->doc, HALF_SLOTS + p->slot,
                        sizeof(*c) + (size_t)w * h);
    if (!c) return;
    ++qw_glyph_counters.mask_builds;
    c->key = p->key;
    c->dx = b.left - p->x;
    c->dy = b.top - p->y;
    c->width = w;
    c->height = h;
    for (int y = 0; y < h; ++y)
        memcpy(c->pixels + (size_t)y * w,
               ctx->paint_mask + (size_t)(b.top + y) * ctx->width + b.left,
               (size_t)w);
}

/* Light auto-hinting. Pair long, nearly parallel opposite edges, pulling
 * their centre toward a pixel centre. Move both sides together and limit
 * emboldening to a fraction of a pixel to preserve counters. */
static void hint_axis(RasterCtx *ctx, double scale, double offset, int vertical) {
    struct StemEdge { double pos, lo, hi; int forward; } edges[96];
    double shifts[96] = {0};
    size_t n = 0, first = 0;
    double area = 0;
    for (size_t i = 0; i < ctx->path_count; ++i) {
        if (ctx->path[i].move) first = i;
        size_t next = i + 1u;
        if (next == ctx->path_count || ctx->path[next].move) next = first;
        RasterPoint a = ctx->path[i], b = ctx->path[next];
        area += a.x * b.y - b.x * a.y;
        double u = vertical ? a.x : a.y, v = vertical ? b.x : b.y;
        double l = vertical ? a.y : a.x, r = vertical ? b.y : b.x;
        if (n >= 96 || fabs((u - v) * scale) > 0.08 ||
            fabs((l - r) * scale) < 1.2) continue;
        edges[n++] = (struct StemEdge){(u + v) * 0.5 * scale + offset,
                                      fmin(l,r), fmax(l,r), l < r};
    }
    /* TrueType and CFF can use opposite winding conventions. Distinguish
     * a stem from the narrow white gap between two parallel stems. */
    if (area == 0 || n < 2u) return;
    int lower_forward = ((area < 0) == vertical) != (scale < 0);
    for (size_t i = 0; i < n; ++i) {
        if (shifts[i]) continue;
        double width = 1.25;
        size_t best = n;
        for (size_t j = i + 1; j < n; ++j) {
            double gap = fabs(edges[i].pos - edges[j].pos);
            double overlap = fmin(edges[i].hi, edges[j].hi) - fmax(edges[i].lo, edges[j].lo);
            size_t lower = edges[i].pos < edges[j].pos ? i : j;
            if (!shifts[j] && edges[lower].forward == lower_forward &&
                edges[i].forward != edges[j].forward &&
                overlap * fabs(scale) > 1.0 && gap >= 0.15 && gap < width) {
                width = gap;
                best = j;
            }
        }
        if (best == n) continue;
        double mid = (edges[i].pos + edges[best].pos) * 0.5;
        double move = (floor(mid) + 0.5 - mid) * 0.38;
        double grow = copysign(fmax(0, 0.85 - width) * 0.075, edges[i].pos - mid);
        shifts[i] = move + grow;
        shifts[best] = move - grow;
    }
    for (size_t i = 0; i < ctx->path_count; ++i) {
        double *v = vertical ? &ctx->path[i].x : &ctx->path[i].y;
        double u = *v * scale + offset;
        double nearest = 0.35, shift = 0;
        for (size_t j = 0; j < n; ++j) {
            double d = fabs(u - edges[j].pos);
            if (shifts[j] && d < nearest) {
                nearest = d;
                shift = shifts[j];
            }
        }
        *v += shift * (1.0 - nearest / 0.35) * ctx->glyph->hint / scale;
    }
}

QW_PDF_RASTER_LOCAL void qw_glyph_hint(RasterCtx *ctx, const QwPdfRenderMatrix *m) {
    double strength = ctx->glyph->hint;
    if (strength > 0 && ctx->path_count >= 4u) {
        hint_axis(ctx, m->a * ctx->scale,
                  (m->e - ctx->x0) * ctx->scale - ctx->device_offset_x, 1);
        hint_axis(ctx, -m->d * ctx->scale,
                  (ctx->y1 - m->f) * ctx->scale - ctx->device_offset_y, 0);
    }
    if (strength > 0 && strength != ctx->gamma_strength) {
        ctx->gamma_strength = strength;
        for (int i = 0; i < 256; ++i)
            ctx->gamma[i] = (uint8_t)(255.0 * pow(i / 255.0, 1.0 - 0.18 * strength) + 0.5);
    }
}

/* ---- Public glyph-cache controls and statistics ------------------------ */

void qw_pdf_raster_glyph_cache_set_enabled(int enabled) {
    qw_glyph_cache_set_enabled(enabled ? 1 : 0);
}

int qw_pdf_raster_glyph_cache_enabled(void) {
    return qw_glyph_cache_enabled();
}

void qw_pdf_raster_glyph_cache_set_budget(size_t bytes) {
    qw_glyph_cache_set_budget(bytes);
}

void qw_pdf_raster_glyph_cache_clear(void) {
    qw_glyph_cache_release();
}

void qw_pdf_raster_glyph_cache_reset_stats(void) {
    qw_glyph_cache_reset_stats();
}

QwStatus qw_pdf_raster_glyph_cache_stats(
    QwPdfRasterGlyphCacheStats *out) {
    QwGlyphCacheStats internal;
    if (out == NULL || out->struct_size != sizeof(*out)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(&internal, 0, sizeof(internal));
    qw_glyph_cache_stats(&internal);
    memset(out, 0, sizeof(*out));
    out->struct_size = sizeof(*out);
    out->enabled = internal.enabled;
    out->budget_bytes = internal.budget;
    out->used_bytes = internal.bytes;
    out->occupied_bytes = internal.occupied_bytes;
    out->outline_entries = internal.outline_entries;
    out->mask_entries = internal.mask_entries;
    out->outline_hits = internal.outline_hits;
    out->outline_misses = internal.outline_misses;
    out->outline_parses = internal.outline_parses;
    out->mask_hits = internal.mask_hits;
    out->mask_misses = internal.mask_misses;
    out->mask_builds = internal.mask_builds;
    out->evictions = internal.evictions;
    out->outline_replacements = internal.outline_replacements;
    out->mask_replacements = internal.mask_replacements;
    out->clears = internal.clears;
    out->document_changes = internal.doc_changes;
    out->budget_denials = internal.budget_denials;
    return QW_STATUS_OK;
}
