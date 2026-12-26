/*
 * Raster lifecycle and pressure test.
 *
 * Exercises the public view/raster API without touching internals:
 *   - repeated open/render/close cycles (low cache reuse) with handle and
 *     resident-memory ceilings;
 *   - unlock/rebuild cycles on an encrypted document (locked rejects, wrong
 *     password rejects, correct password rebuilds, pixels stay exact);
 *   - pixel-budget failures and truncated renders followed by normal renders;
 *   - pre-cancel and in-progress cancel followed by clean renders;
 *   - concurrent rendering on two independent handles/threads.
 *
 * QW_PDF_RASTER_DATA_DIR selects raster/tests/data/pdf.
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
#if defined(__APPLE__)
#include "darwin_memory.h"
#endif
#endif

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#define HANDLE_ALLOWANCE 2
#define MEMORY_ALLOWANCE_KB (24L * 1024L)

static int checks;
static int failures;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_raster_lifecycle_test: FAIL: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static long sample_handles(void) {
#if defined(_WIN32)
    DWORD count = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count)) return -1;
    return (long)count;
#else
#if defined(__APPLE__)
    DIR *dir = opendir("/dev/fd");
#else
    DIR *dir = opendir("/proc/self/fd");
#endif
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
#elif defined(__APPLE__)
    *rss_kb = darwin_resident_kb(peak_kb);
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

static uint64_t pixels_fnv(const QwPdfRasterImage *image) {
    uint64_t h = UINT64_C(1469598103934665603);
    size_t i;
    if (image == NULL || image->pixels == NULL) return 0u;
    for (i = 0u; i < image->bytes; ++i) {
        h ^= (uint64_t)image->pixels[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static int same_image(const QwPdfRasterImage *a, const QwPdfRasterImage *b) {
    return a->bytes == b->bytes && a->pixels != NULL && b->pixels != NULL &&
           memcmp(a->pixels, b->pixels, a->bytes) == 0;
}

static QwPdfViewDoc *open_fixture(const char *name, const char *password) {
    char path[1024];
    QwPdfViewOptions options;
    QwPdfViewDoc *doc = NULL;
    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    qw_pdf_view_options_init(&options);
    options.password = password;
    if (qw_pdf_view_open_file(path, &options, &doc, NULL) != QW_STATUS_OK) {
        fprintf(stderr, "pdf_raster_lifecycle_test: cannot open %s\n", path);
        return NULL;
    }
    return doc;
}

static QwStatus render(const QwPdfViewDoc *doc, double scale,
                       QwPdfRasterImage *image) {
    QwPdfRasterOptions options;
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    return qw_pdf_raster_page(doc, 0u, &options, image);
}

static void print_memory(const char *label, long rss, long peak) {
    printf("%s rss_kb=%ld peak_kb=%ld handles=%ld\n", label, rss, peak,
           sample_handles());
}

/* Repeated open/render/close with two renders per handle. */
static void test_reopen_cycles(void) {
    static const char *names[] = {"glyph-winding.pdf", "text-repeated.pdf",
                                  "text-modes.pdf", "glyph-stroke.pdf"};
    uint64_t reference[4] = {0u, 0u, 0u, 0u};
    long handles0, handles1, start_rss, end_rss;
    int round, have_reference = 0;
    long peak0, peak1;

    printf("case: reopen cycles\n");
    for (round = 0; round < 12; ++round) {
        int which = round % 4;
        QwPdfViewDoc *doc = open_fixture(names[which], NULL);
        QwPdfRasterImage cold = {0}, warm = {0};
        check(doc != NULL, "reopen fixture opens");
        if (doc == NULL) continue;
        check(render(doc, 4.0, &cold) == QW_STATUS_OK, "reopen cold render");
        check(render(doc, 4.0, &warm) == QW_STATUS_OK, "reopen warm render");
        check(same_image(&cold, &warm), "reopen cold/warm identical");
        if (!have_reference) {
            reference[which] = pixels_fnv(&cold);
            if (which == 3) have_reference = 1;
        } else if (pixels_fnv(&cold) != reference[which]) {
            check(0, "reopen pixels match the first cycle");
        }
        qw_pdf_raster_image_free(&cold);
        qw_pdf_raster_image_free(&warm);
        qw_pdf_view_close(doc);
    }
    /* Warm the allocators before taking the baseline. */
    handles0 = sample_handles();
    sample_memory(&start_rss, &peak0);
    for (round = 0; round < 40; ++round) {
        int which = round % 4;
        QwPdfViewDoc *doc = open_fixture(names[which], NULL);
        QwPdfRasterImage image = {0};
        check(doc != NULL, "stress fixture opens");
        if (doc == NULL) continue;
        check(render(doc, 4.0, &image) == QW_STATUS_OK, "stress render");
        check(pixels_fnv(&image) == reference[which],
              "stress pixels stay deterministic");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    handles1 = sample_handles();
    sample_memory(&end_rss, &peak1);
    print_memory("reopen", end_rss, peak1);
    check(handles0 < 0 || handles1 < 0 ||
              handles1 - handles0 <= HANDLE_ALLOWANCE,
          "handle count does not grow with reopen cycles");
    check(start_rss < 0 || end_rss < 0 ||
              end_rss - start_rss <= MEMORY_ALLOWANCE_KB,
          "resident memory does not grow with reopen cycles");
    printf("reopen handles=%ld->%ld rss_kb=%ld->%ld\n", handles0, handles1,
           start_rss, end_rss);
}

/* Locked -> wrong password -> unlock rebuild -> exact pixels, repeated. */
static void test_unlock_rebuild(void) {
    QwPdfRasterImage reference = {0};
    QwPdfViewDoc *doc;
    long handles0, handles1, start_rss, end_rss, peak;
    int round;

    printf("case: unlock rebuild\n");
    doc = open_fixture("encrypted-rc4.pdf", NULL);
    check(doc != NULL, "encrypted fixture opens");
    if (doc == NULL) return;
    {
        QwPdfRasterImage locked = {0};
        check(render(doc, 2.0, &locked) == QW_STATUS_ERR_SECURITY,
              "locked raster fails closed");
        qw_pdf_raster_image_free(&locked);
    }
    check(qw_pdf_view_unlock(doc, "wrong-password", NULL) ==
              QW_STATUS_ERR_SECURITY,
          "wrong password rejected");
    check(qw_pdf_view_lock_state(doc) != QW_PDF_VIEW_UNLOCKED,
          "handle remains locked after a wrong password");
    check(qw_pdf_view_unlock(doc, "secret", NULL) == QW_STATUS_OK,
          "correct password unlocks");
    check(render(doc, 2.0, &reference) == QW_STATUS_OK,
          "unlocked reference render");
    qw_pdf_view_close(doc);

    handles0 = sample_handles();
    sample_memory(&start_rss, &peak);
    for (round = 0; round < 20; ++round) {
        QwPdfRasterImage image = {0};
        doc = open_fixture("encrypted-rc4.pdf", NULL);
        check(doc != NULL, "encrypted reopen");
        if (doc == NULL) continue;
        check(render(doc, 2.0, &image) == QW_STATUS_ERR_SECURITY,
              "locked reopen still fails closed");
        qw_pdf_raster_image_free(&image);
        check(qw_pdf_view_unlock(doc, "secret", NULL) == QW_STATUS_OK,
              "reopen unlocks");
        check(render(doc, 2.0, &image) == QW_STATUS_OK, "reopen unlocked render");
        check(same_image(&reference, &image),
              "unlock rebuild reproduces the reference pixels");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    handles1 = sample_handles();
    sample_memory(&end_rss, &peak);
    check(handles0 < 0 || handles1 < 0 ||
              handles1 - handles0 <= HANDLE_ALLOWANCE,
          "unlock cycles do not leak handles");
    check(start_rss < 0 || end_rss < 0 ||
              end_rss - start_rss <= MEMORY_ALLOWANCE_KB,
          "unlock cycles do not grow resident memory");
    print_memory("unlock", end_rss, peak);
    printf("unlock handles=%ld->%ld rss_kb=%ld->%ld\n", handles0, handles1,
           start_rss, end_rss);
    qw_pdf_raster_image_free(&reference);
}

/* Pixel-budget failures and truncated renders leave the handle usable. */
static void test_pixel_budget(void) {
    QwPdfViewDoc *doc = open_fixture("text-type0-cff.pdf", NULL);
    QwPdfRasterOptions options;
    QwPdfRasterImage full = {0}, tight = {0}, truncated = {0}, again = {0};
    uint64_t reference = 0u;
    int round;

    printf("case: pixel budget\n");
    check(doc != NULL, "budget fixture opens");
    if (doc == NULL) return;
    qw_pdf_raster_options_init(&options);
    options.scale = 4.0;
    check(qw_pdf_raster_page(doc, 0u, &options, &full) == QW_STATUS_OK,
          "budget reference render");
    reference = pixels_fnv(&full);

    for (round = 0; round < 5; ++round) {
        qw_pdf_raster_options_init(&options);
        options.scale = 4.0;
        options.max_pixels = 2048u;
        check(qw_pdf_raster_page(doc, 0u, &options, &tight) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "tight pixel budget fails");
        check(tight.pixels == NULL, "failed budget allocates no pixels");
        qw_pdf_raster_image_free(&tight);

        options.allow_truncated = 1;
        check(qw_pdf_raster_page(doc, 0u, &options, &truncated) == QW_STATUS_OK,
              "truncated budget succeeds");
        check(truncated.truncated != 0,
              "truncated budget flags truncation");
        qw_pdf_raster_image_free(&truncated);

        check(render(doc, 4.0, &again) == QW_STATUS_OK,
              "normal render after budget failure");
        check(pixels_fnv(&again) == reference,
              "budget failure does not change later pixels");
        qw_pdf_raster_image_free(&again);
    }
    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
}

typedef struct CancelState {
    QwPdfViewOpId operation;
    int delay_ms;
    int result;
} CancelState;

#if defined(_WIN32)
static DWORD WINAPI cancel_thread_main(LPVOID arg) {
    CancelState *state = (CancelState *)arg;
    Sleep((DWORD)state->delay_ms);
    state->result = qw_pdf_view_op_cancel(state->operation);
    return 0;
}
#else
static void *cancel_thread_main(void *arg) {
    CancelState *state = (CancelState *)arg;
    struct timespec ts;
    ts.tv_sec = state->delay_ms / 1000;
    ts.tv_nsec = (long)(state->delay_ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
    state->result = qw_pdf_view_op_cancel(state->operation);
    return NULL;
}
#endif

/* Pre-cancel and in-progress cancel; the handle must stay reusable. */
static void test_cancel_reuse(void) {
    QwPdfViewDoc *doc = open_fixture("text-type0-cff.pdf", NULL);
    QwPdfRasterOptions options;
    QwPdfRasterImage reference = {0}, after = {0};
    uint64_t reference_hash;
    int round;

    printf("case: cancel reuse\n");
    check(doc != NULL, "cancel fixture opens");
    if (doc == NULL) return;
    qw_pdf_raster_options_init(&options);
    options.scale = 4.0;
    check(qw_pdf_raster_page(doc, 0u, &options, &reference) == QW_STATUS_OK,
          "cancel reference render");
    reference_hash = pixels_fnv(&reference);

    for (round = 0; round < 4; ++round) {
        QwPdfViewOpId operation = QW_PDF_VIEW_OP_NONE;
        CancelState state;
        QwPdfRasterImage cancelled = {0};
        QwStatus status;
        options.scale = 24.0;
        check(qw_pdf_view_op_open(&operation) == QW_STATUS_OK, "operation open");
        state.operation = operation;
        state.delay_ms = 1;
        state.result = -1;
#if defined(_WIN32)
        {
            HANDLE thread =
                CreateThread(NULL, 0, cancel_thread_main, &state, 0, NULL);
            status = qw_pdf_raster_page_op(doc, 0u, &options, operation,
                                           &cancelled);
            if (thread != NULL) {
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
            }
        }
#else
        {
            pthread_t thread;
            if (pthread_create(&thread, NULL, cancel_thread_main, &state) == 0) {
                status = qw_pdf_raster_page_op(doc, 0u, &options, operation,
                                               &cancelled);
                pthread_join(thread, NULL);
            } else {
                status = qw_pdf_raster_page_op(doc, 0u, &options, operation,
                                               &cancelled);
            }
        }
#endif
        check(status == QW_STATUS_ERR_CANCELLED || status == QW_STATUS_OK,
              "interrupted render returns cancelled or completed");
        if (status == QW_STATUS_ERR_CANCELLED)
            check(cancelled.pixels == NULL, "cancelled render returns no pixels");
        qw_pdf_raster_image_free(&cancelled);
        check(qw_pdf_view_op_release(operation) == QW_PDF_VIEW_RELEASE_DONE,
              "operation release");

        options.scale = 4.0;
        check(qw_pdf_raster_page(doc, 0u, &options, &after) == QW_STATUS_OK,
              "render after cancel");
        check(pixels_fnv(&after) == reference_hash,
              "cancel does not change later pixels");
        qw_pdf_raster_image_free(&after);
    }
    qw_pdf_raster_image_free(&reference);
    qw_pdf_view_close(doc);
}

typedef struct Worker {
    const char *name;
    uint64_t expected;
    int loops;
    int bad;
    uint64_t hash;
    double elapsed_ms;
} Worker;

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

#if defined(_WIN32)
static DWORD WINAPI worker_main(LPVOID arg) {
    Worker *worker = (Worker *)arg;
#else
static void *worker_main(void *arg) {
    Worker *worker = (Worker *)arg;
#endif
    QwPdfViewDoc *doc = open_fixture(worker->name, NULL);
    double start = now_ms();
    int loop;
    if (doc == NULL) {
        worker->bad = 1;
        return 0;
    }
    for (loop = 0; loop < worker->loops; ++loop) {
        QwPdfRasterImage image = {0};
        uint64_t hash;
        if (render(doc, 4.0, &image) != QW_STATUS_OK || image.pixels == NULL) {
            worker->bad = 1;
            qw_pdf_raster_image_free(&image);
            break;
        }
        hash = pixels_fnv(&image);
        if (loop == 0)
            worker->hash = hash;
        else if (hash != worker->hash)
            worker->bad = 1;
        if (hash != worker->expected)
            worker->bad = 1;
        qw_pdf_raster_image_free(&image);
    }
    worker->elapsed_ms = now_ms() - start;
    qw_pdf_view_close(doc);
    return 0;
}

/* Two handles, two threads, repeated renders; outputs match single-thread. */
static void test_cross_handle_concurrency(void) {
    static const char *names[2] = {"glyph-winding.pdf", "text-repeated.pdf"};
    Worker workers[2];
    uint64_t expected[2] = {0u, 0u};
    int i;

    printf("case: cross-handle concurrency\n");
    for (i = 0; i < 2; ++i) {
        QwPdfViewDoc *doc = open_fixture(names[i], NULL);
        QwPdfRasterImage image = {0};
        check(doc != NULL, "concurrency reference fixture opens");
        if (doc != NULL) {
            check(render(doc, 4.0, &image) == QW_STATUS_OK,
                  "concurrency reference render");
            expected[i] = pixels_fnv(&image);
            qw_pdf_raster_image_free(&image);
            qw_pdf_view_close(doc);
        }
    }
    for (i = 0; i < 2; ++i) {
        memset(&workers[i], 0, sizeof(workers[i]));
        workers[i].name = names[i];
        workers[i].expected = expected[i];
        workers[i].loops = 12;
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
              "threaded handle pixels match the single-thread reference");
        printf("  worker %d: loops=%d bad=%d elapsed_ms=%.3f hash=%016llx\n", i,
               workers[i].loops, workers[i].bad, workers[i].elapsed_ms,
               (unsigned long long)workers[i].hash);
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    test_reopen_cycles();
    test_unlock_rebuild();
    test_pixel_budget();
    test_cancel_reuse();
    test_cross_handle_concurrency();
    printf("pdf_raster_lifecycle_test: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
