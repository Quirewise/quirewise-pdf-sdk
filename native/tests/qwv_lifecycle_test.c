/*
 * qwv ABI 3 lifecycle and pressure test (public API only).
 *
 * Covers the handle-level paths that wrap the view/raster caches:
 *   - repeated open -> render -> close cycles with handle/memory ceilings;
 *   - unlock/rebuild on an encrypted document (locked fails closed, wrong
 *     password rejects, correct password rebuilds and pixels match);
 *   - pixel-budget failure and truncated render followed by a clean render;
 *   - pre-cancel and in-progress cancel followed by a clean render;
 *   - two independent handles rendering concurrently in two threads.
 *
 * QW_PDF_VIEW_DATA_DIR and QW_PDF_RASTER_DATA_DIR are set by CTest.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <dirent.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif

#include "quirewise/qwv.h"

#define HANDLE_ALLOWANCE 2
#define MEMORY_ALLOWANCE_KB (24L * 1024L)

static int checks;
static int failures;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "qwv_lifecycle_test: FAIL: %s\n", message);
    }
}

static const char *view_data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : "view/tests/data/pdf";
}

static const char *raster_data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static long sample_handles(void) {
#if defined(_WIN32)
    DWORD count = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count)) return -1;
    return (long)count;
#else
    DIR *dir = opendir("/proc/self/fd");
    long count = 0;
    struct dirent *entry;
    if (dir == NULL) return -1;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 &&
            strcmp(entry->d_name, "..") != 0) ++count;
    }
    closedir(dir);
    return count;
#endif
}

static void sample_memory(long *rss_kb, long *peak_kb) {
    *rss_kb = -1;
    *peak_kb = -1;
#if defined(_WIN32)
    {
        PROCESS_MEMORY_COUNTERS_EX counters;
        memset(&counters, 0, sizeof(counters));
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(GetCurrentProcess(),
                                 (PROCESS_MEMORY_COUNTERS *)&counters,
                                 sizeof(counters))) {
            *rss_kb = (long)(counters.WorkingSetSize / 1024u);
            *peak_kb = (long)(counters.PeakWorkingSetSize / 1024u);
        }
    }
#else
    {
        FILE *file = fopen("/proc/self/status", "r");
        char line[256];
        if (file != NULL) {
            while (fgets(line, sizeof(line), file) != NULL) {
                long value;
                if (sscanf(line, "VmRSS: %ld kB", &value) == 1) *rss_kb = value;
                if (sscanf(line, "VmHWM: %ld kB", &value) == 1) *peak_kb = value;
            }
            fclose(file);
        }
    }
#endif
}

static uint64_t pixels_fnv(const QwvRasterReport *report) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    if (report == NULL || report->pixels == NULL) return 0u;
    for (i = 0u; i < report->bytes; ++i) {
        h ^= (uint64_t)report->pixels[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static double now_ms(void) {
#if defined(_WIN32)
    LARGE_INTEGER frequency, counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart * 1000.0 / (double)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

static void init_request(QwvRasterRequest *request, double scale,
                         size_t max_pixels) {
    memset(request, 0, sizeof(*request));
    request->struct_size = sizeof(*request);
    request->abi_version = QWV_ABI_VERSION;
    request->purpose = QWV_RASTER_PURPOSE_VIEW;
    request->scale = scale;
    request->max_pixels = max_pixels;
}

static void init_report(QwvRasterReport *report) {
    memset(report, 0, sizeof(*report));
    report->struct_size = sizeof(*report);
    report->abi_version = QWV_ABI_VERSION;
}

static int open_doc(const char *path, const char *password, void **out_doc) {
    QwvOpenOptions options;
    int status;
    qwv_open_options_init(&options);
    options.password = password;
    status = qwv_open_document(path, &options, out_doc);
    return status;
}

static int paint(void *doc, double scale, QwvRasterReport *report) {
    QwvRasterRequest request;
    init_request(&request, scale, 0u);
    init_report(report);
    return qwv_raster(doc, 0u, &request, report);
}

/* Repeated open/render/close, including a warm second render per handle. */
static void test_reopen_cycles(void) {
    char path[1024];
    QwvRasterReport reference = {0};
    uint64_t reference_hash;
    long handles0, handles1, start_rss, end_rss, peak;
    int round;
    void *doc = NULL;

    printf("case: reopen cycles\n");
    snprintf(path, sizeof(path), "%s/glyph-winding.pdf", raster_data_dir());
    check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
          "reopen reference opens");
    if (doc == NULL) return;
    check(paint(doc, 4.0, &reference) == QWV_STATUS_OK, "reopen reference render");
    reference_hash = pixels_fnv(&reference);
    qwv_raster_free(&reference);
    qwv_close(doc);

    for (round = 0; round < 8; ++round) {
        QwvRasterReport cold = {0}, warm = {0};
        check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
              "reopen opens");
        if (doc == NULL) continue;
        check(paint(doc, 4.0, &cold) == QWV_STATUS_OK &&
                  pixels_fnv(&cold) == reference_hash,
              "reopen cold pixels match the reference");
        check(paint(doc, 4.0, &warm) == QWV_STATUS_OK &&
                  pixels_fnv(&warm) == reference_hash,
              "reopen warm pixels match the reference");
        qwv_raster_free(&cold);
        qwv_raster_free(&warm);
        qwv_close(doc);
    }
    handles0 = sample_handles();
    sample_memory(&start_rss, &peak);
    for (round = 0; round < 40; ++round) {
        QwvRasterReport image = {0};
        check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
              "stress opens");
        if (doc == NULL) continue;
        check(paint(doc, 4.0, &image) == QWV_STATUS_OK &&
                  pixels_fnv(&image) == reference_hash,
              "stress pixels match the reference");
        qwv_raster_free(&image);
        qwv_close(doc);
    }
    handles1 = sample_handles();
    sample_memory(&end_rss, &peak);
    check(handles0 < 0 || handles1 < 0 ||
              handles1 - handles0 <= HANDLE_ALLOWANCE,
          "handle count does not grow with open/close cycles");
    check(start_rss < 0 || end_rss < 0 ||
              end_rss - start_rss <= MEMORY_ALLOWANCE_KB,
          "resident memory does not grow with open/close cycles");
    printf("reopen handles=%ld->%ld rss_kb=%ld->%ld\n", handles0, handles1,
           start_rss, end_rss);
}

/* Locked -> wrong password -> correct unlock -> exact pixels; repeated. */
static void test_unlock_rebuild(void) {
    char path[1024];
    QwvRasterReport reference = {0};
    uint64_t reference_hash;
    long handles0, handles1, start_rss, end_rss, peak;
    int round;
    void *doc = NULL;

    printf("case: unlock rebuild\n");
    snprintf(path, sizeof(path), "%s/encrypted-rc4.pdf", view_data_dir());
    check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
          "encrypted opens");
    if (doc == NULL) return;
    {
        QwvRasterReport locked = {0};
        check(paint(doc, 2.0, &locked) == QWV_STATUS_ERR_SECURITY,
              "locked raster fails closed");
        qwv_raster_free(&locked);
    }
    check(qwv_unlock(doc, "wrong-password") == QWV_STATUS_ERR_SECURITY,
          "wrong password rejects");
    check(qwv_lock_state(doc) != 0, "handle stays locked after wrong password");
    check(qwv_unlock(doc, "secret") == QWV_STATUS_OK, "correct password unlocks");
    check(paint(doc, 2.0, &reference) == QWV_STATUS_OK,
          "unlocked reference render");
    reference_hash = pixels_fnv(&reference);
    qwv_raster_free(&reference);
    qwv_close(doc);

    handles0 = sample_handles();
    sample_memory(&start_rss, &peak);
    for (round = 0; round < 20; ++round) {
        QwvRasterReport image = {0};
        check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
              "encrypted reopen");
        if (doc == NULL) continue;
        check(paint(doc, 2.0, &image) == QWV_STATUS_ERR_SECURITY,
              "locked reopen fails closed");
        qwv_raster_free(&image);
        check(qwv_unlock(doc, "secret") == QWV_STATUS_OK, "reopen unlocks");
        check(paint(doc, 2.0, &image) == QWV_STATUS_OK, "reopen unlocked render");
        check(pixels_fnv(&image) == reference_hash,
              "unlock rebuild reproduces reference pixels");
        qwv_raster_free(&image);
        qwv_close(doc);
    }
    handles1 = sample_handles();
    sample_memory(&end_rss, &peak);
    check(handles0 < 0 || handles1 < 0 ||
              handles1 - handles0 <= HANDLE_ALLOWANCE,
          "unlock cycles do not leak handles");
    check(start_rss < 0 || end_rss < 0 ||
              end_rss - start_rss <= MEMORY_ALLOWANCE_KB,
          "unlock cycles do not grow resident memory");
    printf("unlock handles=%ld->%ld rss_kb=%ld->%ld\n", handles0, handles1,
           start_rss, end_rss);
}

/* Pixel budget failure, truncated render, then a clean render. */
static void test_pixel_budget(void) {
    char path[1024];
    void *doc = NULL;
    QwvRasterRequest request;
    QwvRasterReport reference = {0}, tight = {0}, truncated = {0}, again = {0};
    uint64_t reference_hash;
    int round;

    printf("case: pixel budget\n");
    snprintf(path, sizeof(path), "%s/text-type0-cff.pdf", raster_data_dir());
    check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
          "budget fixture opens");
    if (doc == NULL) return;
    check(paint(doc, 4.0, &reference) == QWV_STATUS_OK, "budget reference");
    reference_hash = pixels_fnv(&reference);

    for (round = 0; round < 5; ++round) {
        init_request(&request, 4.0, 2048u);
        init_report(&tight);
        check(qwv_raster(doc, 0u, &request, &tight) ==
                  QWV_STATUS_ERR_RESOURCE_LIMIT,
              "tight budget fails");
        check(tight.pixels == NULL, "failed budget allocates no pixels");
        qwv_raster_free(&tight);

        init_request(&request, 4.0, 2048u);
        request.flags = QWV_RASTER_FLAG_ALLOW_TRUNCATED;
        init_report(&truncated);
        check(qwv_raster(doc, 0u, &request, &truncated) == QWV_STATUS_OK,
              "truncated render succeeds");
        check((truncated.flags & QWV_RASTER_REPORT_FLAG_TRUNCATED) != 0u,
              "truncated render reports truncation");
        check(truncated.bytes <= 2048u * 4u, "truncated render respects budget");
        qwv_raster_free(&truncated);

        check(paint(doc, 4.0, &again) == QWV_STATUS_OK,
              "clean render after budget failures");
        check(pixels_fnv(&again) == reference_hash,
              "budget failures do not change later pixels");
        qwv_raster_free(&again);
    }
    qwv_raster_free(&reference);
    qwv_close(doc);
}

typedef struct CancelState {
    uint64_t operation;
    int delay_ms;
    int result;
} CancelState;

#if defined(_WIN32)
static DWORD WINAPI cancel_main(LPVOID arg) {
    CancelState *state = (CancelState *)arg;
    Sleep((DWORD)state->delay_ms);
    state->result = qwv_operation_cancel(state->operation);
    return 0;
}
#else
static void *cancel_main(void *arg) {
    CancelState *state = (CancelState *)arg;
    struct timespec ts;
    ts.tv_sec = state->delay_ms / 1000;
    ts.tv_nsec = (long)(state->delay_ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
    state->result = qwv_operation_cancel(state->operation);
    return NULL;
}
#endif

/* Pre-cancel and in-progress cancel; the handle must stay reusable. */
static void test_cancel_reuse(void) {
    char path[1024];
    void *doc = NULL;
    QwvRasterReport reference = {0}, after = {0};
    QwvRasterRequest request;
    uint64_t reference_hash;
    int round;

    printf("case: cancel reuse\n");
    snprintf(path, sizeof(path), "%s/text-type0-cff.pdf", raster_data_dir());
    check(open_doc(path, NULL, &doc) == QWV_STATUS_OK && doc != NULL,
          "cancel fixture opens");
    if (doc == NULL) return;
    check(paint(doc, 4.0, &reference) == QWV_STATUS_OK, "cancel reference");
    reference_hash = pixels_fnv(&reference);

    for (round = 0; round < 4; ++round) {
        uint64_t operation = 0u;
        CancelState state;
        QwvRasterReport cancelled = {0};
        int status;

        /* Pre-cancel. */
        check(qwv_operation_open(&operation) == QWV_STATUS_OK, "operation open");
        check(qwv_operation_cancel(operation) == QWV_CANCEL_ACCEPTED,
              "pre-cancel accepted");
        init_request(&request, 4.0, 0u);
        request.operation_id = operation;
        init_report(&cancelled);
        check(qwv_raster(doc, 0u, &request, &cancelled) ==
                  QWV_STATUS_ERR_CANCELLED,
              "pre-cancel returns cancelled");
        check(cancelled.pixels == NULL, "pre-cancel leaves no pixels");
        qwv_raster_free(&cancelled);
        check(qwv_operation_release(operation) == QWV_RELEASE_DONE,
              "pre-cancel operation release");

        /* In-progress cancel on a heavier render. */
        check(qwv_operation_open(&operation) == QWV_STATUS_OK,
              "operation open 2");
        state.operation = operation;
        state.delay_ms = 1;
        state.result = -1;
        init_request(&request, 24.0, 0u);
        request.operation_id = operation;
        init_report(&cancelled);
#if defined(_WIN32)
        {
            HANDLE thread = CreateThread(NULL, 0, cancel_main, &state, 0, NULL);
            status = qwv_raster(doc, 0u, &request, &cancelled);
            if (thread != NULL) {
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
            }
        }
#else
        {
            pthread_t thread;
            if (pthread_create(&thread, NULL, cancel_main, &state) == 0) {
                status = qwv_raster(doc, 0u, &request, &cancelled);
                pthread_join(thread, NULL);
            } else {
                status = qwv_raster(doc, 0u, &request, &cancelled);
            }
        }
#endif
        check(status == QWV_STATUS_ERR_CANCELLED || status == QWV_STATUS_OK,
              "in-progress render returns cancelled or completed");
        if (status == QWV_STATUS_ERR_CANCELLED)
            check(cancelled.pixels == NULL, "cancelled render returns no pixels");
        qwv_raster_free(&cancelled);
        check(qwv_operation_release(operation) == QWV_RELEASE_DONE,
              "in-progress operation release");

        check(paint(doc, 4.0, &after) == QWV_STATUS_OK,
              "render after cancel");
        check(pixels_fnv(&after) == reference_hash,
              "cancel does not change later pixels");
        qwv_raster_free(&after);
    }
    qwv_raster_free(&reference);
    qwv_close(doc);
}

typedef struct Worker {
    char path[1024];
    uint64_t expected;
    int loops;
    int bad;
    uint64_t hash;
    double elapsed_ms;
} Worker;

#if defined(_WIN32)
static DWORD WINAPI worker_main(LPVOID arg) {
    Worker *worker = (Worker *)arg;
#else
static void *worker_main(void *arg) {
    Worker *worker = (Worker *)arg;
#endif
    void *doc = NULL;
    double start = now_ms();
    int loop;
    if (open_doc(worker->path, NULL, &doc) != QWV_STATUS_OK || doc == NULL) {
        worker->bad = 1;
        return 0;
    }
    for (loop = 0; loop < worker->loops; ++loop) {
        QwvRasterReport image = {0};
        uint64_t hash;
        if (paint(doc, 4.0, &image) != QWV_STATUS_OK || image.pixels == NULL) {
            worker->bad = 1;
            qwv_raster_free(&image);
            break;
        }
        hash = pixels_fnv(&image);
        if (loop == 0)
            worker->hash = hash;
        else if (hash != worker->hash)
            worker->bad = 1;
        if (hash != worker->expected)
            worker->bad = 1;
        qwv_raster_free(&image);
    }
    worker->elapsed_ms = now_ms() - start;
    qwv_close(doc);
    return 0;
}

/* Two independent handles on two threads; outputs match single-thread. */
static void test_cross_handle_concurrency(void) {
    static const char *names[2] = {"glyph-winding.pdf", "text-repeated.pdf"};
    Worker workers[2];
    uint64_t expected[2] = {0u, 0u};
    int i;

    printf("case: cross-handle concurrency\n");
    for (i = 0; i < 2; ++i) {
        void *doc = NULL;
        QwvRasterReport image = {0};
        snprintf(workers[i].path, sizeof(workers[i].path), "%s/%s",
                 raster_data_dir(), names[i]);
        check(open_doc(workers[i].path, NULL, &doc) == QWV_STATUS_OK &&
                  doc != NULL,
              "concurrency reference opens");
        if (doc != NULL) {
            check(paint(doc, 4.0, &image) == QWV_STATUS_OK,
                  "concurrency reference render");
            expected[i] = pixels_fnv(&image);
            qwv_raster_free(&image);
            qwv_close(doc);
        }
    }
    for (i = 0; i < 2; ++i) {
        workers[i].expected = expected[i];
        workers[i].loops = 12;
        workers[i].bad = 0;
        workers[i].hash = 0u;
        workers[i].elapsed_ms = 0.0;
    }
#if defined(_WIN32)
    {
        HANDLE threads[2];
        threads[0] = CreateThread(NULL, 0, worker_main, &workers[0], 0, NULL);
        threads[1] = CreateThread(NULL, 0, worker_main, &workers[1], 0, NULL);
        for (i = 0; i < 2; ++i) {
            if (threads[i] != NULL) {
                WaitForSingleObject(threads[i], INFINITE);
                CloseHandle(threads[i]);
            }
        }
    }
#else
    {
        pthread_t threads[2];
        for (i = 0; i < 2; ++i)
            pthread_create(&threads[i], NULL, worker_main, &workers[i]);
        for (i = 0; i < 2; ++i) pthread_join(threads[i], NULL);
    }
#endif
    for (i = 0; i < 2; ++i) {
        check(workers[i].bad == 0, "threaded renders are deterministic");
        check(workers[i].hash == expected[i],
              "threaded pixels match the single-thread reference");
        printf("  worker %d: loops=%d bad=%d elapsed_ms=%.3f hash=%016llx\n", i,
               workers[i].loops, workers[i].bad, workers[i].elapsed_ms,
               (unsigned long long)workers[i].hash);
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    printf("qwv lifecycle test: abi=%d version=%s\n", qwv_abi_version(),
           qwv_version_string());
    test_reopen_cycles();
    test_unlock_rebuild();
    test_pixel_budget();
    test_cancel_reuse();
    test_cross_handle_concurrency();
    printf("qwv_lifecycle_test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
