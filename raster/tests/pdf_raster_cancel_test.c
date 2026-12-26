/*
 * U07 cooperative cancellation tests.
 *
 * Covers the single-operation lifecycle (queued/pre-start cancel, cancel while
 * rendering and while rasterising, cancel after completion, repeated cancel,
 * release), the composition with the pixel budget / truncation and locked
 * documents, and handle reuse after a cancelled call.
 *
 * The long fixtures live in tests/data/cancel (public synthetic PDFs):
 *   scan-large.pdf    page 1: JPEG scan-like image (decode is a checkpoint gap)
 *   vector-heavy.pdf  page 1: many fills and a long polyline
 *   render-heavy.pdf  page 1: huge cheap content stream (render-phase cancel)
 * page 2 of each file is a small vector page used for "next page still works".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

static int failures;
static int checks;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_raster_cancel_test: FAIL: %s\n", message);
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

static const char *cancel_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_CANCEL_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static const char *pdf_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static char *fixture_path(const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2u;
    char *path = (char *)malloc(n);
    if (path != NULL) {
        snprintf(path, n, "%s/%s", dir, name);
    }
    return path;
}

static QwPdfViewDoc *open_fixture(const char *name, int from_pdf_dir) {
    char *path = fixture_path(from_pdf_dir ? pdf_dir() : cancel_dir(), name);
    QwPdfViewDoc *doc = NULL;
    QwStatus status;
    if (path == NULL) {
        return NULL;
    }
    status = qw_pdf_view_open_file(path, NULL, &doc, NULL);
    free(path);
    if (status != QW_STATUS_OK) {
        fprintf(stderr, "pdf_raster_cancel_test: cannot open %s (%d)\n", name,
                (int)status);
        return NULL;
    }
    return doc;
}

/* ------------------------------------------------------------------ */
/* Worker thread: one cancellable call */

typedef struct Worker {
    const QwPdfViewDoc *doc;
    size_t page;
    double scale;
    size_t max_pixels;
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
    QwPdfRasterOptions options;
    memset(&worker->image, 0, sizeof(worker->image));
    memset(&worker->list, 0, sizeof(worker->list));
    if (worker->render_only) {
        worker->status = qw_pdf_render_page_op(
            (QwPdfViewDoc *)worker->doc, worker->page, worker->op,
            &worker->list);
    } else {
        qw_pdf_raster_options_init(&options);
        options.scale = worker->scale;
        options.max_pixels = worker->max_pixels;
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

static int wait_for_waiting_state(QwPdfViewOpId op, int timeout_ms) {
    double deadline = now_ms() + (double)timeout_ms;
    while (now_ms() < deadline) {
        int state = 0;
        int status = 0;
        if (qw_pdf_view_op_state(op, &state, &status) == 0 &&
            state == QW_PDF_VIEW_OP_STATE_RUNNING) {
            return 1;
        }
        sleep_ms(1);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* 1. Token and operation lifecycle without a document */

static void test_lifecycle(void) {
    QwPdfViewCancel *token;
    QwPdfViewCancel *previous = NULL;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    int state = -1;
    int status = -1;

    token = qw_pdf_view_cancel_create();
    check(token != NULL, "cancel token created");
    if (token != NULL) {
        check(qw_pdf_view_cancel_requested(token) == 0,
              "new token is not requested");
        qw_pdf_view_cancel_request(token);
        check(qw_pdf_view_cancel_requested(token) == 1,
              "token records the request");
        qw_pdf_view_cancel_request(token);
        check(qw_pdf_view_cancel_requested(token) == 1,
              "repeated token request is idempotent");
        qw_pdf_view_cancel_destroy(token);
    }

    check(qw_pdf_view_op_open(NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "op_open rejects NULL");
    check(qw_pdf_view_op_cancel(QW_PDF_VIEW_OP_NONE) == -1,
          "op_cancel rejects NONE");
    check(qw_pdf_view_op_state(QW_PDF_VIEW_OP_NONE, NULL, NULL) == -1,
          "op_state rejects NULL out");
    check(qw_pdf_view_op_release(QW_PDF_VIEW_OP_NONE) ==
              QW_PDF_VIEW_RELEASE_UNKNOWN,
          "op_release reports unknown for NONE");

    /* Queued -> cancelled before start. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK && op != 0u,
          "op_open allocates an id");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_QUEUED && status == 0,
          "new operation is queued");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "first queued cancel is accepted");
    check(qw_pdf_view_op_cancel(op) ==
              QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
          "second queued cancel is already-requested");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_CANCELLED &&
              status == QW_STATUS_ERR_CANCELLED,
          "queued cancel marks CANCELLED with -12");
    check(qw_pdf_view_op_enter(op, &previous) == QW_STATUS_ERR_CANCELLED,
          "entering a pre-cancelled operation returns -12");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "pre-cancelled operation releases");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_UNKNOWN_OP,
          "cancel after release is unknown");
    check(qw_pdf_view_op_state(op, &state, &status) == 1 &&
              state == QW_PDF_VIEW_OP_STATE_UNKNOWN,
          "state after release is unknown");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_UNKNOWN,
          "second release is unknown");

    /* Running -> cancel accepted, then leave records CANCELLED. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open running op");
    check(qw_pdf_view_op_enter(op, &previous) == QW_STATUS_OK,
          "enter moves to RUNNING");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_RUNNING,
          "entered operation is RUNNING");
    check(qw_pdf_view_op_enter(op, &previous) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "double enter is rejected");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_BUSY,
          "release while RUNNING is busy");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "running cancel is accepted");
    check(qw_pdf_view_op_cancel(op) ==
              QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
          "running cancel twice is already-requested");
    qw_pdf_view_op_leave(op, previous, QW_STATUS_ERR_CANCELLED);
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_CANCELLED &&
              status == QW_STATUS_ERR_CANCELLED,
          "leave records CANCELLED");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "cancelled operation releases");

    /* Completed -> cancel is too late. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open completed op");
    check(qw_pdf_view_op_enter(op, &previous) == QW_STATUS_OK,
          "enter completed op");
    qw_pdf_view_op_leave(op, previous, QW_STATUS_OK);
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_COMPLETED && status == 0,
          "leave records COMPLETED");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "cancel after completion is too late");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "repeated late cancel is still too late");
    check(qw_pdf_view_op_enter(op, &previous) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "completed operation cannot be entered again");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "completed operation releases");

    /* Failed -> cancel is too late, status preserved. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open failed op");
    check(qw_pdf_view_op_enter(op, &previous) == QW_STATUS_OK,
          "enter failed op");
    qw_pdf_view_op_leave(op, previous, QW_STATUS_ERR_FORMAT);
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_FAILED &&
              status == QW_STATUS_ERR_FORMAT,
          "leave records FAILED with the error status");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "cancel after failure is too late");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "failed operation releases");

    /* Never-started operation can be released. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open abandoned op");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "queued operation can be released");
}

/* ------------------------------------------------------------------ */
/* 1b. Bounded operation table: full table, queued release, eviction */

static void test_operation_table(void) {
    QwPdfViewOpId ids[64];
    QwPdfViewOpId extra = QW_PDF_VIEW_OP_NONE;
    int state = 0;
    int i;

    memset(ids, 0, sizeof(ids));
    for (i = 0; i < 64; ++i) {
        check(qw_pdf_view_op_open(&ids[i]) == QW_STATUS_OK && ids[i] != 0u,
              "table: open up to 64 operations");
    }
    check(qw_pdf_view_op_open(&extra) == QW_STATUS_ERR_RESOURCE_LIMIT,
          "table: 65th queued operation is rejected with -11");
    check(extra == 0u, "table: rejected open leaves the id untouched");

    /* A queued operation may be released without ever starting. */
    check(qw_pdf_view_op_release(ids[0]) == QW_PDF_VIEW_RELEASE_DONE,
          "table: queued operation releases");
    check(qw_pdf_view_op_open(&ids[0]) == QW_STATUS_OK && ids[0] != 0u,
          "table: released slot is reusable");

    /* Make every entry finished, then the next open recycles the oldest one. */
    for (i = 0; i < 64; ++i) {
        int rc = qw_pdf_view_op_cancel(ids[i]);
        check(rc == QW_PDF_VIEW_CANCEL_ACCEPTED ||
                  rc == QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
              "table: queued cancel accepted");
    }
    check(qw_pdf_view_op_open(&extra) == QW_STATUS_OK && extra != 0u,
          "table: finished entry is recycled when full");
    check(qw_pdf_view_op_state(ids[0], &state, NULL) == 1 &&
              state == QW_PDF_VIEW_OP_STATE_UNKNOWN,
          "table: recycled entry reports unknown");
    check(qw_pdf_view_op_cancel(ids[0]) == QW_PDF_VIEW_CANCEL_UNKNOWN_OP,
          "table: recycled entry can no longer be cancelled");
    check(qw_pdf_view_op_release(extra) == QW_PDF_VIEW_RELEASE_DONE,
          "table: recycled entry releases");
    for (i = 1; i < 64; ++i) {
        check(qw_pdf_view_op_release(ids[i]) == QW_PDF_VIEW_RELEASE_DONE,
              "table: finished operations release");
    }
    check(qw_pdf_view_op_open(&extra) == QW_STATUS_OK && extra != 0u,
          "table: table is usable after releasing everything");
    check(qw_pdf_view_op_release(extra) == QW_PDF_VIEW_RELEASE_DONE,
          "table: final operation releases");
}

/* ------------------------------------------------------------------ */
/* 2. Pre-start cancel, budget/truncation composition and locked docs */

static void test_prestart_and_budget(void) {
    QwPdfViewDoc *scan = open_fixture("scan-large.pdf", 0);
    QwPdfViewDoc *locked = open_fixture("encrypted-rc4.pdf", 1);
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfDisplayList list;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    int state = 0;
    int status = 0;

    check(scan != NULL, "scan fixture opens");
    check(locked != NULL, "locked fixture opens");
    if (scan == NULL || locked == NULL) {
        if (scan != NULL) qw_pdf_view_close(scan);
        if (locked != NULL) qw_pdf_view_close(locked);
        return;
    }

    qw_pdf_raster_options_init(&options);
    options.scale = 2.0;
    options.max_pixels = 0u;

    /* Pre-start cancel: no pixels, no list, state CANCELLED. */
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open pre-cancel op");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "pre-cancel accepted");
    memset(&image, 0xA5, sizeof(image));
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_ERR_CANCELLED,
          "raster page op returns -12 for a pre-cancelled operation");
    check(image.pixels == NULL && image.width == 0 && image.height == 0 &&
              image.bytes == 0 && image.truncated == 0,
          "pre-cancelled raster leaves the image zeroed");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_CANCELLED &&
              status == QW_STATUS_ERR_CANCELLED,
          "pre-cancelled raster state/status");
    check(qw_pdf_view_op_cancel(op) ==
              QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
          "pre-cancel repeated is idempotent");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "pre-cancel op released");

    memset(&list, 0xA5, sizeof(list));
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open pre-cancel render");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "pre-cancel render op accepted");
    check(qw_pdf_render_page_op(scan, 0, op, &list) ==
              QW_STATUS_ERR_CANCELLED,
          "render page op returns -12 for a pre-cancelled operation");
    check(list.ops == NULL && list.op_count == 0 &&
              list.struct_size == 0 && list.version == 0,
          "pre-cancelled render leaves the list zeroed");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "pre-cancel render op released");

    /* Budget: a pre-cancelled call returns -12 even when the request would
     * also exceed max_pixels; without cancel the same request is a limit. */
    options.max_pixels = 1000u;
    options.allow_truncated = 0;
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open budget op");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "budget op pre-cancelled");
    memset(&image, 0xA5, sizeof(image));
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_ERR_CANCELLED,
          "cancel takes precedence over the pixel budget error");
    check(image.pixels == NULL, "cancel+budget leaves no pixels");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "budget cancel op released");

    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open limit op");
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "over-budget request without cancel returns -11");
    check(image.pixels == NULL, "over-budget leaves no pixels");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_FAILED &&
              status == QW_STATUS_ERR_RESOURCE_LIMIT,
          "limit error marks the operation FAILED with -11");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "limit op released");

    /* allow_truncated returns a top-only image; pre-cancel still wins. */
    options.max_pixels = 2000u;
    options.allow_truncated = 1;
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open truncated op");
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_OK,
          "allow_truncated returns OK");
    check(image.truncated == 1 && image.pixels != NULL &&
              (size_t)image.width * (size_t)image.height <= 2000u,
          "allow_truncated stays within the budget and marks truncated");
    qw_pdf_raster_image_free(&image);
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "truncated op released");
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open truncated cancel");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "truncated op pre-cancelled");
    check(qw_pdf_raster_page_op(scan, 0, &options, op, &image) ==
              QW_STATUS_ERR_CANCELLED,
          "pre-cancel beats allow_truncated");
    check(image.pixels == NULL, "cancel+allow_truncated allocates nothing");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "truncated cancel op released");

    /* Locked document: page and thumbnail now share the same status. */
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open locked op");
    check(qw_pdf_raster_page_op(locked, 0, &options, op, &image) ==
              QW_STATUS_ERR_SECURITY,
          "locked raster page op returns -13");
    check(image.pixels == NULL, "locked raster allocates nothing");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_FAILED &&
              status == QW_STATUS_ERR_SECURITY,
          "locked raster marks FAILED with -13");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "locked op released");
    check(qw_pdf_raster_page(locked, 0, &options, &image) ==
              QW_STATUS_ERR_SECURITY,
          "legacy raster page returns -13 when locked");
    memset(&image, 0xA5, sizeof(image));
    check(qw_pdf_raster_thumbnail(locked, 0, 64u, 64u, &options, &image) ==
              QW_STATUS_ERR_SECURITY,
          "thumbnail returns -13 (unified with page) when locked");
    check(image.pixels == NULL, "locked thumbnail leaves the image zeroed");
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open locked cancel op");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "locked op pre-cancelled");
    check(qw_pdf_raster_page_op(locked, 0, &options, op, &image) ==
              QW_STATUS_ERR_CANCELLED,
          "pre-cancel is observed before the lock check");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "locked cancel op released");

    qw_pdf_view_close(scan);
    qw_pdf_view_close(locked);
}

/* ------------------------------------------------------------------ */
/* 3. Cancelling while the native call is executing */

static void run_inthing_cancel_case(const char *name, size_t page,
                                    double scale, int render_only,
                                    int delay_ms, double max_latency_ms,
                                    const char *label) {
    QwPdfViewDoc *doc = open_fixture(name, 0);
    Worker worker;
    ThreadHandle thread;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    int state = 0;
    int status = 0;
    int started;
    double t_cancel = 0.0;
    double latency;
    int cancel_result;

    if (doc == NULL) {
        check(0, "in-progress fixture opens");
        return;
    }
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open in-progress op");
    memset(&worker, 0, sizeof(worker));
    worker.doc = doc;
    worker.page = page;
    worker.scale = scale;
    worker.max_pixels = 40000000u;
    worker.op = op;
    worker.render_only = render_only;
    started = thread_start(&thread, &worker);
    check(started, "worker thread starts");
    if (!started) {
        qw_pdf_view_op_release(op);
        qw_pdf_view_close(doc);
        return;
    }
    check(wait_for_waiting_state(op, 5000), "operation reaches RUNNING");
#if defined(__APPLE__)
    /* Short jobs can finish before a delayed request on Apple silicon. */
    delay_ms = 1;
#endif
    if (delay_ms > 0) {
        sleep_ms(delay_ms);
    }
    {
        int in_flight_state = 0;
        (void)qw_pdf_view_op_state(op, &in_flight_state, NULL);
        check(in_flight_state == QW_PDF_VIEW_OP_STATE_RUNNING,
              "operation is still running when cancel is requested");
    }
    t_cancel = now_ms();
    cancel_result = qw_pdf_view_op_cancel(op);
    thread_join(thread);
    latency = now_ms() - t_cancel;
    printf("cancel-case %-26s name=%-16s page=%zu scale=%.1f delay_ms=%d "
           "cancel_result=%d status=%d latency_ms=%.2f\n",
           label, name, page, scale, delay_ms, cancel_result,
           (int)worker.status, latency);
    check(cancel_result == QW_PDF_VIEW_CANCEL_ACCEPTED ||
              cancel_result == QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
          "in-progress cancel is accepted");
    check(worker.status == QW_STATUS_ERR_CANCELLED,
          "in-progress call returns QW_STATUS_ERR_CANCELLED");
    check(worker.image.pixels == NULL && worker.image.bytes == 0 &&
              worker.list.ops == NULL && worker.list.op_count == 0,
          "cancelled call exposes no partial output");
    {
        const char *mode = getenv("QUIREWISE_SANITIZER_METRICS");
        if (mode != NULL && strcmp(mode, "defer") == 0 &&
            !(latency <= max_latency_ms)) {
            printf("QUIREWISE_SANITIZER_METRICS=defer: latency bound not "
                   "asserted in this instrumented run (cancel semantics checked)\n");
        } else {
            check(latency <= max_latency_ms,
                  "cancel latency is within the documented bound");
        }
    }
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_CANCELLED &&
              status == QW_STATUS_ERR_CANCELLED,
          "cancelled operation reports CANCELLED/-12");
    check(qw_pdf_view_op_cancel(op) ==
              QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED,
          "repeated cancel after cancellation is idempotent");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "cancelled operation releases");

    if (worker.status == QW_STATUS_OK) {
        qw_pdf_raster_image_free(&worker.image);
        qw_pdf_display_list_free(&worker.list);
    }

    /* The same document is still usable afterwards: next page, then page 0. */
    {
        QwPdfRasterOptions options;
        QwPdfRasterImage image;
        QwPdfViewOpId next = QW_PDF_VIEW_OP_NONE;
        qw_pdf_raster_options_init(&options);
        options.scale = 1.0;
        memset(&image, 0, sizeof(image));
        check(qw_pdf_view_op_open(&next) == QW_STATUS_OK, "open next op");
        check(qw_pdf_raster_page_op(doc, 1, &options, next, &image) ==
                  QW_STATUS_OK,
              "next page renders after a cancelled call");
        check(image.width == 600 && image.height == 800 &&
                  image.pixels != NULL && image.bytes == 600u * 800u * 4u,
              "next page geometry is intact");
        check(qw_pdf_view_op_state(next, &state, &status) == 0 &&
                  state == QW_PDF_VIEW_OP_STATE_COMPLETED && status == 0,
              "next page operation completes");
        check(qw_pdf_view_op_release(next) == QW_PDF_VIEW_RELEASE_DONE,
              "next op released");
        qw_pdf_raster_image_free(&image);
        check(qw_pdf_view_page_count(doc) == 2u,
              "document page count is unchanged after cancellation");
    }
    qw_pdf_view_close(doc);
}

static void test_inprogress(void) {
    /* scan: the JPEG decode is not interruptible; cancel is observed as soon
     * as the decode returns and the row loop polls (budget 500 ms). */
    run_inthing_cancel_case("scan-large.pdf", 0u, 4.0, 0, 20, 500.0,
                            "scan-raster");
    /* vector: fills poll per row. */
    run_inthing_cancel_case("vector-heavy.pdf", 0u, 2.0, 0, 40, 100.0,
                            "vector-raster");
    /* render-heavy: the interpreter polls per token; cancel before the
     * display list is handed to the rasteriser. A fast interpreter can
     * finish this fixture within 30 ms. As in the pressure test, request
     * cancellation 10 ms after observing RUNNING. */
    run_inthing_cancel_case("render-heavy.pdf", 0u, 1.0, 1, 10, 100.0,
                            "render-phase");
}

/* ------------------------------------------------------------------ */
/* 4. Cancel after completion stays too late; completed op cannot be reused */

static void test_after_completion(void) {
    QwPdfViewDoc *vector = open_fixture("vector-heavy.pdf", 0);
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    int state = 0;
    int status = 0;

    check(vector != NULL, "vector fixture opens");
    if (vector == NULL) {
        return;
    }
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    memset(&image, 0, sizeof(image));
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open completed raster op");
    check(qw_pdf_raster_page_op(vector, 0, &options, op, &image) ==
              QW_STATUS_OK,
          "full vector render succeeds");
    check(image.pixels != NULL && image.width == 600 && image.height == 800 &&
              image.bytes == 600u * 800u * 4u,
          "completed render returns pixels");
    check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
              state == QW_PDF_VIEW_OP_STATE_COMPLETED && status == 0,
          "completed render state is COMPLETED");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "cancel after completion is too late");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
          "repeated cancel after completion is still too late");
    check(image.pixels != NULL && image.width == 600,
          "late cancel does not discard the completed result");
    qw_pdf_raster_image_free(&image);
    check(qw_pdf_raster_page_op(vector, 0, &options, op, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "a completed operation cannot be reused for another call");
    check(image.pixels == NULL, "rejected reuse allocates nothing");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "completed raster op releases");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_UNKNOWN_OP,
          "cancel after release is unknown");

    /* Render entry: after completion cancel is too late and the list is
     * still owned by the caller. */
    {
        QwPdfDisplayList list;
        memset(&list, 0, sizeof(list));
        check(qw_pdf_view_op_open(&op) == QW_STATUS_OK,
              "open completed render op");
        check(qw_pdf_render_page_op(vector, 0, op, &list) == QW_STATUS_OK,
              "full render completes");
        check(list.op_count > 0u && list.ops != NULL,
              "completed render returns a display list");
        check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_TOO_LATE,
              "cancel after render completion is too late");
        check(qw_pdf_view_op_state(op, &state, &status) == 0 &&
                  state == QW_PDF_VIEW_OP_STATE_COMPLETED,
              "render op state is COMPLETED");
        qw_pdf_display_list_free(&list);
        check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
              "completed render op releases");
    }

    qw_pdf_view_close(vector);
}

/* ------------------------------------------------------------------ */
/* 5. Reuse of a running operation and release while busy */

static void test_busy_operation(void) {
    QwPdfViewDoc *vector = open_fixture("vector-heavy.pdf", 0);
    Worker worker;
    ThreadHandle thread;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;

    check(vector != NULL, "busy fixture opens");
    if (vector == NULL) {
        return;
    }
    check(qw_pdf_view_op_open(&op) == QW_STATUS_OK, "open busy op");
    memset(&worker, 0, sizeof(worker));
    worker.doc = vector;
    worker.page = 0;
    worker.scale = 2.0;
    worker.max_pixels = 40000000u;
    worker.op = op;
    check(thread_start(&thread, &worker), "busy worker starts");
    check(wait_for_waiting_state(op, 5000), "busy op reaches RUNNING");
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    memset(&image, 0, sizeof(image));
    check(qw_pdf_raster_page_op(vector, 1, &options, op, &image) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "a RUNNING operation cannot be used by a second call");
    check(image.pixels == NULL, "second use allocates nothing");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_BUSY,
          "release while RUNNING reports busy");
    check(qw_pdf_view_op_cancel(op) == QW_PDF_VIEW_CANCEL_ACCEPTED,
          "busy op cancels");
    thread_join(thread);
    check(worker.status == QW_STATUS_ERR_CANCELLED,
          "busy worker returns -12");
    check(worker.image.pixels == NULL, "busy worker leaves no pixels");
    check(qw_pdf_view_op_release(op) == QW_PDF_VIEW_RELEASE_DONE,
          "busy op releases after the call returned");
    qw_pdf_view_close(vector);
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    test_lifecycle();
    test_operation_table();
    test_prestart_and_budget();
    test_after_completion();
    test_inprogress();
    test_busy_operation();

    printf("pdf_raster_cancel_test: checks=%d failures=%d\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
