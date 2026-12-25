/*
 * Decoded-image cache correctness, persistence, budget and eviction test.
 *
 * Repeated IMAGE draws use one DCTDecode stream. With the cache disabled every
 * draw enters the codec; with it enabled the first draw decodes and stores,
 * the remaining 99 hit, and a second page render (new display list) hits all
 * 100. Pixel hashes must match the cache-disabled render. Small byte budgets
 * force LRU eviction and oversized-entry denials without changing pixels.
 * Existing JP2/JBIG2 fixtures are rendered twice to cover their cache paths.
 */

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/jpeg/jpeg.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#include "../src/pdf_raster_private.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                           \
    do {                                                                    \
        ++checks;                                                           \
        if (!(condition)) {                                                 \
            ++failures;                                                     \
            fprintf(stderr, "pdf_raster_image_cache_test: %s\n", message); \
        }                                                                   \
    } while (0)

typedef struct PdfBuilder {
    unsigned char *data;
    size_t size;
    size_t capacity;
    size_t offsets[32];
    int object_count;
    int failed;
} PdfBuilder;

static void pdf_free(PdfBuilder *b) {
    free(b->data);
    memset(b, 0, sizeof(*b));
}

static void pdf_append(PdfBuilder *b, const void *data, size_t size) {
    if (b->failed) return;
    if (size > SIZE_MAX - b->size) {
        b->failed = 1;
        return;
    }
    if (b->size + size > b->capacity) {
        size_t next = b->capacity == 0u ? 1024u : b->capacity;
        unsigned char *grown;
        while (next < b->size + size) {
            if (next > SIZE_MAX / 2u) {
                b->failed = 1;
                return;
            }
            next *= 2u;
        }
        grown = (unsigned char *)realloc(b->data, next);
        if (grown == NULL) {
            b->failed = 1;
            return;
        }
        b->data = grown;
        b->capacity = next;
    }
    if (size != 0u) memcpy(b->data + b->size, data, size);
    b->size += size;
}

static void pdf_printf(PdfBuilder *b, const char *format, ...) {
    char stack[512];
    va_list args;
    int needed;
    if (b->failed) return;
    va_start(args, format);
    needed = vsnprintf(stack, sizeof(stack), format, args);
    va_end(args);
    if (needed < 0) {
        b->failed = 1;
        return;
    }
    if ((size_t)needed < sizeof(stack)) {
        pdf_append(b, stack, (size_t)needed);
        return;
    }
    {
        char *heap = (char *)malloc((size_t)needed + 1u);
        if (heap == NULL) {
            b->failed = 1;
            return;
        }
        va_start(args, format);
        (void)vsnprintf(heap, (size_t)needed + 1u, format, args);
        va_end(args);
        pdf_append(b, heap, (size_t)needed);
        free(heap);
    }
}

static void pdf_object_begin(PdfBuilder *b, int number) {
    if (number <= 0 || number >= (int)(sizeof(b->offsets) /
                                       sizeof(b->offsets[0]))) {
        b->failed = 1;
        return;
    }
    b->offsets[number] = b->size;
    if (number > b->object_count) b->object_count = number;
    pdf_printf(b, "%d 0 obj\n", number);
}

static void pdf_object_end(PdfBuilder *b) {
    pdf_append(b, "\nendobj\n", 8u);
}

static void pdf_plain_object(PdfBuilder *b, int number, const char *body) {
    pdf_object_begin(b, number);
    pdf_append(b, body, strlen(body));
    pdf_object_end(b);
}

static void pdf_stream_object(PdfBuilder *b, int number, const char *dict,
                              const void *payload, size_t size) {
    pdf_object_begin(b, number);
    pdf_printf(b, "<< %s /Length %zu >>\nstream\n", dict, size);
    pdf_append(b, payload, size);
    pdf_append(b, "\nendstream", 10u);
    pdf_object_end(b);
}

static void pdf_finish(PdfBuilder *b) {
    size_t xref;
    int i;
    if (b->failed) return;
    xref = b->size;
    pdf_printf(b, "xref\n0 %d\n", b->object_count + 1);
    pdf_append(b, "0000000000 65535 f \n", 20u);
    for (i = 1; i <= b->object_count; ++i) {
        pdf_printf(b, "%010zu 00000 n \n", b->offsets[i]);
    }
    pdf_printf(b,
               "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%zu\n%%%%EOF\n",
               b->object_count + 1, xref);
}

static QwPdfViewDoc *open_pdf(const PdfBuilder *b) {
    QwPdfViewDoc *doc = NULL;
    QwError error;
    if (b->failed ||
        qw_pdf_view_open_memory(b->data, b->size, NULL, &doc, &error) !=
            QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static int encode_color_jpeg(uint32_t width, uint32_t height, unsigned seed,
                             unsigned offset, uint8_t **out_data,
                             size_t *out_size) {
    size_t count = (size_t)width * (size_t)height * 3u;
    uint8_t *pixels = (uint8_t *)malloc(count);
    size_t i;
    QwStatus status;
    if (pixels == NULL) return 0;
    for (i = 0u; i < count; ++i) {
        pixels[i] = (uint8_t)((seed + (unsigned)(i * 29u) + offset) & 0xffu);
    }
    status = qwjpeg_encode_rgb8(pixels, width, height, 3u, out_data, out_size);
    free(pixels);
    return status == QW_STATUS_OK && *out_data != NULL && *out_size > 0u;
}

static int build_jpeg_page(PdfBuilder *b, const char *content,
                           size_t content_size,
                           uint8_t *const *jpegs, const size_t *sizes,
                           int image_count, uint32_t width, uint32_t height) {
    char resources[512];
    size_t used = 0u;
    int i;
    resources[0] = '\0';
    for (i = 0; i < image_count; ++i) {
        int written = snprintf(resources + used, sizeof(resources) - used,
                               " /%c %d 0 R", 'A' + i, 5 + i);
        if (written < 0 || (size_t)written >= sizeof(resources) - used) {
            return 0;
        }
        used += (size_t)written;
    }
    pdf_append(b, "%PDF-1.4\n", 9u);
    pdf_plain_object(b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_plain_object(b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    {
        char page[768];
        (void)snprintf(
            page, sizeof(page),
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 64 64] "
            "/Resources << /XObject <<%s >> >> /Contents 4 0 R >>",
            resources);
        pdf_plain_object(b, 3, page);
    }
    pdf_stream_object(b, 4, "", content, content_size);
    for (i = 0; i < image_count; ++i) {
        char dict[384];
        (void)snprintf(
            dict, sizeof(dict),
            "/Type /XObject /Subtype /Image /Width %u /Height %u "
            "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode",
            width, height);
        pdf_stream_object(b, 5 + i, dict, jpegs[i], sizes[i]);
    }
    pdf_finish(b);
    return !b->failed;
}

static uint64_t pixels_fnv(const QwPdfRasterImage *image) {
    uint64_t hash = UINT64_C(1469598103934665603);
    size_t i;
    if (image == NULL || image->pixels == NULL) return 0u;
    for (i = 0u; i < image->bytes; ++i) {
        hash ^= image->pixels[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static void print_stats(const char *label, const QwImageDecodeStats *stats) {
    printf("image_cache %s: decodes=%llu errors=%llu hits=%llu misses=%llu "
           "stores=%llu evictions=%llu denials=%llu entries=%zu bytes=%zu "
           "budget=%zu\n",
           label, (unsigned long long)stats->decodes,
           (unsigned long long)stats->decode_errors,
           (unsigned long long)stats->hits,
           (unsigned long long)stats->misses,
           (unsigned long long)stats->stores,
           (unsigned long long)stats->evictions,
           (unsigned long long)stats->budget_denials, stats->entries,
           stats->bytes, stats->budget);
}

static QwStatus render_doc(const QwPdfViewDoc *doc, QwPdfRasterImage *image,
                           uint64_t *hash) {
    QwPdfRasterOptions options;
    QwStatus status;
    qw_pdf_raster_options_init(&options);
    options.scale = 1.0;
    status = qw_pdf_raster_page(doc, 0u, &options, image);
    if (status == QW_STATUS_OK && hash != NULL) *hash = pixels_fnv(image);
    return status;
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    return dir != NULL ? dir : "raster/tests/data/pdf";
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    (void)snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static void test_repeated_jpeg_hits_across_renders(void) {
    const uint32_t width = 64u, height = 64u;
    static const int draws = 100;
    PdfBuilder pdf = {0};
    PdfBuilder content = {0};
    uint8_t *jpeg = NULL;
    size_t jpeg_size = 0u;
    uint8_t *jpegs[1];
    size_t sizes[1];
    QwPdfViewDoc *doc;
    QwPdfRasterImage image;
    QwImageDecodeStats stats;
    uint64_t hash_off = 0u, hash_on = 0u, hash_warm = 0u;
    int i;

    CHECK(encode_color_jpeg(width, height, 17u, 3u, &jpeg, &jpeg_size),
          "repeated JPEG encodes");
    for (i = 0; i < draws; ++i) pdf_append(&content, "/A Do\n", 6u);
    jpegs[0] = jpeg;
    sizes[0] = jpeg_size;
    CHECK(build_jpeg_page(&pdf, (const char *)content.data, content.size,
                          jpegs, sizes, 1, width, height),
          "repeated JPEG PDF builds");
    doc = open_pdf(&pdf);
    CHECK(doc != NULL, "repeated JPEG document opens");
    if (doc == NULL) {
        pdf_free(&content);
        pdf_free(&pdf);
        qwjpeg_free(jpeg);
        return;
    }

    qw_image_cache_set_budget(0u);
    qw_image_cache_set_enabled(0);
    qw_image_cache_reset_stats();
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_off) == QW_STATUS_OK,
          "cache-disabled repeated JPEG renders");
    qw_pdf_raster_image_free(&image);
    qw_image_cache_stats(&stats);
    print_stats("repeated-off", &stats);
    CHECK(!stats.enabled && stats.decodes == 100u && stats.misses == 100u &&
              stats.hits == 0u && stats.stores == 0u && stats.entries == 0u,
          "cache disabled performs one codec call per draw");

    qw_image_cache_set_enabled(1);
    qw_image_cache_reset_stats();
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_on) == QW_STATUS_OK,
          "cache-enabled cold JPEG page renders");
    qw_pdf_raster_image_free(&image);
    qw_image_cache_stats(&stats);
    print_stats("repeated-cold", &stats);
    CHECK(hash_on == hash_off, "cold cached pixels equal cache-disabled pixels");
    CHECK(stats.enabled && stats.hits == 99u && stats.misses == 1u &&
              stats.decodes == 1u && stats.stores == 1u &&
              stats.evictions == 0u && stats.entries == 1u,
          "cold render decodes once and hits the other 99 draws");
    CHECK(stats.bytes == jpeg_size + (size_t)width * height * 3u &&
              stats.occupied_bytes > stats.bytes &&
              stats.budget == (size_t)16u * 1024u * 1024u,
          "cache bytes charge compressed copy plus decoded payload");

    qw_image_cache_reset_stats();
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_warm) == QW_STATUS_OK,
          "cache-enabled warm JPEG page rebuilds and renders");
    qw_pdf_raster_image_free(&image);
    qw_image_cache_stats(&stats);
    print_stats("repeated-warm", &stats);
    CHECK(hash_warm == hash_off, "warm cached pixels equal cache-disabled pixels");
    CHECK(stats.hits == 100u && stats.misses == 0u && stats.decodes == 0u &&
              stats.stores == 0u && stats.entries == 1u,
          "second page render hits across a rebuilt display list");

    qw_image_cache_release();
    qw_image_cache_stats(&stats);
    CHECK(stats.entries == 0u && stats.bytes == 0u && stats.occupied_bytes == 0u,
          "explicit cache release frees retained entries");

    qw_image_cache_reset_stats();
    qw_image_cache_set_budget(100u);
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_on) == QW_STATUS_OK,
          "oversized decode render succeeds");
    qw_pdf_raster_image_free(&image);
    qw_image_cache_stats(&stats);
    print_stats("repeated-over-budget", &stats);
    CHECK(hash_on == hash_off, "budget-denied callers still get identical pixels");
    CHECK(stats.decodes == 100u && stats.misses == 100u &&
              stats.budget_denials == 100u && stats.stores == 0u &&
              stats.hits == 0u && stats.evictions == 0u &&
              stats.entries == 0u && stats.bytes == 0u,
          "entry larger than budget is decoded per draw and never stored");

    qw_image_cache_set_budget(0u);
    qw_pdf_view_close(doc);
    pdf_free(&content);
    pdf_free(&pdf);
    qwjpeg_free(jpeg);
}

static void test_lru_eviction_changes_performance_not_pixels(void) {
    static const char *content =
        "64 0 0 64 0 0 cm\n/A Do\n/A Do\n/B Do\n/B Do\n/A Do\n";
    const uint32_t width = 64u, height = 64u;
    PdfBuilder pdf = {0};
    uint8_t *jpegs[2] = {NULL, NULL};
    size_t sizes[2] = {0u, 0u};
    size_t charge_a, charge_b, budget;
    QwPdfViewDoc *doc;
    QwPdfRasterImage image;
    QwImageDecodeStats stats;
    uint64_t hash_off = 0u, hash_on = 0u;

    CHECK(encode_color_jpeg(width, height, 31u, 0u, &jpegs[0], &sizes[0]),
          "eviction JPEG A encodes");
    CHECK(encode_color_jpeg(width, height, 113u, 9u, &jpegs[1], &sizes[1]),
          "eviction JPEG B encodes");
    CHECK(build_jpeg_page(&pdf, content, strlen(content), jpegs, sizes, 2,
                          width, height),
          "eviction PDF builds");
    doc = open_pdf(&pdf);
    CHECK(doc != NULL, "eviction document opens");
    if (doc == NULL) {
        pdf_free(&pdf);
        qwjpeg_free(jpegs[0]);
        qwjpeg_free(jpegs[1]);
        return;
    }
    charge_a = sizes[0] + (size_t)width * height * 3u;
    charge_b = sizes[1] + (size_t)width * height * 3u;
    budget = charge_a > charge_b ? charge_a + 16u : charge_b + 16u;
    CHECK(budget < charge_a + charge_b, "eviction budget fits only one entry");

    qw_image_cache_set_budget(0u);
    qw_image_cache_set_enabled(0);
    qw_image_cache_reset_stats();
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_off) == QW_STATUS_OK,
          "eviction baseline renders");
    qw_pdf_raster_image_free(&image);

    qw_image_cache_release();
    qw_image_cache_set_budget(budget);
    qw_image_cache_set_enabled(1);
    qw_image_cache_reset_stats();
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_on) == QW_STATUS_OK,
          "evicting cache render succeeds");
    qw_pdf_raster_image_free(&image);
    qw_image_cache_stats(&stats);
    print_stats("lru-eviction", &stats);
    CHECK(hash_on == hash_off, "eviction does not change pixels");
    CHECK(stats.hits == 2u && stats.misses == 3u && stats.decodes == 3u &&
              stats.stores == 3u && stats.evictions == 2u &&
              stats.budget_denials == 0u && stats.entries == 1u,
          "LRU evicts A for B and B for A with expected hits and decodes");
    CHECK(stats.bytes == charge_a && stats.budget == budget,
          "evicted entry bytes are released and A is resident again");

    qw_image_cache_set_budget(0u);
    qw_pdf_view_close(doc);
    pdf_free(&pdf);
    qwjpeg_free(jpegs[0]);
    qwjpeg_free(jpegs[1]);
}

static void test_jp2_and_jbig2_fixtures_use_cache(void) {
    static const char *names[2] = {"image-jpx-alpha.pdf",
                                   "jbig2-region-clip.pdf"};
    size_t n;
    for (n = 0u; n < 2u; ++n) {
        QwPdfViewDoc *doc = open_fixture(names[n]);
        QwPdfRasterImage image;
        QwImageDecodeStats off_stats, cold, warm;
        uint64_t hash_off = 0u, hash_cold = 0u, hash_warm = 0u;
        CHECK(doc != NULL, "JP2/JBIG2 fixture opens");
        if (doc == NULL) continue;
        qw_image_cache_set_budget(0u);
        qw_image_cache_set_enabled(0);
        qw_image_cache_reset_stats();
        memset(&image, 0, sizeof(image));
        CHECK(render_doc(doc, &image, &hash_off) == QW_STATUS_OK,
              "JP2/JBIG2 fixture renders cache-off");
        qw_pdf_raster_image_free(&image);
        qw_image_cache_stats(&off_stats);
        print_stats(names[n], &off_stats);

        qw_image_cache_release();
        qw_image_cache_set_enabled(1);
        qw_image_cache_reset_stats();
        memset(&image, 0, sizeof(image));
        CHECK(render_doc(doc, &image, &hash_cold) == QW_STATUS_OK,
              "JP2/JBIG2 fixture renders cold");
        qw_pdf_raster_image_free(&image);
        qw_image_cache_stats(&cold);
        print_stats(names[n], &cold);
        qw_image_cache_reset_stats();
        memset(&image, 0, sizeof(image));
        CHECK(render_doc(doc, &image, &hash_warm) == QW_STATUS_OK,
              "JP2/JBIG2 fixture renders warm");
        qw_pdf_raster_image_free(&image);
        qw_image_cache_stats(&warm);
        print_stats(names[n], &warm);
        CHECK(hash_off == hash_cold && hash_cold == hash_warm,
              "JP2/JBIG2 cached pixels equal cache-disabled pixels");
        CHECK(off_stats.decodes > 0u && cold.decodes > 0u &&
                  cold.stores > 0u && cold.decodes <= off_stats.decodes,
              "JP2/JBIG2 cold render stores decoded payloads");
        CHECK(warm.decodes == 0u && warm.hits > 0u && warm.entries > 0u,
              "JP2/JBIG2 warm render reuses stored decoded payloads");
        qw_pdf_view_close(doc);
    }
    qw_image_cache_set_budget(0u);
}

static void test_cancelled_render_does_not_populate_cache(void) {
    PdfBuilder pdf = {0};
    uint8_t *jpeg = NULL;
    size_t jpeg_size = 0u;
    uint8_t *jpegs[1];
    size_t sizes[1];
    QwPdfViewDoc *doc;
    QwPdfRasterImage image;
    QwPdfRasterOptions options;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwImageDecodeStats stats;

    CHECK(encode_color_jpeg(16u, 16u, 53u, 1u, &jpeg, &jpeg_size),
          "cancel JPEG encodes");
    jpegs[0] = jpeg;
    sizes[0] = jpeg_size;
    {
        static const char cancel_content[] = "16 0 0 16 0 0 cm\n/A Do\n/A Do\n";
        CHECK(build_jpeg_page(&pdf, cancel_content, sizeof(cancel_content) - 1u,
                              jpegs, sizes, 1, 16u, 16u),
              "cancel PDF builds");
    }
    doc = open_pdf(&pdf);
    CHECK(doc != NULL, "cancel document opens");
    if (doc != NULL) {
        qw_image_cache_set_budget(0u);
        qw_image_cache_set_enabled(1);
        qw_image_cache_release();
        qw_image_cache_reset_stats();
        memset(&image, 0, sizeof(image));
        qw_pdf_raster_options_init(&options);
        CHECK(qw_pdf_view_op_open(&op) == QW_STATUS_OK,
              "cancel raster operation opens");
        CHECK(qw_pdf_view_op_cancel(op) == QW_STATUS_OK,
              "raster operation is pre-cancelled");
        CHECK(qw_pdf_raster_page_op(doc, 0u, &options, op, &image) ==
                  QW_STATUS_ERR_CANCELLED,
              "pre-cancelled raster returns cancelled");
        qw_image_cache_stats(&stats);
        CHECK(stats.decodes == 0u && stats.hits == 0u && stats.stores == 0u &&
                  stats.entries == 0u && image.pixels == NULL,
              "cancelled render decodes nothing and leaves cache empty");
        CHECK(qw_pdf_view_op_release(op) == QW_STATUS_OK,
              "cancel raster operation releases");
        qw_image_cache_set_budget(0u);
        qw_pdf_view_close(doc);
    }
    pdf_free(&pdf);
    qwjpeg_free(jpeg);
}

static void test_public_cache_controls_and_stats(void) {
    QwPdfRasterImageCacheStats ps;
    QwImageDecodeStats internal;
    QwPdfViewDoc *doc;
    QwPdfRasterImage image;
    uint64_t hash_cold = 0u, hash_pressure = 0u, hash_off = 0u;

    qw_pdf_raster_image_cache_set_enabled(1);
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_raster_image_cache_reset_stats();
    CHECK(qw_pdf_raster_image_cache_enabled() == 1,
          "public cache is enabled by default after explicit enable");
    CHECK(qw_pdf_raster_image_cache_stats(NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "public stats reject NULL output");
    memset(&ps, 0, sizeof(ps));
    ps.struct_size = 1u;
    CHECK(qw_pdf_raster_image_cache_stats(&ps) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "public stats validate caller struct_size");
    memset(&ps, 0, sizeof(ps));
    ps.struct_size = sizeof(ps);
    CHECK(qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.enabled == 1 && ps.entry_count == 0u &&
              ps.used_bytes == 0u && ps.decodes == 0u &&
              ps.hits == 0u && ps.misses == 0u,
          "public stats expose an empty freshly-reset cache");
    CHECK(ps.budget_bytes == (size_t)16u * 1024u * 1024u,
          "zero budget restores the documented 16 MiB default");
    doc = open_fixture("image-dct-decode.pdf");
    CHECK(doc != NULL, "public cache fixture opens");
    if (doc == NULL) return;
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_cold) == QW_STATUS_OK,
          "public cache cold render succeeds");
    qw_pdf_raster_image_free(&image);
    ps.struct_size = sizeof(ps);
    CHECK(qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.enabled == 1 && ps.entry_count >= 1u &&
              ps.used_bytes > 0u && ps.occupied_bytes >= ps.used_bytes &&
              ps.misses >= 1u && ps.decodes >= 1u && ps.stores >= 1u,
          "public stats report live entries and decode activity");
    qw_image_cache_stats(&internal);
    CHECK(ps.enabled == internal.enabled &&
              ps.budget_bytes == internal.budget &&
              ps.used_bytes == internal.bytes &&
              ps.occupied_bytes == internal.occupied_bytes &&
              ps.entry_count == internal.entries &&
              ps.hits == internal.hits && ps.misses == internal.misses &&
              ps.decodes == internal.decodes &&
              ps.decode_errors == internal.decode_errors &&
              ps.stores == internal.stores &&
              ps.evictions == internal.evictions &&
              ps.budget_denials == internal.budget_denials &&
              ps.clears == internal.clears,
          "public stats mirror the internal thread-local counters");
    qw_pdf_raster_image_cache_set_budget(1u);
    ps.struct_size = sizeof(ps);
    CHECK(qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.budget_bytes == 1u && ps.entry_count == 0u &&
              ps.used_bytes == 0u && ps.evictions >= 1u,
          "shrinking the budget evicts LRU entries immediately");
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_pressure) == QW_STATUS_OK,
          "oversized-budget render still succeeds");
    qw_pdf_raster_image_free(&image);
    ps.struct_size = sizeof(ps);
    CHECK(hash_pressure == hash_cold,
          "budget denial returns one-shot pixels identical to cached path");
    CHECK(qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.entry_count == 0u && ps.budget_denials >= 1u &&
              ps.decodes >= 2u,
          "oversized decode is reported as a budget denial");
    qw_pdf_raster_image_cache_clear();
    ps.struct_size = sizeof(ps);
    CHECK(qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.entry_count == 0u && ps.used_bytes == 0u,
          "public clear leaves the calling-thread cache empty");
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_set_enabled(0);
    qw_pdf_raster_image_cache_reset_stats();
    ps.struct_size = sizeof(ps);
    CHECK(qw_pdf_raster_image_cache_enabled() == 0 &&
              qw_pdf_raster_image_cache_stats(&ps) == QW_STATUS_OK &&
              ps.enabled == 0 && ps.decodes == 0u && ps.stores == 0u &&
              ps.clears == 0u &&
              ps.budget_bytes == (size_t)16u * 1024u * 1024u,
          "reset_stats clears counters but keeps disabled state and budget");
    memset(&image, 0, sizeof(image));
    CHECK(render_doc(doc, &image, &hash_off) == QW_STATUS_OK,
          "disabled public cache still renders");
    qw_pdf_raster_image_free(&image);
    ps.struct_size = sizeof(ps);
    CHECK(hash_off == hash_cold && qw_pdf_raster_image_cache_stats(&ps) ==
              QW_STATUS_OK &&
              ps.enabled == 0 && ps.entry_count == 0u &&
              ps.stores == 0u && ps.decodes >= 1u,
          "disabled cache decodes without storing and preserves pixels");
    qw_pdf_raster_image_cache_set_enabled(1);
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_view_close(doc);
}

int main(void) {
    setvbuf(stderr, NULL, _IONBF, 0);
    qw_image_cache_set_enabled(1);
    qw_image_cache_set_budget(0u);
    test_repeated_jpeg_hits_across_renders();
    test_lru_eviction_changes_performance_not_pixels();
    test_jp2_and_jbig2_fixtures_use_cache();
    test_cancelled_render_does_not_populate_cache();
    test_public_cache_controls_and_stats();
    qw_image_cache_release();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_image_cache_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_raster_image_cache_test: %d checks passed\n", checks);
    return 0;
}
