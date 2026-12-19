/*
 * Glyph-cache and raster lifecycle benchmark.
 *
 * This tool drives the public view/raster API and reads the raster-internal
 * glyph-cache counters. It is a development and stress instrument, not part
 * of the installed SDK. All output is line-oriented `key=value` text so the
 * evidence scripts can aggregate it.
 *
 * Modes:
 *   phases   open, first render, repeated renders of one page
 *   sequence render every page twice (first vs warm, per-page and total)
 *   reopen   open/render/close cycles (low cache reuse, repeated handles)
 *   budget   render at increasing scales to fill and evict the glyph cache
 *   viewport compare a full-page render with a viewport crop
 *   stroke   single heavy stroke render (for dense-stroke regression work)
 *
 * Usage:
 *   raster_bench --pdf FILE [--mode phases] [--scale 1] [--repeats 8]
 *                [--cache on|off] [--loops 8] [--pages N]
 *                [--viewport x0 y0 x1 y1] [--rgba OUT]
 *
 * QW_PDF_RASTER_DATA_DIR is not needed: the PDF path is explicit.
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
#include <time.h>
#include <unistd.h>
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
        fprintf(stderr, "raster_bench: FAIL: %s\n", message);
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

static int write_rgba(const char *path, const QwPdfRasterImage *image) {
    FILE *file;
    if (path == NULL || image == NULL || image->pixels == NULL) return 0;
    file = fopen(path, "wb");
    if (file == NULL) return 0;
    if (fwrite(image->pixels, 1u, image->bytes, file) != image->bytes) {
        fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static void print_stats(const char *prefix) {
    QwGlyphCacheStats s;
    qw_glyph_cache_stats(&s);
    printf("%soutline_hits=%llu\n", prefix, (unsigned long long)s.outline_hits);
    printf("%soutline_misses=%llu\n", prefix, (unsigned long long)s.outline_misses);
    printf("%soutline_parses=%llu\n", prefix, (unsigned long long)s.outline_parses);
    printf("%smask_hits=%llu\n", prefix, (unsigned long long)s.mask_hits);
    printf("%smask_misses=%llu\n", prefix, (unsigned long long)s.mask_misses);
    printf("%smask_builds=%llu\n", prefix, (unsigned long long)s.mask_builds);
    printf("%sevictions=%llu\n", prefix, (unsigned long long)s.evictions);
    printf("%soutline_replacements=%llu\n", prefix,
           (unsigned long long)s.outline_replacements);
    printf("%smask_replacements=%llu\n", prefix,
           (unsigned long long)s.mask_replacements);
    printf("%sclears=%llu\n", prefix, (unsigned long long)s.clears);
    printf("%sdoc_changes=%llu\n", prefix, (unsigned long long)s.doc_changes);
    printf("%sbudget_denials=%llu\n", prefix, (unsigned long long)s.budget_denials);
    printf("%sdoc_token=%llu\n", prefix, (unsigned long long)s.doc_token);
    printf("%soutline_entries=%zu\n", prefix, s.outline_entries);
    printf("%smask_entries=%zu\n", prefix, s.mask_entries);
    printf("%sbytes=%zu\n", prefix, s.bytes);
    printf("%soccupied_bytes=%zu\n", prefix, s.occupied_bytes);
    printf("%sbudget=%zu\n", prefix, s.budget);
    printf("%senabled=%d\n", prefix, s.enabled);
}

typedef struct Options {
    const char *pdf;
    const char *mode;
    const char *rgba;
    double scale;
    double viewport[4];
    int has_viewport;
    int repeats;
    int loops;
    int pages;
    int cache;
} Options;

static void print_memory(const char *prefix) {
    long rss = -1, peak = -1;
    sample_memory(&rss, &peak);
    printf("%srss_kb=%ld\n", prefix, rss);
    printf("%speak_kb=%ld\n", prefix, peak);
    printf("%shandles=%ld\n", prefix, sample_handles());
}

static void options_init(Options *options) {
    memset(options, 0, sizeof(*options));
    options->mode = "phases";
    options->scale = 1.0;
    options->repeats = 8;
    options->loops = 8;
    options->pages = 0;
    options->cache = 1;
}

static int parse_args(int argc, char **argv, Options *options) {
    int i;
    options_init(options);
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--pdf") == 0 && i + 1 < argc) {
            options->pdf = argv[++i];
        } else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            options->mode = argv[++i];
        } else if (strcmp(argv[i], "--rgba") == 0 && i + 1 < argc) {
            options->rgba = argv[++i];
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            options->scale = strtod(argv[++i], NULL);
        } else if (strcmp(argv[i], "--repeats") == 0 && i + 1 < argc) {
            options->repeats = (int)strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--loops") == 0 && i + 1 < argc) {
            options->loops = (int)strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--pages") == 0 && i + 1 < argc) {
            options->pages = (int)strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--cache") == 0 && i + 1 < argc) {
            const char *value = argv[++i];
            if (strcmp(value, "on") == 0) options->cache = 1;
            else if (strcmp(value, "off") == 0) options->cache = 0;
            else return 0;
        } else if (strcmp(argv[i], "--viewport") == 0 && i + 4 < argc) {
            options->viewport[0] = strtod(argv[++i], NULL);
            options->viewport[1] = strtod(argv[++i], NULL);
            options->viewport[2] = strtod(argv[++i], NULL);
            options->viewport[3] = strtod(argv[++i], NULL);
            options->has_viewport = 1;
        } else {
            return 0;
        }
    }
    return options->pdf != NULL;
}

static QwStatus render_page(const QwPdfViewDoc *doc, size_t page,
                            const Options *options, double scale,
                            QwPdfRasterImage *image) {
    QwPdfRasterOptions raster;
    qw_pdf_raster_options_init(&raster);
    raster.scale = scale;
    if (options->has_viewport) {
        raster.has_viewport = 1;
        raster.viewport_x0 = options->viewport[0];
        raster.viewport_y0 = options->viewport[1];
        raster.viewport_x1 = options->viewport[2];
        raster.viewport_y1 = options->viewport[3];
    }
    return qw_pdf_raster_page(doc, page, &raster, image);
}

static QwPdfViewDoc *open_pdf(const Options *options) {
    QwPdfViewOptions view;
    QwPdfViewDoc *doc = NULL;
    qw_pdf_view_options_init(&view);
    if (qw_pdf_view_open_file(options->pdf, &view, &doc, NULL) != QW_STATUS_OK)
        return NULL;
    return doc;
}

static int run_phases(const Options *options) {
    QwPdfViewDoc *doc;
    QwPdfRasterImage first = {0}, again = {0};
    double t_open, t_first;
    double *warm;
    int i, identical = 1;
    const char *rgba_path = options->rgba;

    qw_glyph_cache_reset_stats();
    t_open = now_ms();
    doc = open_pdf(options);
    t_open = now_ms() - t_open;
    check(doc != NULL, "open fixture");
    if (doc == NULL) return 0;
    printf("pages=%zu\n", qw_pdf_view_page_count(doc));
    printf("open_ms=%.3f\n", t_open);

    t_first = now_ms();
    check(render_page(doc, 0u, options, options->scale, &first) == QW_STATUS_OK,
          "first render");
    t_first = now_ms() - t_first;
    printf("first_ms=%.3f\n", t_first);
    printf("w=%d\n", first.width);
    printf("h=%d\n", first.height);
    printf("bytes=%zu\n", first.bytes);
    printf("pix_fnv=%016llx\n", (unsigned long long)pixels_fnv(&first));

    warm = (double *)calloc((size_t)(options->repeats > 0 ? options->repeats : 1),
                            sizeof(*warm));
    if (warm == NULL) { qw_pdf_raster_image_free(&first); qw_pdf_view_close(doc); return 0; }
    for (i = 0; i < options->repeats; ++i) {
        double t = now_ms();
        check(render_page(doc, 0u, options, options->scale, &again) == QW_STATUS_OK,
              "repeat render");
        warm[i] = now_ms() - t;
        if (again.bytes != first.bytes ||
            (again.bytes && memcmp(again.pixels, first.pixels, first.bytes) != 0))
            identical = 0;
        qw_pdf_raster_image_free(&again);
    }
    printf("identical=%d\n", identical);
    for (i = 0; i < options->repeats; ++i)
        printf("warm_%d_ms=%.3f\n", i + 1, warm[i]);
    if (options->repeats > 0) {
        double sum = 0.0, max = 0.0;
        for (i = 0; i < options->repeats; ++i) { sum += warm[i]; if (warm[i] > max) max = warm[i]; }
        printf("warm_mean_ms=%.3f\n", sum / options->repeats);
        printf("warm_max_ms=%.3f\n", max);
    }
    if (rgba_path != NULL) {
        if (write_rgba(rgba_path, &first)) printf("rgba=%s\n", rgba_path);
    }
    print_stats("stats.");
    print_memory("mem.");
    free(warm);
    qw_pdf_raster_image_free(&first);
    qw_pdf_view_close(doc);
    return failures == 0;
}

static int run_sequence(const Options *options) {
    QwPdfViewDoc *doc;
    size_t count, page;
    double total_first = 0.0, total_warm = 0.0;
    int identical_pages = 0;
    int rendered = 0;

    qw_glyph_cache_reset_stats();
    doc = open_pdf(options);
    check(doc != NULL, "open sequence fixture");
    if (doc == NULL) return 0;
    count = qw_pdf_view_page_count(doc);
    if (options->pages > 0 && (size_t)options->pages < count)
        count = (size_t)options->pages;
    printf("pages=%zu\n", count);
    for (page = 0u; page < count; ++page) {
        QwPdfRasterImage first = {0}, warm = {0};
        double t_first, t_warm;
        int identical = 1;
        t_first = now_ms();
        check(render_page(doc, page, options, options->scale, &first) == QW_STATUS_OK,
              "sequence first render");
        t_first = now_ms() - t_first;
        t_warm = now_ms();
        check(render_page(doc, page, options, options->scale, &warm) == QW_STATUS_OK,
              "sequence warm render");
        t_warm = now_ms() - t_warm;
        if (warm.bytes != first.bytes ||
            (warm.bytes && memcmp(warm.pixels, first.pixels, first.bytes) != 0))
            identical = 0;
        identical_pages += identical;
        ++rendered;
        total_first += t_first;
        total_warm += t_warm;
        printf("page=%zu first_ms=%.3f warm_ms=%.3f w=%d h=%d bytes=%zu "
               "pix_fnv=%016llx identical=%d\n",
               page, t_first, t_warm, first.width, first.height, first.bytes,
               (unsigned long long)pixels_fnv(&first), identical);
        qw_pdf_raster_image_free(&first);
        qw_pdf_raster_image_free(&warm);
    }
    printf("rendered=%d identical_pages=%d total_first_ms=%.3f total_warm_ms=%.3f\n",
           rendered, identical_pages, total_first, total_warm);
    print_stats("stats.");
    print_memory("mem.");
    qw_pdf_view_close(doc);
    return failures == 0;
}

static int run_reopen(const Options *options) {
    int loop;
    double total_open = 0.0, total_render = 0.0;
    int identical = 1;
    QwPdfRasterImage reference = {0};
    int have_reference = 0;
    long handles0 = sample_handles();

    qw_glyph_cache_reset_stats();
    for (loop = 0; loop < options->loops; ++loop) {
        QwPdfViewDoc *doc;
        QwPdfRasterImage image = {0};
        double t_open, t_render;
        t_open = now_ms();
        doc = open_pdf(options);
        t_open = now_ms() - t_open;
        if (doc == NULL) { check(0, "reopen fixture"); continue; }
        t_render = now_ms();
        check(render_page(doc, 0u, options, options->scale, &image) == QW_STATUS_OK,
              "reopen render");
        t_render = now_ms() - t_render;
        total_open += t_open;
        total_render += t_render;
        if (!have_reference && image.pixels != NULL) {
            reference = image;
            have_reference = 1;
        } else {
            if (!image.pixels || image.bytes != reference.bytes ||
                memcmp(image.pixels, reference.pixels, reference.bytes) != 0)
                identical = 0;
            qw_pdf_raster_image_free(&image);
        }
        qw_pdf_view_close(doc);
    }
    printf("loops=%d identical=%d total_open_ms=%.3f total_render_ms=%.3f "
           "mean_open_ms=%.3f mean_render_ms=%.3f\n",
           options->loops, identical, total_open, total_render,
           options->loops ? total_open / options->loops : 0.0,
           options->loops ? total_render / options->loops : 0.0);
    printf("handles_start=%ld handles_end=%ld\n", handles0, sample_handles());
    print_stats("stats.");
    print_memory("mem.");
    if (have_reference) qw_pdf_raster_image_free(&reference);
    return failures == 0;
}

static int run_budget(const Options *options) {
    static const double scales[] = {0.5, 1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0,
                                    12.0, 16.0, 20.0, 24.0};
    QwPdfViewDoc *doc;
    size_t i;
    uint64_t reference = 0u;
    int have_reference = 0;

    qw_glyph_cache_reset_stats();
    doc = open_pdf(options);
    check(doc != NULL, "budget fixture");
    if (doc == NULL) return 0;
    for (i = 0u; i < sizeof(scales) / sizeof(scales[0]); ++i) {
        QwPdfRasterImage image = {0};
        QwGlyphCacheStats s;
        double t = now_ms();
        check(render_page(doc, 0u, options, scales[i], &image) == QW_STATUS_OK,
              "budget render");
        t = now_ms() - t;
        if (+i == 2u) {
            reference = pixels_fnv(&image);
            have_reference = 1;
        }
        qw_glyph_cache_stats(&s);
        printf("scale=%.2f ms=%.3f w=%d h=%d bytes=%zu pix_fnv=%016llx "
               "outline_entries=%zu mask_entries=%zu occupied_bytes=%zu "
               "evictions=%llu denials=%llu\n",
               scales[i], t, image.width, image.height, image.bytes,
               (unsigned long long)pixels_fnv(&image), s.outline_entries,
               s.mask_entries, s.occupied_bytes,
               (unsigned long long)s.evictions,
               (unsigned long long)s.budget_denials);
        qw_pdf_raster_image_free(&image);
    }
    printf("have_reference=%d reference_fnv=%016llx\n", have_reference,
           (unsigned long long)reference);
    print_stats("stats.");
    print_memory("mem.");
    qw_pdf_view_close(doc);
    return failures == 0;
}

static int run_viewport(const Options *options) {
    QwPdfViewDoc *doc;
    QwPdfRasterImage full = {0}, tile = {0};
    QwPdfRasterOptions raster;
    int equal = 0;
    double t_full, t_tile;

    qw_glyph_cache_reset_stats();
    doc = open_pdf(options);
    check(doc != NULL, "viewport fixture");
    if (doc == NULL) return 0;
    qw_pdf_raster_options_init(&raster);
    raster.scale = options->scale;
    t_full = now_ms();
    check(qw_pdf_raster_page(doc, 0u, &raster, &full) == QW_STATUS_OK,
          "viewport full render");
    t_full = now_ms() - t_full;
    {
        QwPdfRasterImage full_warm = {0};
        double t = now_ms();
        check(qw_pdf_raster_page(doc, 0u, &raster, &full_warm) == QW_STATUS_OK,
              "viewport full warm render");
        t = now_ms() - t;
        printf("full_first_ms=%.3f full_warm_ms=%.3f pix_fnv=%016llx\n",
               t_full, t, (unsigned long long)pixels_fnv(&full));
        qw_pdf_raster_image_free(&full_warm);
    }
    if (options->has_viewport) {
        raster.has_viewport = 1;
        raster.viewport_x0 = options->viewport[0];
        raster.viewport_y0 = options->viewport[1];
        raster.viewport_x1 = options->viewport[2];
        raster.viewport_y1 = options->viewport[3];
    } else {
        raster.has_viewport = 1;
        raster.viewport_x0 = 20.0;
        raster.viewport_y0 = 10.0;
        raster.viewport_x1 = 80.0;
        raster.viewport_y1 = 50.0;
    }
    t_tile = now_ms();
    check(qw_pdf_raster_page(doc, 0u, &raster, &tile) == QW_STATUS_OK,
          "viewport tile render");
    t_tile = now_ms() - t_tile;
    printf("tile_first_ms=%.3f w=%d h=%d bytes=%zu pix_fnv=%016llx\n",
           t_tile, tile.width, tile.height, tile.bytes,
           (unsigned long long)pixels_fnv(&tile));
    if (full.width > 0 && full.height > 0 && tile.width > 0 && tile.height > 0) {
        /* Compare against the corresponding crop of the full page at the same
         * device origin. Integer-aligned viewport only for this tool. */
        int x0 = (int)llround((options->has_viewport ? options->viewport[0]
                                                    : 20.0) * options->scale);
        int y0 = (int)llround((options->has_viewport ? options->viewport[1]
                                                    : 10.0) * options->scale);
        equal = 1;
        if (x0 >= 0 && y0 >= 0 && x0 + tile.width <= full.width &&
            y0 + tile.height <= full.height) {
            int y;
            for (y = 0; y < tile.height && equal; ++y) {
                const uint8_t *a = tile.pixels + (size_t)y * (size_t)tile.width * 4u;
                const uint8_t *b = full.pixels +
                    ((size_t)(y0 + y) * (size_t)full.width + (size_t)x0) * 4u;
                if (memcmp(a, b, (size_t)tile.width * 4u) != 0) equal = 0;
            }
        } else {
            equal = 0;
        }
    }
    printf("viewport_equal=%d\n", equal);
    print_stats("stats.");
    print_memory("mem.");
    qw_pdf_raster_image_free(&tile);
    qw_pdf_raster_image_free(&full);
    qw_pdf_view_close(doc);
    return failures == 0;
}

static int run_stroke(const Options *options) {
    QwPdfViewDoc *doc;
    QwPdfRasterImage image = {0};
    double t;
    int ok;

    qw_glyph_cache_reset_stats();
    doc = open_pdf(options);
    check(doc != NULL, "stroke fixture");
    if (doc == NULL) return 0;
    t = now_ms();
    ok = render_page(doc, 0u, options, options->scale, &image) == QW_STATUS_OK;
    t = now_ms() - t;
    check(ok, "stroke render");
    printf("first_ms=%.3f w=%d h=%d bytes=%zu pix_fnv=%016llx\n",
           t, image.width, image.height, image.bytes,
           (unsigned long long)pixels_fnv(&image));
    if (options->rgba != NULL && write_rgba(options->rgba, &image))
        printf("rgba=%s\n", options->rgba);
    print_stats("stats.");
    print_memory("mem.");
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
    return failures == 0;
}

int main(int argc, char **argv) {
    Options options;
    int ok;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (!parse_args(argc, argv, &options)) {
        fprintf(stderr,
                "usage: %s --pdf FILE [--mode phases|sequence|reopen|budget|"
                "viewport|stroke] [--scale S] [--repeats N] [--loops N] "
                "[--pages N] [--cache on|off] [--viewport x0 y0 x1 y1] "
                "[--rgba OUT]\n", argv[0]);
        return 2;
    }
    printf("mode=%s cache=%s scale=%.3f repeats=%d loops=%d\n", options.mode,
           options.cache ? "on" : "off", options.scale, options.repeats,
           options.loops);
    qw_glyph_cache_set_enabled(options.cache);
    if (strcmp(options.mode, "phases") == 0)
        ok = run_phases(&options);
    else if (strcmp(options.mode, "sequence") == 0)
        ok = run_sequence(&options);
    else if (strcmp(options.mode, "reopen") == 0)
        ok = run_reopen(&options);
    else if (strcmp(options.mode, "budget") == 0)
        ok = run_budget(&options);
    else if (strcmp(options.mode, "viewport") == 0)
        ok = run_viewport(&options);
    else if (strcmp(options.mode, "stroke") == 0)
        ok = run_stroke(&options);
    else {
        fprintf(stderr, "unknown mode: %s\n", options.mode);
        return 2;
    }
    qw_glyph_cache_set_enabled(1);
    printf("checks=%d failures=%d\n", checks, failures);
    return ok ? 0 : 1;
}
