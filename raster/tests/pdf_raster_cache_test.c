/*
 * Glyph-cache isolation, statistics, budget and cancellation-consistency test.
 *
 * The test exercises the raster-internal cache counters directly. It checks:
 *   - cold/warm renders are byte-identical and warm renders stop re-parsing
 *     glyph outlines;
 *   - disabling the cache still produces identical pixels and all lookups miss;
 *   - scale/subpixel-phase variants of the same glyph coexist and hit again;
 *   - changing the document clears the store and never reuses another
 *     document's entries;
 *   - filled and fractional viewport renders match the full-page crop with the
 *     cache enabled and disabled;
 *   - a cache budget overrun evicts entries without changing pixels;
 *   - a cancelled render never leaves a partial outline or mask that would
 *     corrupt a later render.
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
#else
#include <pthread.h>
#include <time.h>
#endif

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#include "../src/pdf_raster_private.h"

static int checks;
static int failures;

static void check(int condition, const char *message) {
    ++checks;
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_raster_cache_test: FAIL: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewOptions options;
    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    qw_pdf_view_options_init(&options);
    if (qw_pdf_view_open_file(path, &options, &doc, NULL) != QW_STATUS_OK) {
        fprintf(stderr, "pdf_raster_cache_test: cannot open %s\n", path);
        return NULL;
    }
    return doc;
}

static QwStatus render(const QwPdfViewDoc *doc, double scale, int has_viewport,
                       const double viewport[4], QwPdfRasterImage *image) {
    QwPdfRasterOptions options;
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    if (has_viewport) {
        options.has_viewport = 1;
        options.viewport_x0 = viewport[0];
        options.viewport_y0 = viewport[1];
        options.viewport_x1 = viewport[2];
        options.viewport_y1 = viewport[3];
    }
    return qw_pdf_raster_page(doc, 0u, &options, image);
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
    return a->width == b->width && a->height == b->height &&
           a->bytes == b->bytes && a->pixels != NULL && b->pixels != NULL &&
           memcmp(a->pixels, b->pixels, a->bytes) == 0;
}

static void begin_case(const char *name) {
    qw_glyph_cache_set_enabled(1);
    qw_glyph_cache_reset_stats();
    printf("case: %s\n", name);
}

/* Cold/warm equality, parse counts, mask hits and the cache-disabled path. */
static void test_cold_warm_and_disabled(void) {
    static const struct Case {
        const char *name;
        double scale;
        unsigned max_warm_parses;
        int expect_mask_hits;
    } cases[] = {
        {"text-repeated.pdf", 4.0, 0u, 1},
        {"glyph-winding.pdf", 4.0, 0u, 1},
        {"glyph-stroke.pdf", 4.0, 0u, 1},
        {"text-modes.pdf", 4.0, 3u, 1},
        {"text-type0-cff.pdf", 4.0, 2u, 1},
    };
    size_t i;

    begin_case("cold/warm and disabled");
    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        QwPdfViewDoc *doc = open_fixture(cases[i].name);
        QwPdfRasterImage cold = {0}, warm = {0}, off = {0};
        QwGlyphCacheStats before, after_warm, after_off;
        unsigned warm_parses;
        check(doc != NULL, cases[i].name);
        if (doc == NULL) continue;
        qw_glyph_cache_reset_stats();
        check(render(doc, cases[i].scale, 0, NULL, &cold) == QW_STATUS_OK,
              "cold render");
        qw_glyph_cache_stats(&before);
        check(before.outline_parses > 0u || before.mask_builds > 0u,
              "cold render builds glyph entries");
        check(render(doc, cases[i].scale, 0, NULL, &warm) == QW_STATUS_OK,
              "warm render");
        qw_glyph_cache_stats(&after_warm);
        check(same_image(&cold, &warm), "warm render is byte-identical");
        warm_parses = (unsigned)(after_warm.outline_parses -
                                 before.outline_parses);
        check(warm_parses <= cases[i].max_warm_parses,
              "warm render does not re-parse cached outlines");
        check(!cases[i].expect_mask_hits ||
                  after_warm.mask_hits > before.mask_hits,
              "warm render hits the coverage cache");
        check(after_warm.outline_hits + after_warm.mask_hits > 0u ||
                  after_warm.mask_builds > 0u,
              "cache reports hits or stored entries");
        printf("  %s cold_parses=%llu warm_parses_delta=%u mask_hits_delta=%llu\n",
               cases[i].name, (unsigned long long)before.outline_parses,
               warm_parses,
               (unsigned long long)(after_warm.mask_hits - before.mask_hits));

        /* Disable the cache: pixels stay identical and every lookup misses. */
        qw_glyph_cache_set_enabled(0);
        qw_glyph_cache_reset_stats();
        check(render(doc, cases[i].scale, 0, NULL, &off) == QW_STATUS_OK,
              "cache-disabled render");
        qw_glyph_cache_stats(&after_off);
        check(same_image(&cold, &off),
              "cache-disabled render matches the cached render");
        check(after_off.enabled == 0, "stats report disabled cache");
        check(after_off.outline_hits == 0u && after_off.mask_hits == 0u,
              "cache-disabled lookups never hit");
        check(after_off.outline_entries == 0u &&
                  after_off.mask_entries == 0u && after_off.bytes == 0u,
              "cache-disabled render stores no entries");
        check(after_off.outline_parses >= before.outline_parses,
              "cache-disabled render re-parses outlines");
        check(after_off.mask_builds == 0u,
              "cache-disabled render stores no coverage masks");
        qw_glyph_cache_set_enabled(1);
        qw_pdf_raster_image_free(&cold);
        qw_pdf_raster_image_free(&warm);
        qw_pdf_raster_image_free(&off);
        qw_pdf_view_close(doc);
    }
}

/* Scale and subpixel-phase variants must coexist in the cache and hit again. */
static void test_scale_variants(void) {
    static const double scales[] = {1.0, 1.37, 4.0};
    QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
    QwPdfRasterImage first[3] = {{0}, {0}, {0}};
    size_t i;
    unsigned pass1, pass2, delta;
    QwGlyphCacheStats before, after;

    begin_case("scale and phase variants");
    check(doc != NULL, "variant fixture opens");
    if (doc == NULL) return;
    qw_glyph_cache_reset_stats();
    for (i = 0u; i < 3u; ++i)
        check(render(doc, scales[i], 0, NULL, &first[i]) == QW_STATUS_OK,
              "variant cold render");
    qw_glyph_cache_stats(&before);
    pass1 = (unsigned)before.outline_parses;
    for (i = 0u; i < 3u; ++i) {
        QwPdfRasterImage again = {0};
        check(render(doc, scales[i], 0, NULL, &again) == QW_STATUS_OK,
              "variant warm render");
        check(same_image(&first[i], &again), "variant warm render matches");
        qw_pdf_raster_image_free(&again);
    }
    qw_glyph_cache_stats(&after);
    pass2 = (unsigned)after.outline_parses;
    delta = pass2 - pass1;
    check(after.outline_entries >= 3u,
          "scale variants occupy distinct entries");
    check(after.mask_hits > before.mask_hits,
          "second pass hits the coverage cache");
    check(delta <= 2u, "second pass re-parses at most edge glyphs");
    printf("  variants: outline_entries=%zu mask_entries=%zu parses=%u+%u\n",
           after.outline_entries, after.mask_entries, pass1, delta);
    for (i = 0u; i < 3u; ++i) qw_pdf_raster_image_free(&first[i]);
    qw_pdf_view_close(doc);
}

/* Switching between live documents must clear the store and never satisfy a
 * lookup from another document's entries. After close/reopen the pixels must
 * still match the reference: a re-opened handle may reuse identical-font
 * entries at most, never a different font's data. The qwv wrapper releases the
 * store eagerly on close (covered by its own lifecycle test). */
static void test_document_isolation(void) {
    static const char *names[] = {"glyph-winding.pdf", "text-repeated.pdf"};
    QwPdfRasterImage reference[2] = {{0}, {0}};
    QwPdfViewDoc *docs[2] = {NULL, NULL};
    QwGlyphCacheStats stats;
    uint64_t tokens[2] = {0, 0};
    int round, which;
    unsigned parses[2] = {0, 0};
    unsigned changes = 0u;

    begin_case("document isolation");
    qw_glyph_cache_reset_stats();
    for (which = 0; which < 2; ++which) {
        docs[which] = open_fixture(names[which]);
        check(docs[which] != NULL, "isolation fixture opens");
    }
    if (docs[0] == NULL || docs[1] == NULL) {
        if (docs[0] != NULL) qw_pdf_view_close(docs[0]);
        if (docs[1] != NULL) qw_pdf_view_close(docs[1]);
        return;
    }
    /* Reference renders first (doc 0 is current; doc 1 switches the store). */
    for (which = 0; which < 2; ++which) {
        check(render(docs[which], 4.0, 0, NULL, &reference[which]) == QW_STATUS_OK,
              "isolation reference render");
    }
    qw_glyph_cache_stats(&stats);
    tokens[0] = stats.doc_token;
    check(stats.doc_changes >= 1u, "second live document clears the store");
    check(stats.outline_entries <= 64u && stats.mask_entries <= 64u,
          "a switched document starts without the other's entries");

    /* Alternate the live documents. Each switch must miss the other
     * document's entries (its font identity differs) and clear the store. */
    for (round = 0; round < 6; ++round) {
        QwPdfRasterImage image = {0};
        QwGlyphCacheStats before;
        which = round % 2;
        qw_glyph_cache_stats(&before);
        check(render(docs[which], 4.0, 0, NULL, &image) == QW_STATUS_OK,
              "isolation render");
        check(same_image(&reference[which], &image),
              "document switch reproduces reference pixels");
        qw_glyph_cache_stats(&stats);
        parses[which] = (unsigned)(stats.outline_parses - before.outline_parses);
        check(parses[which] >= 1u,
              "switched document never hits another document's glyph entries");
        if (which == 0) tokens[1] = stats.doc_token;
        changes = (unsigned)stats.doc_changes;
        qw_pdf_raster_image_free(&image);
    }
    check(tokens[0] != 0u && tokens[1] != 0u,
          "documents receive nonzero cache tokens");
    check(changes >= 4u, "every live document switch clears the store");
    qw_pdf_view_close(docs[0]);
    qw_pdf_view_close(docs[1]);

    /* Repeated close/reopen (allocator addresses may be reused): pixels must
     * stay exact and no different-font entry may be used. */
    for (round = 0; round < 8; ++round) {
        QwPdfViewDoc *doc;
        QwPdfRasterImage image = {0};
        which = round % 2;
        doc = open_fixture(names[which]);
        check(doc != NULL, "reopened isolation fixture");
        if (doc == NULL) continue;
        check(render(doc, 4.0, 0, NULL, &image) == QW_STATUS_OK,
              "reopened render");
        check(same_image(&reference[which], &image),
              "reopened document reproduces reference pixels");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    qw_glyph_cache_stats(&stats);
    printf("  isolation: doc_changes=%llu tokens=%llu/%llu "
           "last_parses=%u/%u\n",
           (unsigned long long)stats.doc_changes,
           (unsigned long long)tokens[0], (unsigned long long)tokens[1],
           parses[0], parses[1]);
    qw_pdf_raster_image_free(&reference[0]);
    qw_pdf_raster_image_free(&reference[1]);
}

/* Full-page and viewport renders must agree with the cache on and off. */
static void test_viewport_full_equality(void) {
    static const double viewport[4] = {20.0, 20.0, 80.0, 60.0};
    QwPdfViewDoc *doc = open_fixture("glyph-winding.pdf");
    QwPdfRasterImage full[2] = {{0}, {0}}, tile[2] = {{0}, {0}};
    int mode;

    begin_case("viewport/full consistency");
    check(doc != NULL, "viewport fixture opens");
    if (doc == NULL) return;
    for (mode = 0; mode < 2; ++mode) {
        int cache_on = mode == 0;
        qw_glyph_cache_set_enabled(cache_on);
        qw_glyph_cache_reset_stats();
        check(render(doc, 1.5, 0, NULL, &full[mode]) == QW_STATUS_OK,
              "full render");
        check(render(doc, 1.5, 1, viewport, &tile[mode]) == QW_STATUS_OK,
              "viewport render");
        check(tile[mode].width == 90 && tile[mode].height == 60,
              "viewport extent");
        {
            int y, equal = 1;
            for (y = 0; y < tile[mode].height && equal; ++y) {
                const uint8_t *row = tile[mode].pixels +
                    (size_t)y * (size_t)tile[mode].width * 4u;
                const uint8_t *crop = full[mode].pixels +
                    ((size_t)(30 + y) * (size_t)full[mode].width + 30u) * 4u;
                if (memcmp(row, crop, (size_t)tile[mode].width * 4u) != 0)
                    equal = 0;
            }
            check(equal, "viewport equals the full-page crop");
        }
        if (cache_on) {
            /* A tile render first must not poison a later full-page render. */
            QwPdfRasterImage again = {0};
            check(render(doc, 1.5, 0, NULL, &again) == QW_STATUS_OK,
                  "full render after tile");
            check(same_image(&full[mode], &again),
                  "tile render cannot poison the full-page path");
            qw_pdf_raster_image_free(&again);
        }
    }
    qw_glyph_cache_set_enabled(1);
    for (mode = 0; mode < 2; ++mode) {
        qw_pdf_raster_image_free(&full[mode]);
        qw_pdf_raster_image_free(&tile[mode]);
    }
    qw_pdf_view_close(doc);
}

/* Many distinct glyph/scale entries must evict under the 4 MiB budget and
 * still reproduce the same pixels afterwards. */
static void test_cache_budget(void) {
    static const double scales[] = {0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0,
                                    12.0, 16.0, 20.0, 24.0};
    QwPdfViewDoc *doc = open_fixture("text-type0-cff.pdf");
    QwPdfRasterImage reference = {0}, again = {0};
    QwGlyphCacheStats stats;
    size_t i;
    uint64_t reference_hash = 0u;

    begin_case("cache budget eviction");
    check(doc != NULL, "budget fixture opens");
    if (doc == NULL) return;
    qw_glyph_cache_set_enabled(1);
    qw_glyph_cache_reset_stats();
    for (i = 0u; i < sizeof(scales) / sizeof(scales[0]); ++i) {
        QwPdfRasterImage image = {0};
        check(render(doc, scales[i], 0, NULL, &image) == QW_STATUS_OK,
              "budget scale render");
        if (scales[i] == 4.0 && reference.pixels == NULL) {
            reference = image;
            reference_hash = pixels_fnv(&reference);
        } else {
            qw_pdf_raster_image_free(&image);
        }
    }
    qw_glyph_cache_stats(&stats);
    check(stats.evictions > 0u, "cache reaches its budget and evicts");
    check(stats.occupied_bytes <= stats.budget,
          "cache stays within its byte budget");
    check(stats.budget_denials == 0u, "entries fit after eviction");
    check(stats.enabled == 1, "cache remains enabled");
    check(render(doc, 4.0, 0, NULL, &again) == QW_STATUS_OK,
          "post-eviction render");
    check(again.bytes == reference.bytes &&
              pixels_fnv(&again) == reference_hash,
          "post-eviction pixels match the reference");
    printf("  budget: occupied=%zu/%zu evictions=%llu denials=%llu\n",
           stats.occupied_bytes, stats.budget,
           (unsigned long long)stats.evictions,
           (unsigned long long)stats.budget_denials);
    qw_pdf_raster_image_free(&again);
    qw_pdf_raster_image_free(&reference);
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

/* Cancellation must never cache a partial outline or mask. */
static void test_cancel_consistency(void) {
    QwPdfViewDoc *doc;
    QwPdfRasterImage reference = {0}, after = {0};
    QwPdfRasterOptions options;
    QwPdfViewOpId operation = QW_PDF_VIEW_OP_NONE;
    CancelState state;
    QwStatus status;
    int cancelled = 0;

    begin_case("cancellation cache safety");
    qw_glyph_cache_set_enabled(1);
    qw_glyph_cache_reset_stats();
    doc = open_fixture("text-type0-cff.pdf");
    check(doc != NULL, "cancel fixture opens");
    if (doc == NULL) return;
    qw_pdf_raster_options_init(&options);
    options.scale = 24.0;
    check(qw_pdf_raster_page(doc, 0u, &options, &reference) == QW_STATUS_OK,
          "cancel reference render");

    check(qw_pdf_view_op_open(&operation) == QW_STATUS_OK, "operation open");
    state.operation = operation;
    state.delay_ms = 1;
    state.result = -1;
    {
        QwPdfRasterImage image = {0};
#if defined(_WIN32)
        HANDLE thread = CreateThread(NULL, 0, cancel_thread_main, &state, 0, NULL);
        status = qw_pdf_raster_page_op(doc, 0u, &options, operation, &image);
        if (thread != NULL) {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
#else
        pthread_t thread;
        if (pthread_create(&thread, NULL, cancel_thread_main, &state) == 0) {
            status = qw_pdf_raster_page_op(doc, 0u, &options, operation, &image);
            pthread_join(thread, NULL);
        } else {
            status = qw_pdf_raster_page_op(doc, 0u, &options, operation, &image);
        }
#endif
        cancelled = status == QW_STATUS_ERR_CANCELLED;
        check(status == QW_STATUS_ERR_CANCELLED || status == QW_STATUS_OK,
              "interrupted render returns cancelled or completed");
        if (cancelled)
            check(image.pixels == NULL, "cancelled render returns no pixels");
        qw_pdf_raster_image_free(&image);
    }
    check(qw_pdf_view_op_release(operation) == QW_PDF_VIEW_RELEASE_DONE,
          "operation release");

    /* A later normal render must reproduce the pre-cancel reference exactly,
     * even if the cancelled pass stored some complete glyph entries. */
    check(qw_pdf_raster_page(doc, 0u, &options, &after) == QW_STATUS_OK,
          "post-cancel render");
    check(same_image(&reference, &after),
          "cancel never poisons the glyph cache");
    printf("  cancel: cancelled=%d cancel_call=%d post_pix_fnv=%016llx\n",
           cancelled, state.result,
           (unsigned long long)pixels_fnv(&after));
    qw_pdf_raster_image_free(&after);
    qw_pdf_raster_image_free(&reference);
    qw_pdf_view_close(doc);
}

int main(void) {
#ifdef QUIREWISE_PDF_USE_GRAPHICS
    if (getenv("QW_TEST_GRAPHICS_TEXT")) qw_raster_graphics_set_text_enabled(1);
#endif
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    test_cold_warm_and_disabled();
    test_scale_variants();
    test_document_isolation();
    test_viewport_full_equality();
    test_cache_budget();
    test_cancel_consistency();
    printf("pdf_raster_cache_test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
