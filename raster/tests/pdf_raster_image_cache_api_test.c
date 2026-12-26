/*
 * Public decoded-image-cache API test. Uses only installed public headers so
 * it runs against both static and shared libraries and exercises the exported
 * controls and statistics without private raster hooks.
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                          \
    do {                                                                   \
        ++checks;                                                          \
        if (!(condition)) {                                                \
            ++failures;                                                    \
            fprintf(stderr, "FAIL: %s\n", message);                        \
        }                                                                  \
    } while (0)

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static uint64_t pixels_fnv(const QwPdfRasterImage *image) {
    uint64_t hash = 1469598103934665603ull;
    size_t i;
    for (i = 0u; i < image->bytes; ++i) {
        hash ^= image->pixels[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static QwStatus render_once(const QwPdfViewDoc *doc, uint64_t *out_hash) {
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwStatus status;
    memset(&options, 0, sizeof(options));
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return status;
    status = qw_pdf_raster_page(doc, 0u, &options, &image);
    if (status == QW_STATUS_OK) *out_hash = pixels_fnv(&image);
    qw_pdf_raster_image_free(&image);
    return status;
}

static int read_stats(QwPdfRasterImageCacheStats *stats) {
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    return qw_pdf_raster_image_cache_stats(stats) == QW_STATUS_OK;
}

typedef struct Worker {
    QwPdfViewDoc *doc;
    uint64_t hash;
    int render;
    int ok;
    atomic_int ready;
    atomic_int go;
} Worker;

/* Handle use is sequential. Only final release may overlap cache metadata
 * operations or a TLS destructor. No worker touches the test counters. */
#if defined(_WIN32)
typedef HANDLE WorkerThread;
static DWORD WINAPI worker_main(LPVOID context) {
#else
typedef pthread_t WorkerThread;
static void *worker_main(void *context) {
#endif
    Worker *w = (Worker *)context;
    QwPdfRasterImageCacheStats stats;
    w->ok = 1;
    if (w->render) {
        qw_pdf_raster_image_cache_set_document_bound(1);
        w->ok = render_once(w->doc, &w->hash) == QW_STATUS_OK &&
                read_stats(&stats) && stats.entry_count == 1u;
    }
    atomic_store(&w->ready, 1);
    while (!atomic_load(&w->go)) {}
    if (!w->render) qw_pdf_view_release(w->doc);
    /* Render workers deliberately exit without clearing their cache. */
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static int start_worker(WorkerThread *thread, Worker *w, QwPdfViewDoc *doc,
                         int render) {
    w->doc = doc;
    w->hash = 0u;
    w->render = render;
    atomic_init(&w->ready, 0);
    atomic_init(&w->go, 0);
#if defined(_WIN32)
    *thread = CreateThread(NULL, 0u, worker_main, w, 0u, NULL);
    if (*thread == NULL) return 0;
#else
    if (pthread_create(thread, NULL, worker_main, w) != 0) return 0;
#endif
    while (!atomic_load(&w->ready)) {}
    return 1;
}

static void join_worker(WorkerThread thread) {
#if defined(_WIN32)
    CHECK(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0,
          "worker finishes");
    CloseHandle(thread);
#else
    CHECK(pthread_join(thread, NULL) == 0, "worker finishes");
#endif
}

static void count_release(void *context) {
    int *count = (int *)context;
    *count += 1;
}

static void check_lifetime(const char *path, uint64_t reference) {
    int i;
    qw_pdf_raster_image_cache_set_document_bound(1);
    CHECK(qw_pdf_view_watch_release(NULL, count_release, NULL) == NULL,
          "null handle rejects an observer");
    qw_pdf_view_unwatch_release(NULL);
    for (i = 0; i < 24; ++i) {
        QwPdfViewDoc *doc = NULL;
        QwPdfViewReleaseWatch *keep, *drop;
        QwPdfRasterImageCacheStats stats;
        WorkerThread thread;
        Worker worker;
        uint64_t hash = 0u;
        int events = 0, render = i % 4 >= 2;
        CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
              "cross-thread fixture opens");
        if (!doc) break;
        CHECK(qw_pdf_view_watch_release(doc, NULL, NULL) == NULL,
              "null callback rejected");
        keep = qw_pdf_view_watch_release(doc, count_release, &events);
        drop = qw_pdf_view_watch_release(doc, count_release, &events);
        CHECK(keep && drop, "independent observers attach");
        CHECK(render_once(doc, &hash) == QW_STATUS_OK && hash == reference,
              "each reopened handle renders the reference pixels");
        qw_pdf_view_unwatch_release(drop);
        if (!start_worker(&thread, &worker, doc, render)) {
            CHECK(0, "worker starts");
            qw_pdf_view_release(doc);
            qw_pdf_view_unwatch_release(keep);
            break;
        }
        atomic_store(&worker.go, 1);
        if (render) {
            if (i % 4 == 2) join_worker(thread);
            qw_pdf_view_release(doc);
            if (i % 4 == 3) join_worker(thread);
            CHECK(worker.ok && worker.hash == reference,
                  "worker renders into an independent thread-local store");
        } else {
            if (i % 4 == 1) {
                /* Race final release with owner-side operations. */
                CHECK(read_stats(&stats), "stats available during release");
                qw_pdf_raster_image_cache_set_budget(1u);
                qw_pdf_raster_image_cache_clear();
                qw_pdf_raster_image_cache_set_budget(0u);
            }
            join_worker(thread);
        }
        qw_pdf_view_unwatch_release(keep);
        CHECK(events == 1, "only the registered observer fired, exactly once");
        CHECK(read_stats(&stats) && stats.entry_count == 0u &&
                  stats.used_bytes == 0u && stats.occupied_bytes == 0u,
              "foreign release or thread exit leaves no decoded store");
    }
    qw_pdf_raster_image_cache_clear();
}

int main(void) {
    QwPdfRasterImageCacheStats stats, warm, base, after;
    QwPdfViewDoc *doc = NULL;
    QwPdfViewDoc *other = NULL;
    char path[1024];
    uint64_t cold_hash = 0u, warm_hash = 0u, pressure_hash = 0u;
    uint64_t off_hash = 0u;

    setvbuf(stderr, NULL, _IONBF, 0);
    CHECK(qw_pdf_view_document_serial(NULL) == 0u,
          "NULL document serial is zero");
    qw_pdf_raster_image_cache_set_enabled(1);
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(qw_pdf_raster_image_cache_enabled() == 1,
          "public enable state is observable");
    CHECK(qw_pdf_raster_image_cache_stats(NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL stats output is rejected");
    memset(&stats, 0, sizeof(stats));
    stats.struct_size = 1u;
    CHECK(qw_pdf_raster_image_cache_stats(&stats) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "wrong struct_size is rejected");
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.entry_count == 0u && stats.used_bytes == 0u &&
              stats.decodes == 0u && stats.hits == 0u &&
              stats.budget_bytes == (size_t)16u * 1024u * 1024u,
          "fresh public cache reports defaults and zero activity");
    CHECK(stats.document_bound == 0 && stats.document_changes == 0u,
          "fresh public cache reports content-addressed mode");

    (void)snprintf(path, sizeof(path), "%s/%s", data_dir(),
                   "image-dct-decode.pdf");
    CHECK(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK &&
              doc != NULL,
          "public fixture opens");
    if (doc == NULL) return 1;
    CHECK(render_once(doc, &cold_hash) == QW_STATUS_OK,
          "cold render succeeds through public API");
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.entry_count >= 1u && stats.used_bytes > 0u &&
              stats.occupied_bytes >= stats.used_bytes &&
              stats.misses >= 1u && stats.decodes >= 1u &&
              stats.stores >= 1u,
          "cold render reports stored entry and decode counters");
    CHECK(render_once(doc, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&warm),
          "warm render succeeds with identical pixels");
    CHECK(warm.hits > stats.hits && warm.decodes == stats.decodes &&
              warm.stores == stats.stores,
          "warm render hits cache without new codec calls");
    qw_pdf_raster_image_cache_set_budget(1u);
    CHECK(read_stats(&stats) && stats.budget_bytes == 1u &&
              stats.entry_count == 0u && stats.used_bytes == 0u &&
              stats.evictions >= 1u,
          "shrinking public budget evicts entries immediately");
    CHECK(render_once(doc, &pressure_hash) == QW_STATUS_OK &&
              pressure_hash == cold_hash && read_stats(&stats) &&
              stats.entry_count == 0u && stats.budget_denials >= 1u &&
              stats.decodes > warm.decodes,
          "oversized decode is one-shot and preserves pixels");
    qw_pdf_raster_image_cache_set_budget(0u);
    CHECK(read_stats(&stats) &&
              stats.budget_bytes == (size_t)16u * 1024u * 1024u,
          "zero budget restores 16 MiB default");
    qw_pdf_raster_image_cache_set_enabled(0);
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(qw_pdf_raster_image_cache_enabled() == 0 && read_stats(&stats) &&
              stats.enabled == 0 && stats.decodes == 0u &&
              stats.stores == 0u && stats.clears == 0u &&
              stats.entry_count == 0u,
          "reset_stats keeps disabled state and clears counters");
    CHECK(render_once(doc, &off_hash) == QW_STATUS_OK &&
              off_hash == cold_hash && read_stats(&stats) &&
              stats.enabled == 0 && stats.entry_count == 0u &&
              stats.stores == 0u && stats.decodes >= 1u,
          "disabled cache decodes per draw without storing and preserves pixels");
    qw_pdf_raster_image_cache_set_enabled(1);
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.decodes == 0u && stats.hits == 0u,
          "reset_stats keeps enabled state");
    /* ---- optional document scope ---- */
    qw_pdf_raster_image_cache_set_document_bound(1);
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.document_bound == 1 && stats.document_changes == 0u &&
              stats.entry_count == 0u && stats.clears == 0u,
          "document-bound mode is reported and toggling it cleared entries");
    CHECK(render_once(doc, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&base) &&
              base.document_bound == 1 && base.document_changes == 0u &&
              base.entry_count >= 1u && base.decodes == 1u &&
              base.stores == 1u,
          "first bounded render stores an entry for its document");
    CHECK(render_once(doc, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&stats) &&
              stats.document_changes == 0u && stats.decodes == base.decodes &&
              stats.hits == base.hits + 1u,
          "the same document reuses its bounded entry");
    (void)snprintf(path, sizeof(path), "%s/%s", data_dir(),
                   "image-dct-decode.pdf");
    CHECK(qw_pdf_view_open_file(path, NULL, &other, NULL) == QW_STATUS_OK &&
              other != NULL && other != doc,
          "a second handle to the same fixture opens");
    if (other != NULL) {
        uint64_t other_hash = 0u;
        CHECK(render_once(other, &other_hash) == QW_STATUS_OK &&
                  other_hash == cold_hash && read_stats(&after) &&
                  after.document_changes == 1u &&
                  after.decodes == base.decodes + 1u &&
                  after.stores == base.stores + 1u &&
                  after.entry_count >= 1u,
              "another document drops bounded entries and decodes again");
        CHECK(render_once(other, &warm_hash) == QW_STATUS_OK &&
                  warm_hash == cold_hash && read_stats(&stats) &&
                  stats.document_changes == 1u &&
                  stats.decodes == after.decodes &&
                  stats.hits == after.hits + 1u,
              "the new document reuses its own bounded entry");
        CHECK(render_once(doc, &warm_hash) == QW_STATUS_OK &&
                  warm_hash == cold_hash && read_stats(&stats) &&
                  stats.document_changes == 2u &&
                  stats.decodes == after.decodes + 1u,
              "switching back is another document change");
        qw_pdf_raster_image_cache_set_document_bound(0);
        CHECK(read_stats(&stats) && stats.document_bound == 0 &&
                  stats.entry_count == 0u && stats.clears >= 1u,
              "turning document scope off clears entries and reports the mode");
        CHECK(render_once(doc, &warm_hash) == QW_STATUS_OK &&
                  warm_hash == cold_hash && read_stats(&base) &&
                  base.document_changes == 2u &&
                  base.stores == stats.stores + 1u,
              "content-addressed mode stores without binding to a document");
        CHECK(render_once(other, &warm_hash) == QW_STATUS_OK &&
                  warm_hash == cold_hash && read_stats(&stats) &&
                  stats.document_changes == 2u &&
                  stats.decodes == base.decodes &&
                  stats.hits == base.hits + 1u,
              "content-addressed mode reuses the entry from another document");
        qw_pdf_view_close(other);
        CHECK(read_stats(&stats) && stats.entry_count > 0u &&
                  stats.used_bytes > 0u,
              "content-addressed entries survive a document close");
    }
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_view_close(doc);
    {
        QwPdfViewDoc *first = NULL, *second = NULL;
        uint64_t first_serial = 0u, hash = 0u;
        qw_pdf_raster_image_cache_set_document_bound(1);
        qw_pdf_raster_image_cache_reset_stats();
        CHECK(qw_pdf_view_open_file(path, NULL, &first, NULL) == QW_STATUS_OK &&
                  first != NULL,
              "serial fixture first handle opens");
        if (first != NULL) {
            first_serial = qw_pdf_view_document_serial(first);
            CHECK(first_serial != 0u, "open handle has a nonzero serial");
            CHECK(render_once(first, &hash) == QW_STATUS_OK &&
                      hash == cold_hash,
                  "first serial-bound render preserves pixels");
            {
                QwPdfViewCancel *cancel = qw_pdf_view_cancel_create();
                QwPdfViewCancel *previous;
                CHECK(cancel != NULL, "cancellation token allocated");
                if (cancel != NULL) {
                    qw_pdf_view_cancel_request(cancel);
                    previous = qw_pdf_view_cancel_enter(cancel);
                    CHECK(render_once(first, &hash) == QW_STATUS_ERR_CANCELLED,
                          "cancelled render reports cancellation");
                    qw_pdf_view_cancel_leave(previous);
                    qw_pdf_view_cancel_destroy(cancel);
                    CHECK(render_once(first, &hash) == QW_STATUS_OK &&
                              hash == cold_hash,
                          "cache remains usable after cancellation");
                }
            }
            qw_pdf_view_retain(first);
            qw_pdf_view_close(first);
            CHECK(read_stats(&stats) && stats.entry_count > 0u,
                  "non-final close preserves the live binding");
            qw_pdf_view_release(first);
            CHECK(read_stats(&stats) && stats.entry_count == 0u &&
                      stats.used_bytes == 0u && stats.occupied_bytes == 0u,
                  "final release reclaims the bound store before any redraw");
            CHECK(qw_pdf_view_open_file(path, NULL, &second, NULL) ==
                          QW_STATUS_OK &&
                      second != NULL,
                  "reopened fixture handle opens");
            if (second != NULL) {
                CHECK(qw_pdf_view_document_serial(second) != 0u &&
                          qw_pdf_view_document_serial(second) != first_serial,
                      "reopened handle receives a fresh serial");
                CHECK(render_once(second, &hash) == QW_STATUS_OK &&
                          hash == cold_hash && read_stats(&stats) &&
                          stats.document_bound == 1 &&
                          stats.document_changes >= 1u,
                      "serial change drops bounded entries even if the address is reused");
                qw_pdf_view_close(second);
            }
        }
    }
    check_lifetime(path, cold_hash);
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_image_cache_api_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_raster_image_cache_api_test: %d checks passed\n", checks);
    return 0;
}
