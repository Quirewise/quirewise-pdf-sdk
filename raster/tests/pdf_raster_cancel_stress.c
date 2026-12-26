/*
 * U07 long-running cancellation stress / trend probe.
 *
 * Repeats precancel, in-progress cancel, completed-then-late-cancel and
 * render-phase cancel cycles on persistent document handles and prints handle,
 * memory and document-arena samples. Exit status is non-zero when handles,
 * memory or the arena grow with the cycle count.
 *
 * Usage: quirewise_pdf_raster_cancel_stress [--rounds N] [--mode mixed]
 *   QW_PDF_RASTER_CANCEL_DATA_DIR selects tests/data/cancel (public fixtures).
 * Long pressure runs (for U10): --rounds 300 or more.
 */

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
#include <malloc/malloc.h>
#endif
#endif

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

#if defined(__SANITIZE_ADDRESS__)
#define QW_STRESS_ASAN 1
#else
#define QW_STRESS_ASAN 0
#endif

#define HANDLE_ALLOWANCE 2
#define MEMORY_ALLOWANCE_KB (24L * 1024L)
#define ARENA_ALLOWANCE_BYTES 4096u

static int failures;
static int checks;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_raster_cancel_stress: FAIL: %s\n", message);
    }
}

static double now_ms(void) {
#if defined(_WIN32)
    LARGE_INTEGER frequency;
    LARGE_INTEGER counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart * 1000.0 / (double)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}

static void sleep_ms(int ms) {
#if defined(_WIN32)
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

static long sample_handles(void) {
#if defined(_WIN32)
    DWORD count = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count)) {
        return -1;
    }
    return (long)count;
#else
#if defined(__APPLE__)
    DIR *dir = opendir("/dev/fd");
#else
    DIR *dir = opendir("/proc/self/fd");
#endif
    long count = 0;
    struct dirent *entry;
    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 &&
            strcmp(entry->d_name, "..") != 0) {
            ++count;
        }
    }
    closedir(dir);
    return count;
#endif
}

/* Current resident bytes and peak resident bytes, both in KiB. */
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
    {
        malloc_statistics_t stats = {0};
        task_vm_info_data_t vm = {0};
        mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
        malloc_zone_statistics(NULL, &stats);
        if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&vm,
                      &count) == KERN_SUCCESS) {
            printf("darwin in_use_kb=%zu reserved_kb=%zu footprint_kb=%llu "
                   "reusable_kb=%llu internal_kb=%llu compressed_kb=%llu\n",
                   (size_t)stats.size_in_use / 1024u,
                   (size_t)stats.size_allocated / 1024u,
                   (unsigned long long)vm.phys_footprint / 1024u,
                   (unsigned long long)vm.reusable / 1024u,
                   (unsigned long long)vm.internal / 1024u,
                   (unsigned long long)vm.compressed / 1024u);
        }
    }
    *rss_kb = darwin_resident_kb(peak_kb);
#else
    {
        FILE *status = fopen("/proc/self/status", "r");
        char line[256];
        if (status == NULL) {
            return;
        }
        while (fgets(line, sizeof(line), status) != NULL) {
            if (strncmp(line, "VmRSS:", 6) == 0) {
                *rss_kb = strtol(line + 6, NULL, 10);
            } else if (strncmp(line, "VmHWM:", 6) == 0) {
                *peak_kb = strtol(line + 6, NULL, 10);
            }
        }
        fclose(status);
    }
#endif
}

static const char *cancel_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_CANCEL_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    snprintf(path, sizeof(path), "%s/%s", cancel_dir(), name);
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        fprintf(stderr, "pdf_raster_cancel_stress: cannot open %s\n", path);
        return NULL;
    }
    return doc;
}

/* ------------------------------------------------------------------ */
/* Worker */

typedef struct Worker {
    const QwPdfViewDoc *doc;
    size_t page;
    double scale;
    QwPdfViewOpId op;
    int render_only;
    QwStatus status;
    QwPdfRasterImage image;
    QwPdfDisplayList list;
} Worker;

#if defined(_WIN32)
typedef HANDLE ThreadHandle;
static DWORD WINAPI worker_main(LPVOID arg) {
    Worker *worker = (Worker *)arg;
#else
typedef pthread_t ThreadHandle;
static void *worker_main(void *arg) {
    Worker *worker = (Worker *)arg;
#endif
    memset(&worker->image, 0, sizeof(worker->image));
    memset(&worker->list, 0, sizeof(worker->list));
    if (worker->render_only) {
        worker->status = qw_pdf_render_page_op(
            (QwPdfViewDoc *)worker->doc, worker->page, worker->op,
            &worker->list);
    } else {
        QwPdfRasterOptions options;
        qw_pdf_raster_options_init(&options);
        options.scale = worker->scale;
        options.max_pixels = 40000000u;
        options.background = 0xFFFFFFFFu;
        worker->status = qw_pdf_raster_page_op(
            worker->doc, worker->page, &options, worker->op, &worker->image);
    }
#if defined(_WIN32)
    return 0;
#else
    return NULL;
#endif
}

static int thread_start(ThreadHandle *thread, Worker *worker) {
#if defined(_WIN32)
    *thread = CreateThread(NULL, 0, worker_main, worker, 0, NULL);
    return *thread != NULL;
#else
    return pthread_create(thread, NULL, worker_main, worker) == 0;
#endif
}

static void thread_join(ThreadHandle thread) {
#if defined(_WIN32)
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
#else
    (void)pthread_join(thread, NULL);
#endif
}

static int wait_running(QwPdfViewOpId op, int timeout_ms) {
    double deadline = now_ms() + (double)timeout_ms;
    while (now_ms() < deadline) {
        int state = 0;
        if (qw_pdf_view_op_state(op, &state, NULL) == 0 &&
            state == QW_PDF_VIEW_OP_STATE_RUNNING) {
            return 1;
        }
        sleep_ms(1);
    }
    return 0;
}

/* One in-progress cancellation. Returns the cancel latency in ms, or -1. */
static double cancel_in_progress(const QwPdfViewDoc *doc, size_t page,
                                 double scale, int render_only) {
    Worker worker;
    ThreadHandle thread;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    double start;
    int accepted;
    if (qw_pdf_view_op_open(&op) != QW_STATUS_OK) {
        return -1.0;
    }
    memset(&worker, 0, sizeof(worker));
    worker.doc = doc;
    worker.page = page;
    worker.scale = scale;
    worker.op = op;
    worker.render_only = render_only;
    if (!thread_start(&thread, &worker)) {
        qw_pdf_view_op_release(op);
        return -1.0;
    }
    if (!wait_running(op, 5000)) {
        qw_pdf_view_op_cancel(op);
        thread_join(thread);
        qw_pdf_view_op_release(op);
        return -1.0;
    }
#if defined(__APPLE__)
    /* The render-only stream can finish within 10 ms on Apple silicon.
     * Keep the vector raster delay and the RUNNING prerequisite intact. */
    sleep_ms(render_only ? 1 : 10);
#else
    sleep_ms(10);
#endif
    start = now_ms();
    accepted = qw_pdf_view_op_cancel(op);
    thread_join(thread);
    {
        double latency = now_ms() - start;
        int state = 0;
        int status = 0;
        if (worker.status != QW_STATUS_ERR_CANCELLED) {
            fprintf(stderr, "unexpected completion: render_only=%d scale=%.1f "
                    "accepted=%d status=%d latency_ms=%.2f\n",
                    render_only, scale, accepted, worker.status, latency);
        }
        check(accepted == QW_PDF_VIEW_CANCEL_ACCEPTED ||
                  accepted == QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
              "in-progress cancel accepted");
        check(worker.status == QW_STATUS_ERR_CANCELLED,
              "in-progress call returns -12");
        check(worker.image.pixels == NULL && worker.list.ops == NULL,
              "cancelled call exposes no output");
        check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
                  state == QW_PDF_VIEW_OP_STATE_CANCELLED &&
                  status == QW_STATUS_ERR_CANCELLED,
              "cancelled op state/status");
        /* Keep diagnostics reliable even if the worker finished too soon. */
        if (worker.status == QW_STATUS_OK) {
            qw_pdf_raster_image_free(&worker.image);
            qw_pdf_display_list_free(&worker.list);
        }
        qw_pdf_view_op_release(op);
        return latency;
    }
}

/* ------------------------------------------------------------------ */
/* One cycle: pre-cancel, in-progress cancel, completed, late cancel. */

typedef struct CycleResult {
    double max_cancel_latency_ms;
    int cancels;
} CycleResult;

static void run_cycle(const QwPdfViewDoc *scan, const QwPdfViewDoc *vector,
                      const QwPdfViewDoc *render, int include_render_complete,
                      double scale_vector, CycleResult *out) {
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfDisplayList list;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    int state = 0;
    int status = 0;

    /* 1. Pre-start cancel on the large scan page: no pixel allocation. */
    qw_pdf_raster_options_init(&options);
    options.scale = 2.0;
    memset(&image, 0, sizeof(image));
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open pre-cancel op");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "pre-cancel accepted");
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_ERR_CANCELLED,
          "pre-cancelled scan returns -12");
    check(image.pixels == NULL, "pre-cancelled scan allocates nothing");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "pre-cancel op releases");
    out->cancels += 1;

    /* 2. In-progress cancel on the complex vector page. */
    {
        double latency = cancel_in_progress(vector, 0, scale_vector, 0);
        check(latency >= 0.0, "in-progress cancel returns a latency");
        if (latency > out->max_cancel_latency_ms) {
            out->max_cancel_latency_ms = latency;
        }
        out->cancels += 1;
    }

    /* 3. Complete a render and cancel too late; result stays valid. */
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    memset(&image, 0, sizeof(image));
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open completed op");
    check(qw_pdf_raster_page_op(vector, 1, &options, op, &image) ==
              QW_STATUS_OK,
          "small page completes");
    check(image.pixels != NULL && image.bytes == 600u * 800u * 4u,
          "completed page pixels valid");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "late cancel is too late");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_COMPLETED && status == 0,
          "completed state preserved");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_op_release(op);
    out->cancels += 1;

    /* 4. Render-phase cancel on the huge cheap content stream. */
    if (include_render_complete) {
        double latency = cancel_in_progress(render, 0, 1.0, 1);
        check(latency >= 0.0, "render-phase cancel returns a latency");
        if (latency > out->max_cancel_latency_ms) {
            out->max_cancel_latency_ms = latency;
        }
        out->cancels += 1;
        memset(&list, 0, sizeof(list));
        check(qw_pdf_view_op_open(&op) == QW_STATUS_OK,
              "open render complete op");
        check(qw_pdf_render_page_op((QwPdfViewDoc *)render, 1, op, &list) ==
                  QW_STATUS_OK,
              "render small page completes");
        check(list.op_count > 0u, "render list non-empty");
        check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
              "late cancel after render is too late");
        qw_pdf_display_list_free(&list);
        qw_pdf_view_op_release(op);
    }
}

int main(int argc, char **argv) {
    int rounds = 10;
    int i;
    QwPdfViewDoc *scan = NULL;
    QwPdfViewDoc *vector = NULL;
    QwPdfViewDoc *render = NULL;
    long handles_start;
    long rss_start;
    long peak_start;
    long rss_end;
    long peak_end;
    long rss_peak_max = 0;
    size_t scan_arena_start;
    size_t vector_arena_start;
    size_t render_arena_start;
    double scale_vector = 1.5;
    int warmup = 2;
    int failures_before;
    double total_cancel_latency = 0.0;
    int total_cancels = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--rounds") == 0 && i + 1 < argc) {
            rounds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--scale-vector") == 0 && i + 1 < argc) {
            scale_vector = atof(argv[++i]);
        } else if (strcmp(argv[i], "--warmup") == 0 && i + 1 < argc) {
            warmup = atoi(argv[++i]);
        }
    }
    if (rounds < 1) rounds = 1;
    if (warmup < 0) warmup = 0;

    scan = open_fixture("scan-large.pdf");
    vector = open_fixture("vector-heavy.pdf");
    render = open_fixture("render-heavy.pdf");
    check(scan != NULL && vector != NULL && render != NULL,
          "stress fixtures open");
    if (scan == NULL || vector == NULL || render == NULL) {
        if (scan != NULL) qw_pdf_view_close(scan);
        if (vector != NULL) qw_pdf_view_close(vector);
        if (render != NULL) qw_pdf_view_close(render);
        return 1;
    }

    /* Warm up allocators, the JPEG decoder caches and the op table. */
    for (i = 0; i < warmup; ++i) {
        CycleResult warm;
        memset(&warm, 0, sizeof(warm));
        /* Exercise the same pixel allocation size as the measured cycles. */
        run_cycle(scan, vector, render, 1, scale_vector, &warm);
    }
    handles_start = sample_handles();
    sample_memory(&rss_start, &peak_start);
    scan_arena_start = qw_pdf_view_document_bytes(scan);
    vector_arena_start = qw_pdf_view_document_bytes(vector);
    render_arena_start = qw_pdf_view_document_bytes(render);
    printf("baseline handles=%ld rss_kb=%ld peak_kb=%ld scan_arena=%zu "
           "vector_arena=%zu render_arena=%zu\n",
           handles_start, rss_start, peak_start, scan_arena_start,
           vector_arena_start, render_arena_start);

    failures_before = failures;
    for (i = 1; i <= rounds; ++i) {
        CycleResult result;
        long handles;
        long rss;
        long peak;
        memset(&result, 0, sizeof(result));
        run_cycle(scan, vector, render, (i % 5) == 0, scale_vector, &result);
        total_cancel_latency += result.max_cancel_latency_ms;
        total_cancels += result.cancels;
        /* Every 5th round reopens the scan document: file-handle trend. */
        if (i % 5 == 0) {
            QwPdfViewDoc *fresh = open_fixture("scan-large.pdf");
            check(fresh != NULL, "reopen scan document");
            if (fresh != NULL) {
                qw_pdf_view_close(fresh);
            }
        }
        handles = sample_handles();
        sample_memory(&rss, &peak);
        if (peak > rss_peak_max) {
            rss_peak_max = peak;
        }
        if (i % 5 == 0 || i == rounds) {
            printf("sample round=%d handles=%ld rss_kb=%ld peak_kb=%ld "
                   "scan_arena=%zu vector_arena=%zu render_arena=%zu "
                   "max_cancel_latency_ms=%.2f\n",
                   i, handles, rss, peak,
                   qw_pdf_view_document_bytes(scan),
                   qw_pdf_view_document_bytes(vector),
                   qw_pdf_view_document_bytes(render),
                   result.max_cancel_latency_ms);
        }
        check(qw_pdf_view_document_bytes(scan) <=
                  scan_arena_start + ARENA_ALLOWANCE_BYTES,
              "scan document arena does not grow across cycles");
        check(qw_pdf_view_document_bytes(vector) <=
                  vector_arena_start + ARENA_ALLOWANCE_BYTES,
              "vector document arena does not grow across cycles");
        check(qw_pdf_view_document_bytes(render) <=
                  render_arena_start + ARENA_ALLOWANCE_BYTES,
              "render document arena does not grow across cycles");
        /* The op table is bounded and released every cycle; leaked entries
         * would eventually surface as RESOURCE_LIMIT on op_open. */
    }

    {
        long handles_end = sample_handles();
        sample_memory(&rss_end, &peak_end);
        printf("operation failures before resource checks=%d\n", failures);
        printf("summary rounds=%d cancels=%d asan_build=%d "
               "avg_max_cancel_latency_ms=%.2f "
               "handles_start=%ld handles_end=%ld handle_delta=%ld "
               "rss_kb_start=%ld rss_kb_end=%ld rss_delta_kb=%ld "
               "peak_kb_start=%ld peak_kb_end=%ld peak_delta_kb=%ld "
               "peak_max_kb=%ld\n",
               rounds, total_cancels,
               QW_STRESS_ASAN,
               total_cancels > 0 ? total_cancel_latency / (double)rounds
                                 : 0.0,
               handles_start, handles_end, handles_end - handles_start,
               rss_start, rss_end, rss_end - rss_start,
               peak_start, peak_end, peak_end - peak_start, rss_peak_max);
        check(handles_start >= 0 && handles_end >= 0 &&
                  handles_end - handles_start <= HANDLE_ALLOWANCE,
              "handle count does not grow with the cycle count");
        /* ASan's quarantine deliberately retains freed memory, so the RSS
         * bound is only meaningful in a plain (release) build. LeakSanitizer
         * reports are the ASan-build criterion instead. */
        check(QW_STRESS_ASAN || (rss_start >= 0 && rss_end >= 0 &&
                                 rss_end - rss_start <= MEMORY_ALLOWANCE_KB),
              "resident memory does not grow with the cycle count");
        check(QW_STRESS_ASAN || peak_end - peak_start <= MEMORY_ALLOWANCE_KB,
              "peak memory stays within the documented bound");
    }

    qw_pdf_view_close(scan);
    qw_pdf_view_close(vector);
    qw_pdf_view_close(render);

    printf("pdf_raster_cancel_stress: rounds=%d checks=%d failures=%d%s\n",
           rounds, checks, failures,
           failures == failures_before ? " (no cycle failures)" : "");
    return failures == 0 ? 0 : 1;
}
