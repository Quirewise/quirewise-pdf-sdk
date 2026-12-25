/* Mid-render cancellation of the standalone Graphics -> Raster consumer. */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/pdf_view/pdf_view.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "raster_graphics_cancel: %s\n", message);         \
        }                                                                      \
    } while (0)

typedef struct CancelRace {
    const QgrDisplayList *list;
    QwPdfRasterGraphicsTarget target;
    QwPdfViewCancel *cancel;
    QwPdfRasterImage image;
    QwStatus status;
    atomic_int started;
} CancelRace;

typedef struct PlainRace {
    const QgrDisplayList *list;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage image;
    QwStatus status;
} PlainRace;

#if defined(_WIN32)
static DWORD WINAPI cancel_worker(LPVOID argument) {
    CancelRace *race = (CancelRace *)argument;
    QwPdfViewCancel *previous;
    previous = qw_pdf_view_cancel_enter(race->cancel);
    atomic_store(&race->started, 1);
    race->status = qw_pdf_raster_graphics_display(race->list, &race->target,
                                                   &race->image);
    qw_pdf_view_cancel_leave(previous);
    return 0u;
}
static void sleep_ms(unsigned ms) { Sleep(ms); }
#else
static void *cancel_worker(void *argument) {
    CancelRace *race = (CancelRace *)argument;
    QwPdfViewCancel *previous;
    previous = qw_pdf_view_cancel_enter(race->cancel);
    atomic_store(&race->started, 1);
    race->status = qw_pdf_raster_graphics_display(race->list, &race->target,
                                                   &race->image);
    qw_pdf_view_cancel_leave(previous);
    return NULL;
}
static void sleep_ms(unsigned ms) { usleep(ms * 1000u); }
#endif

#if defined(_WIN32)
static DWORD WINAPI plain_worker(LPVOID argument) {
    PlainRace *race = (PlainRace *)argument;
    race->status = qw_pdf_raster_graphics_display(race->list, &race->target,
                                                   &race->image);
    return 0u;
}
#else
static void *plain_worker(void *argument) {
    PlainRace *race = (PlainRace *)argument;
    race->status = qw_pdf_raster_graphics_display(race->list, &race->target,
                                                   &race->image);
    return NULL;
}
#endif

int main(void) {
    QgrDisplayList *list = qgr_display_list_create();
    CancelRace race;
    unsigned i;
    CHECK(list != NULL, "create large Graphics list");
    if (list == NULL) return 1;
    for (i = 0u; i < 3000u; i++) {
        if (qgr_display_list_set_fill_color(list, 1.0, 0.0, 0.0) !=
                QGR_STATUS_OK ||
            qgr_display_list_rect(list, 0.0, 0.0, 1024.0, 1024.0) !=
                QGR_STATUS_OK ||
            qgr_display_list_fill(list, 0) != QGR_STATUS_OK)
            break;
    }
    CHECK(i == 3000u &&
              qgr_display_list_finish(list) == QGR_STATUS_OK,
          "finish full-page 3000-paint list");
    memset(&race, 0, sizeof(race));
    race.list = list;
    qw_pdf_raster_graphics_target_init(&race.target);
    race.target.width = 1024;
    race.target.height = 1024;
    race.target.origin_y = 1024.0;
    race.cancel = qw_pdf_view_cancel_create();
    CHECK(race.cancel != NULL, "create cancellation token");
    if (race.cancel != NULL) {
        atomic_init(&race.started, 0);
#if defined(_WIN32)
        HANDLE thread = CreateThread(NULL, 0u, cancel_worker, &race, 0u, NULL);
        int created = thread != NULL;
#else
        pthread_t thread;
        int created = pthread_create(&thread, NULL, cancel_worker, &race) == 0;
#endif
        CHECK(created, "start render worker");
        if (created) {
            unsigned waited = 0u;
            while (!atomic_load(&race.started) && waited < 5000u) {
                sleep_ms(1u);
                waited++;
            }
            CHECK(atomic_load(&race.started) != 0,
                  "worker entered cancellation scope");
            sleep_ms(30u);
            qw_pdf_view_cancel_request(race.cancel);
#if defined(_WIN32)
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
#else
            pthread_join(thread, NULL);
#endif
            CHECK(race.status == QW_STATUS_ERR_CANCELLED,
                  "mid-render cancellation returns ERR_CANCELLED");
            CHECK(race.image.pixels == NULL && race.image.bytes == 0u &&
                      race.image.width == 0 && race.image.height == 0,
                  "mid-render cancellation releases pixels and zeroes output");
        }
        qw_pdf_view_cancel_destroy(race.cancel);
    }
    qgr_display_list_destroy(list);
    {
        QgrDisplayList *shared = qgr_display_list_create();
        PlainRace first, second;
        CHECK(shared != NULL, "create shared read-only Graphics list");
        if (shared != NULL) {
            for (i = 0u; i < 16u; i++) {
                if (qgr_display_list_set_fill_color(shared, 0.2, 0.6, 0.8) !=
                        QGR_STATUS_OK ||
                    qgr_display_list_rect(shared, 0.0, 0.0, 128.0, 128.0) !=
                        QGR_STATUS_OK ||
                    qgr_display_list_fill(shared, 0) != QGR_STATUS_OK)
                    break;
            }
            CHECK(i == 16u &&
                      qgr_display_list_finish(shared) == QGR_STATUS_OK,
                  "finish shared list");
            memset(&first, 0, sizeof(first));
            memset(&second, 0, sizeof(second));
            first.list = second.list = shared;
            qw_pdf_raster_graphics_target_init(&first.target);
            first.target.width = 128;
            first.target.height = 128;
            first.target.origin_y = 128.0;
            second.target = first.target;
#if defined(_WIN32)
            HANDLE a = CreateThread(NULL, 0u, plain_worker, &first, 0u, NULL);
            HANDLE b = CreateThread(NULL, 0u, plain_worker, &second, 0u, NULL);
            if (a != NULL) {
                WaitForSingleObject(a, INFINITE);
                CloseHandle(a);
            }
            if (b != NULL) {
                WaitForSingleObject(b, INFINITE);
                CloseHandle(b);
            }
            CHECK(a != NULL && b != NULL, "start two concurrent renderers");
#else
            pthread_t a, b;
            int ca = pthread_create(&a, NULL, plain_worker, &first) == 0;
            int cb = pthread_create(&b, NULL, plain_worker, &second) == 0;
            if (ca) pthread_join(a, NULL);
            if (cb) pthread_join(b, NULL);
            CHECK(ca && cb, "start two concurrent renderers");
#endif
            CHECK(first.status == QW_STATUS_OK && second.status == QW_STATUS_OK &&
                      first.image.pixels != NULL && second.image.pixels != NULL &&
                      first.image.bytes == second.image.bytes &&
                      memcmp(first.image.pixels, second.image.pixels,
                             first.image.bytes) == 0,
                  "concurrent renders of one Graphics list agree pixel-for-pixel");
            qw_pdf_raster_image_free(&first.image);
            qw_pdf_raster_image_free(&second.image);
            qgr_display_list_destroy(shared);
        }
    }
    printf("pdf_raster_graphics_cancel_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
