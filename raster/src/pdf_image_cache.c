/*
 * Thread-local decoded image cache for raster image draws.
 *
 * JPEG, JP2 and JBIG2 decoding is independent of placement and compositing,
 * so repeated draws of the same compressed payload can reuse one decoded
 * buffer. The cache never keys on a PDF object name, pointer or document
 * identity: it hashes the compressed bytes and confirms them byte-for-byte,
 * together with codec kind and declared dimensions. It therefore survives
 * display-list rebuilds and page renders on the same thread without retaining
 * any borrowed pointer.
 *
 * Entries retain an exact copy of the compressed bytes and the decoded
 * samples. A bounded byte budget counts both and evicts least-recently-used
 * entries. Oversized or budget-denied decodes are still returned to the
 * caller for that draw, owned by the caller until qw_image_decode_release().
 */
#include <stdatomic.h>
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

#include "quirewise/jbig2/jbig2.h"
#include "quirewise/jp2/jp2.h"
#include "quirewise/jpeg/jpeg.h"

#include "pdf_raster_private.h"

#define QW_IMAGE_CACHE_SLOTS 64u
#define QW_IMAGE_CACHE_BUDGET ((size_t)16u * 1024u * 1024u)

enum {
    QW_IMAGE_KIND_JPEG = 1,
    QW_IMAGE_KIND_JP2 = 2,
    QW_IMAGE_KIND_JBIG2 = 3
};

typedef struct ImageCacheEntry {
    int used;
    int kind;
    uint64_t hash;
    uint32_t declared_width;
    uint32_t declared_height;
    uint8_t *source;
    size_t source_size;
    uint8_t *data;
    size_t data_size;
    uint32_t width;
    uint32_t height;
    size_t components;
    size_t stride;
    int rgba;
    uint64_t stamp;
} ImageCacheEntry;

typedef struct ImageCacheStore {
    ImageCacheEntry entries[QW_IMAGE_CACHE_SLOTS];
    size_t used_count;
    size_t bytes;
    uint64_t clock;
    size_t doc_pages;
    size_t arena_high;
    int lock_state;
    int has_doc;
} ImageCacheStore;

/* Only the thread-local slot outlives final document release. The watch
 * owns no document reference. Its callback can run on a different thread. */
typedef struct ImageCacheSlot {
    ImageCacheStore *store;
    QwPdfViewReleaseWatch *watch;
    uint64_t serial;
    atomic_int busy;
} ImageCacheSlot;

typedef struct ImageCacheCounters {
    uint64_t hits;
    uint64_t misses;
    uint64_t decodes;
    uint64_t decode_errors;
    uint64_t stores;
    uint64_t evictions;
    uint64_t budget_denials;
    uint64_t clears;
    uint64_t doc_changes;
    size_t budget;
    int document_bound;
    int disabled;
} ImageCacheCounters;

#if defined(_MSC_VER)
#define QW_IMAGE_CACHE_TLS __declspec(thread)
#else
#define QW_IMAGE_CACHE_TLS _Thread_local
#endif

static QW_IMAGE_CACHE_TLS ImageCacheCounters qw_image_counters;

static size_t image_cache_budget(void) {
    return qw_image_counters.budget == 0u ? QW_IMAGE_CACHE_BUDGET
                                         : qw_image_counters.budget;
}

static void image_release_data(int kind, uint8_t *data) {
    if (data == NULL) return;
    if (kind == QW_IMAGE_KIND_JPEG) {
        qwjpeg_free(data);
    } else if (kind == QW_IMAGE_KIND_JP2) {
        QwPageImage image;
        memset(&image, 0, sizeof(image));
        image.data = data;
        qwjp2_free(&image);
    } else {
        free(data);
    }
}

static void image_entry_clear(ImageCacheEntry *entry) {
    if (entry == NULL || !entry->used) return;
    free(entry->source);
    image_release_data(entry->kind, entry->data);
    memset(entry, 0, sizeof(*entry));
}

static void image_store_clear(ImageCacheStore *store) {
    size_t i;
    if (store == NULL) return;
    for (i = 0u; i < QW_IMAGE_CACHE_SLOTS; ++i) {
        image_entry_clear(&store->entries[i]);
    }
    store->used_count = 0u;
    store->bytes = 0u;
    store->clock = 0u;
}

static void image_store_destroy(ImageCacheStore *store) {
    if (store == NULL) return;
    image_store_clear(store);
    free(store);
}

/* Stats and budget changes have no live document reference. Serialize
 * them with final release, never with the ordinary decode/hit path. */
static void image_slot_enter(ImageCacheSlot *slot) {
    while (atomic_exchange_explicit(&slot->busy, 1, memory_order_acquire)) {}
}

static void image_slot_leave(ImageCacheSlot *slot) {
    atomic_store_explicit(&slot->busy, 0, memory_order_release);
}

static void image_document_released(void *context) {
    ImageCacheSlot *slot = (ImageCacheSlot *)context;
    ImageCacheStore *store;
    image_slot_enter(slot);
    store = slot->store;
    slot->store = NULL;
    image_slot_leave(slot);
    image_store_destroy(store);
}

static void image_slot_reset(ImageCacheSlot *slot) {
    /* Unwatch waits for any running callback. Do not hold the slot lock. */
    qw_pdf_view_unwatch_release(slot->watch);
    slot->watch = NULL;
    slot->serial = 0u;
    image_store_destroy(slot->store);
    slot->store = NULL;
}

static void image_slot_destroy(ImageCacheSlot *slot) {
    if (slot == NULL) return;
    image_slot_reset(slot);
    free(slot);
}

#if defined(_WIN32)
static DWORD image_tls_key = FLS_OUT_OF_INDEXES;
static INIT_ONCE image_tls_once = INIT_ONCE_STATIC_INIT;

static VOID WINAPI image_tls_destroy(PVOID data) {
    image_slot_destroy((ImageCacheSlot *)data);
}

static BOOL CALLBACK image_tls_init(PINIT_ONCE once, PVOID param,
                                    PVOID *context) {
    (void)once;
    (void)param;
    (void)context;
    image_tls_key = FlsAlloc(image_tls_destroy);
    return image_tls_key != FLS_OUT_OF_INDEXES;
}

static ImageCacheSlot *image_tls_slot_get(void) {
    if (!InitOnceExecuteOnce(&image_tls_once, image_tls_init, NULL, NULL) ||
        image_tls_key == FLS_OUT_OF_INDEXES) {
        return NULL;
    }
    return (ImageCacheSlot *)FlsGetValue(image_tls_key);
}

static int image_tls_slot_set(ImageCacheSlot *slot) {
    if (!InitOnceExecuteOnce(&image_tls_once, image_tls_init, NULL, NULL) ||
        image_tls_key == FLS_OUT_OF_INDEXES) {
        return 0;
    }
    return FlsSetValue(image_tls_key, slot) ? 1 : 0;
}
#else
static pthread_key_t image_tls_key;
static pthread_once_t image_tls_once = PTHREAD_ONCE_INIT;
static int image_tls_ready;

static void image_tls_destroy(void *data) {
    image_slot_destroy((ImageCacheSlot *)data);
}

static void image_tls_init(void) {
    image_tls_ready =
        pthread_key_create(&image_tls_key, image_tls_destroy) == 0 ? 1 : 0;
}

static ImageCacheSlot *image_tls_slot_get(void) {
    (void)pthread_once(&image_tls_once, image_tls_init);
    if (!image_tls_ready) return NULL;
    return (ImageCacheSlot *)pthread_getspecific(image_tls_key);
}

static int image_tls_slot_set(ImageCacheSlot *slot) {
    (void)pthread_once(&image_tls_once, image_tls_init);
    if (!image_tls_ready) return 0;
    return pthread_setspecific(image_tls_key, slot) == 0 ? 1 : 0;
}
#endif

static ImageCacheStore *image_store_get(const QwPdfViewDoc *doc) {
    ImageCacheSlot *slot;
    uint64_t serial = qw_image_counters.document_bound
                          ? qw_pdf_view_document_serial(doc) : 0u;
    if (qw_image_counters.document_bound && serial == 0u) return NULL;
    slot = image_tls_slot_get();
    if (slot == NULL) {
        slot = (ImageCacheSlot *)calloc(1u, sizeof(*slot));
        if (slot == NULL) return NULL;
        atomic_init(&slot->busy, 0);
        if (!image_tls_slot_set(slot)) {
            free(slot);
            return NULL;
        }
    }
    /* The caller holds a live reference to doc for the entire draw. On a
     * switch, detach the old watch before touching its store. If tracking
     * fails the caller uses a one-shot decode, never an unbound entry. */
    if (slot->serial != serial) {
        if (slot->serial != 0u) ++qw_image_counters.doc_changes;
        image_slot_reset(slot);
        slot->watch = qw_pdf_view_watch_release(doc, image_document_released,
                                                slot);
        if (slot->watch == NULL) return NULL;
        slot->serial = serial;
    }
    if (slot->store == NULL)
        slot->store = (ImageCacheStore *)calloc(1u, sizeof(*slot->store));
    return slot->store;
}

/*
 * Optional document scope (qw_pdf_raster_image_cache_set_document_bound).
 * While enabled, entries are only reused for the document that stored them:
 * the calling thread observes the handle, page count, arena high-water mark
 * (unlock/rebuild growth) and lock state exactly like the glyph cache; any
 * change drops every entry and counts a document change. With the scope off
 * (the default) the cache stays content-addressed across documents.
 */
static void image_store_bind_document(ImageCacheStore *store,
                                      const QwPdfViewDoc *doc) {
    size_t arena;
    if (!qw_image_counters.document_bound || doc == NULL) return;
    arena = qw_pdf_view_document_bytes(doc);
    if (!store->has_doc) {
        store->doc_pages = qw_pdf_view_page_count(doc);
        store->arena_high = arena;
        store->lock_state = (int)qw_pdf_view_lock_state(doc);
        store->has_doc = 1;
        return;
    }
    if (arena < store->arena_high ||
        store->doc_pages != qw_pdf_view_page_count(doc) ||
        store->lock_state != (int)qw_pdf_view_lock_state(doc)) {
        image_store_clear(store);
        store->doc_pages = qw_pdf_view_page_count(doc);
        store->arena_high = arena;
        store->lock_state = (int)qw_pdf_view_lock_state(doc);
        ++qw_image_counters.doc_changes;
    } else if (arena > store->arena_high) {
        store->arena_high = arena;
    }
}

static uint64_t image_cache_hash(int kind, uint32_t width, uint32_t height,
                                 const uint8_t *data, size_t size) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    for (i = 0u; i < size; ++i) {
        h ^= (uint64_t)data[i];
        h *= UINT64_C(1099511628211);
    }
    h ^= (uint64_t)(unsigned)kind;
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)width;
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)height;
    h *= UINT64_C(1099511628211);
    h ^= (uint64_t)size;
    h *= UINT64_C(1099511628211);
    return h;
}

static ImageCacheEntry *image_store_find(ImageCacheStore *store, int kind,
                                         uint32_t width, uint32_t height,
                                         const uint8_t *data, size_t size,
                                         uint64_t hash) {
    size_t i;
    for (i = 0u; i < QW_IMAGE_CACHE_SLOTS; ++i) {
        ImageCacheEntry *entry = &store->entries[i];
        if (!entry->used || entry->kind != kind || entry->hash != hash ||
            entry->declared_width != width ||
            entry->declared_height != height ||
            entry->source_size != size) {
            continue;
        }
        if (memcmp(entry->source, data, size) == 0) {
            entry->stamp = ++store->clock;
            return entry;
        }
    }
    return NULL;
}

static void image_store_evict_one(ImageCacheStore *store) {
    ImageCacheEntry *oldest = NULL;
    size_t i;
    for (i = 0u; i < QW_IMAGE_CACHE_SLOTS; ++i) {
        ImageCacheEntry *entry = &store->entries[i];
        if (!entry->used) continue;
        if (oldest == NULL || entry->stamp < oldest->stamp) oldest = entry;
    }
    if (oldest == NULL) return;
    store->bytes -= oldest->source_size + oldest->data_size;
    --store->used_count;
    image_entry_clear(oldest);
    ++qw_image_counters.evictions;
}

static int image_store_insert(ImageCacheStore *store, int kind,
                              const QwPdfRenderImageEntry *entry,
                              RasterDecodedImage *decoded) {
    size_t budget = image_cache_budget();
    size_t charge = entry->size + decoded->data_size;
    uint8_t *source;
    size_t i;
    if (charge > budget) {
        ++qw_image_counters.budget_denials;
        return 0;
    }
    source = (uint8_t *)malloc(entry->size);
    if (source == NULL) return 0;
    memcpy(source, entry->data, entry->size);
    while (store->used_count >= QW_IMAGE_CACHE_SLOTS ||
           store->bytes + charge > budget) {
        size_t before = store->used_count;
        image_store_evict_one(store);
        if (store->used_count == before) {
            free(source);
            ++qw_image_counters.budget_denials;
            return 0;
        }
    }
    for (i = 0u; i < QW_IMAGE_CACHE_SLOTS; ++i) {
        ImageCacheEntry *slot = &store->entries[i];
        if (slot->used) continue;
        memset(slot, 0, sizeof(*slot));
        slot->used = 1;
        slot->kind = kind;
        slot->hash = image_cache_hash(kind, entry->width, entry->height,
                                      entry->data, entry->size);
        slot->declared_width = entry->width;
        slot->declared_height = entry->height;
        slot->source = source;
        slot->source_size = entry->size;
        slot->data = decoded->data;
        slot->data_size = decoded->data_size;
        slot->width = decoded->width;
        slot->height = decoded->height;
        slot->components = decoded->components;
        slot->stride = decoded->stride;
        slot->rgba = decoded->rgba;
        slot->stamp = ++store->clock;
        ++store->used_count;
        store->bytes += charge;
        ++qw_image_counters.stores;
        decoded->cached = 1;
        decoded->owned = 0;
        return 1;
    }
    free(source);
    return 0;
}

static int image_decode(const QwPdfRenderImageEntry *entry, int kind,
                        RasterDecodedImage *out) {
    memset(out, 0, sizeof(*out));
    out->kind = kind;
    out->owned = 1;
    if (kind == QW_IMAGE_KIND_JPEG) {
        uint8_t *pixels = NULL;
        uint32_t width = 0u, height = 0u;
        ++qw_image_counters.decodes;
        if (qwjpeg_decode_rgb8(entry->data, entry->size, &pixels, &width,
                               &height) != QW_STATUS_OK) {
            ++qw_image_counters.decode_errors;
            return 0;
        }
        out->data = pixels;
        out->data_size = (size_t)width * (size_t)height * 3u;
        out->width = width;
        out->height = height;
        out->components = 3u;
        return 1;
    }
    if (kind == QW_IMAGE_KIND_JP2) {
        QwPageImage image;
        memset(&image, 0, sizeof(image));
        ++qw_image_counters.decodes;
        if (qwjp2_decode(entry->data, entry->size, &image) != QW_STATUS_OK) {
            ++qw_image_counters.decode_errors;
            return 0;
        }
        if (image.kind == QW_PAGE_IMAGE_RGBA32) {
            out->components = 4u;
            out->rgba = 1;
        } else if (image.kind == QW_PAGE_IMAGE_RGB24) {
            out->components = 3u;
        } else if (image.kind == QW_PAGE_IMAGE_GRAY8) {
            out->components = 1u;
        } else {
            qwjp2_free(&image);
            ++qw_image_counters.decode_errors;
            return 0;
        }
        out->data = (uint8_t *)image.data;
        out->data_size = image.size;
        out->width = image.width;
        out->height = image.height;
        return 1;
    }
    {
        size_t stride;
        size_t capacity;
        uint8_t *bilevel;
        if (entry->width > 262144u || entry->height > 262144u ||
            entry->width > (size_t)268435456u / entry->height) {
            ++qw_image_counters.decode_errors;
            return 0;
        }
        stride = qwjbig2_row_bytes(entry->width);
        capacity = stride * entry->height;
        bilevel = (uint8_t *)malloc(capacity);
        if (bilevel == NULL) {
            ++qw_image_counters.decode_errors;
            return 0;
        }
        ++qw_image_counters.decodes;
        if (qwjbig2_decode(entry->data, entry->size, entry->width,
                           entry->height, bilevel, capacity, NULL,
                           NULL) != QW_STATUS_OK) {
            free(bilevel);
            ++qw_image_counters.decode_errors;
            return 0;
        }
        out->data = bilevel;
        out->data_size = capacity;
        out->width = entry->width;
        out->height = entry->height;
        out->components = 1u;
        out->stride = stride;
        return 1;
    }
}

QW_PDF_RASTER_LOCAL int qw_image_decode_acquire(
    const QwPdfViewDoc *doc, const QwPdfRenderImageEntry *entry,
    RasterDecodedImage *out_image) {
    int kind;
    ImageCacheStore *store = NULL;
    ImageCacheEntry *found;
    uint64_t hash;
    if (entry == NULL || out_image == NULL || entry->data == NULL ||
        entry->size == 0u || entry->width == 0u || entry->height == 0u ||
        entry->media_type == NULL) {
        return 0;
    }
    if (strcmp(entry->media_type, "image/jpeg") == 0) {
        kind = QW_IMAGE_KIND_JPEG;
    } else if (strcmp(entry->media_type, "image/jp2") == 0) {
        kind = QW_IMAGE_KIND_JP2;
    } else if (strcmp(entry->media_type, "image/jbig2") == 0) {
        kind = QW_IMAGE_KIND_JBIG2;
    } else {
        return 0;
    }
    if (qw_image_counters.disabled) {
        ++qw_image_counters.misses;
        return image_decode(entry, kind, out_image);
    }
    store = image_store_get(doc);
    if (store == NULL) {
        ++qw_image_counters.misses;
        return image_decode(entry, kind, out_image);
    }
    image_store_bind_document(store, doc);
    hash = image_cache_hash(kind, entry->width, entry->height, entry->data,
                            entry->size);
    found = image_store_find(store, kind, entry->width, entry->height,
                             entry->data, entry->size, hash);
    if (found != NULL) {
        ++qw_image_counters.hits;
        memset(out_image, 0, sizeof(*out_image));
        out_image->data = found->data;
        out_image->data_size = found->data_size;
        out_image->width = found->width;
        out_image->height = found->height;
        out_image->components = found->components;
        out_image->stride = found->stride;
        out_image->rgba = found->rgba;
        out_image->kind = found->kind;
        out_image->cached = 1;
        return 1;
    }
    ++qw_image_counters.misses;
    if (!image_decode(entry, kind, out_image)) return 0;
    if (image_store_insert(store, kind, entry, out_image)) return 1;
    return 1;
}

QW_PDF_RASTER_LOCAL void qw_image_decode_release(RasterDecodedImage *image) {
    if (image == NULL || !image->owned) return;
    image_release_data(image->kind, image->data);
    memset(image, 0, sizeof(*image));
}

QW_PDF_RASTER_LOCAL void qw_image_cache_release(void) {
    ImageCacheSlot *slot = image_tls_slot_get();
    if (slot != NULL) {
        if (image_tls_slot_set(NULL)) image_slot_destroy(slot);
        else image_slot_reset(slot);
        ++qw_image_counters.clears;
    }
}

QW_PDF_RASTER_LOCAL void qw_image_cache_set_enabled(int enabled) {
    if (enabled) {
        qw_image_counters.disabled = 0;
    } else {
        qw_image_counters.disabled = 1;
        qw_image_cache_release();
    }
}

QW_PDF_RASTER_LOCAL int qw_image_cache_enabled(void) {
    return !qw_image_counters.disabled;
}

QW_PDF_RASTER_LOCAL void qw_image_cache_set_budget(size_t bytes) {
    ImageCacheSlot *slot;
    ImageCacheStore *store;
    size_t budget = bytes == 0u ? QW_IMAGE_CACHE_BUDGET : bytes;
    qw_image_counters.budget = budget;
    slot = image_tls_slot_get();
    if (slot == NULL) return;
    image_slot_enter(slot);
    store = slot->store;
    while (store != NULL && store->bytes > budget) {
        size_t before = store->used_count;
        image_store_evict_one(store);
        if (store->used_count == before) break;
    }
    image_slot_leave(slot);
}

QW_PDF_RASTER_LOCAL void qw_image_cache_set_document_bound(int enabled) {
    int bound = enabled ? 1 : 0;
    if (qw_image_counters.document_bound != bound) {
        qw_image_counters.document_bound = bound;
        qw_image_cache_release();
    }
}

QW_PDF_RASTER_LOCAL void qw_image_cache_reset_stats(void) {
    int disabled = qw_image_counters.disabled;
    size_t budget = qw_image_counters.budget;
    int document_bound = qw_image_counters.document_bound;
    memset(&qw_image_counters, 0, sizeof(qw_image_counters));
    qw_image_counters.disabled = disabled;
    qw_image_counters.budget = budget;
    qw_image_counters.document_bound = document_bound;
}

QW_PDF_RASTER_LOCAL void qw_image_cache_stats(QwImageDecodeStats *out) {
    ImageCacheSlot *slot;
    ImageCacheStore *store;
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    out->hits = qw_image_counters.hits;
    out->misses = qw_image_counters.misses;
    out->decodes = qw_image_counters.decodes;
    out->decode_errors = qw_image_counters.decode_errors;
    out->stores = qw_image_counters.stores;
    out->evictions = qw_image_counters.evictions;
    out->budget_denials = qw_image_counters.budget_denials;
    out->clears = qw_image_counters.clears;
    out->doc_changes = qw_image_counters.doc_changes;
    out->document_bound = qw_image_counters.document_bound;
    out->enabled = qw_image_counters.disabled ? 0 : 1;
    out->budget = image_cache_budget();
    slot = image_tls_slot_get();
    if (slot == NULL) return;
    image_slot_enter(slot);
    store = slot->store;
    if (store != NULL) {
        out->entries = store->used_count;
        out->bytes = store->bytes;
        out->occupied_bytes = store->bytes + sizeof(*store);
    }
    image_slot_leave(slot);
}

QW_API void qw_pdf_raster_image_cache_set_enabled(int enabled) {
    qw_image_cache_set_enabled(enabled != 0);
}

QW_API int qw_pdf_raster_image_cache_enabled(void) {
    return qw_image_cache_enabled();
}

QW_API void qw_pdf_raster_image_cache_set_budget(size_t bytes) {
    qw_image_cache_set_budget(bytes);
}

QW_API void qw_pdf_raster_image_cache_set_document_bound(int enabled) {
    qw_image_cache_set_document_bound(enabled != 0);
}

QW_API void qw_pdf_raster_image_cache_clear(void) {
    qw_image_cache_release();
}

QW_API void qw_pdf_raster_image_cache_reset_stats(void) {
    qw_image_cache_reset_stats();
}

QW_API QwStatus qw_pdf_raster_image_cache_stats(
    QwPdfRasterImageCacheStats *out) {
    QwImageDecodeStats stats;
    if (out == NULL) return QW_STATUS_ERR_INVALID_ARGUMENT;
    if (out->struct_size != sizeof(*out)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    qw_image_cache_stats(&stats);
    memset(out, 0, sizeof(*out));
    out->struct_size = sizeof(*out);
    out->enabled = stats.enabled;
    out->budget_bytes = stats.budget;
    out->used_bytes = stats.bytes;
    out->occupied_bytes = stats.occupied_bytes;
    out->entry_count = stats.entries;
    out->hits = stats.hits;
    out->misses = stats.misses;
    out->decodes = stats.decodes;
    out->decode_errors = stats.decode_errors;
    out->stores = stats.stores;
    out->evictions = stats.evictions;
    out->budget_denials = stats.budget_denials;
    out->clears = stats.clears;
    out->document_changes = stats.doc_changes;
    out->document_bound = stats.document_bound;
    return QW_STATUS_OK;
}
