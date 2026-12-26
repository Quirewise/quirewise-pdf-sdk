/*
 * Public glyph-cache API test. Uses only installed public headers so it runs
 * against both static and shared libraries and exercises the exported
 * controls and statistics without private raster hooks.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static QwStatus render_once(const QwPdfViewDoc *doc, double scale,
                            uint64_t *out_hash) {
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwStatus status;
    memset(&options, 0, sizeof(options));
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_options_init(&options);
    if (status != QW_STATUS_OK) return status;
    options.scale = scale;
    status = qw_pdf_raster_page(doc, 0u, &options, &image);
    if (status == QW_STATUS_OK) *out_hash = pixels_fnv(&image);
    qw_pdf_raster_image_free(&image);
    return status;
}

static int read_stats(QwPdfRasterGlyphCacheStats *stats) {
    memset(stats, 0, sizeof(*stats));
    stats->struct_size = sizeof(*stats);
    return qw_pdf_raster_glyph_cache_stats(stats) == QW_STATUS_OK;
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

int main(void) {
    QwPdfRasterGlyphCacheStats stats, warm;
    QwPdfViewDoc *doc;
    QwPdfViewDoc *other;
    uint64_t cold_hash = 0u, warm_hash = 0u, off_hash = 0u, other_hash = 0u;

    setvbuf(stderr, NULL, _IONBF, 0);
    qw_pdf_raster_glyph_cache_set_enabled(1);
    qw_pdf_raster_glyph_cache_clear();
    qw_pdf_raster_glyph_cache_reset_stats();
    CHECK(qw_pdf_raster_glyph_cache_enabled() == 1,
          "public glyph-cache enable state is observable");
    CHECK(qw_pdf_raster_glyph_cache_stats(NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL glyph-cache stats output is rejected");
    memset(&stats, 0, sizeof(stats));
    stats.struct_size = 1u;
    CHECK(qw_pdf_raster_glyph_cache_stats(&stats) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "wrong glyph-cache struct_size is rejected");
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.outline_entries == 0u && stats.mask_entries == 0u &&
              stats.used_bytes == 0u && stats.outline_parses == 0u &&
              stats.mask_builds == 0u &&
              stats.budget_bytes == (size_t)4u * 1024u * 1024u,
          "fresh public glyph cache reports defaults and zero activity");

    doc = open_fixture("text-repeated.pdf");
    CHECK(doc != NULL, "text-repeated fixture opens");
    if (doc == NULL) return 1;
    CHECK(render_once(doc, 4.0, &cold_hash) == QW_STATUS_OK &&
              cold_hash != 0u,
          "cold text render succeeds through the public API");
    CHECK(read_stats(&stats) && stats.enabled == 1 &&
              stats.used_bytes > 0u &&
              stats.occupied_bytes >= stats.used_bytes &&
              stats.outline_entries + stats.mask_entries > 0u &&
              stats.outline_parses > 0u && stats.mask_builds > 0u,
          "cold render reports stored glyph entries, parses and mask builds");
    CHECK(render_once(doc, 4.0, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&warm),
          "warm text render succeeds with identical pixels");
    CHECK(warm.outline_hits + warm.mask_hits >
                  stats.outline_hits + stats.mask_hits &&
              warm.outline_parses == stats.outline_parses,
          "warm render hits the glyph cache without new outline parses");

    other = open_fixture("glyph-winding.pdf");
    CHECK(other != NULL, "glyph-winding fixture opens");
    if (other != NULL) {
        CHECK(render_once(other, 4.0, &other_hash) == QW_STATUS_OK &&
                  other_hash != 0u && read_stats(&stats) &&
                  stats.document_changes >= 1u,
              "rendering another document drops the old glyph store and counts it");
        qw_pdf_view_close(other);
    }

    qw_pdf_raster_glyph_cache_clear();
    CHECK(read_stats(&stats) && stats.outline_entries == 0u &&
              stats.mask_entries == 0u && stats.used_bytes == 0u &&
              stats.clears >= 1u,
          "public clear drops entries and counts the clear");
    qw_pdf_raster_glyph_cache_set_enabled(0);
    qw_pdf_raster_glyph_cache_reset_stats();
    CHECK(qw_pdf_raster_glyph_cache_enabled() == 0 && read_stats(&stats) &&
              stats.enabled == 0 && stats.outline_parses == 0u &&
              stats.mask_builds == 0u && stats.outline_hits == 0u &&
              stats.mask_hits == 0u && stats.outline_entries == 0u,
          "reset_stats keeps the disabled state and clears counters");
    CHECK(render_once(doc, 4.0, &off_hash) == QW_STATUS_OK &&
              off_hash == cold_hash && read_stats(&stats) &&
              stats.enabled == 0 && stats.outline_entries == 0u &&
              stats.mask_entries == 0u && stats.used_bytes == 0u &&
              stats.outline_hits == 0u && stats.mask_hits == 0u &&
              stats.outline_parses > 0u,
          "disabled glyph cache parses per draw without storing and preserves pixels");
    qw_pdf_raster_glyph_cache_set_enabled(1);
    qw_pdf_raster_glyph_cache_reset_stats();
    CHECK(qw_pdf_raster_glyph_cache_enabled() == 1 && read_stats(&stats) &&
              stats.enabled == 1 && stats.outline_parses == 0u &&
              stats.mask_builds == 0u,
          "reset_stats keeps the enabled state");
    CHECK(read_stats(&stats) &&
              stats.budget_bytes == (size_t)4u * 1024u * 1024u,
          "reset_stats keeps the default glyph budget");
    qw_pdf_raster_glyph_cache_set_budget((size_t)1u);
    CHECK(read_stats(&stats) && stats.budget_bytes == 1u &&
              stats.outline_entries == 0u && stats.mask_entries == 0u &&
              stats.used_bytes == 0u,
          "shrinking the glyph budget reports it and evicts cached blocks");
    CHECK(render_once(doc, 4.0, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&stats) &&
              stats.enabled == 1 && stats.budget_bytes == 1u &&
              stats.used_bytes == 0u && stats.outline_entries == 0u &&
              stats.mask_entries == 0u && stats.budget_denials > 0u &&
              stats.outline_parses > 0u,
          "a one-byte budget denies caching but renders identical pixels");
    qw_pdf_raster_glyph_cache_set_budget((size_t)0u);
    CHECK(read_stats(&stats) &&
              stats.budget_bytes == (size_t)4u * 1024u * 1024u,
          "zero restores the default 4 MiB glyph budget");
    CHECK(render_once(doc, 4.0, &warm_hash) == QW_STATUS_OK &&
              warm_hash == cold_hash && read_stats(&stats) &&
              stats.budget_bytes == (size_t)4u * 1024u * 1024u &&
              stats.outline_entries + stats.mask_entries > 0u &&
              stats.used_bytes > 0u,
          "the restored default budget caches glyphs again");
    qw_pdf_raster_glyph_cache_clear();
    qw_pdf_view_close(doc);
    {
        QwPdfViewDoc *first = NULL, *second = NULL;
        uint64_t first_serial = 0u, hash = 0u;
        qw_pdf_raster_glyph_cache_clear();
        qw_pdf_raster_glyph_cache_reset_stats();
        first = open_fixture("text-repeated.pdf");
        CHECK(first != NULL, "serial fixture first glyph handle opens");
        if (first != NULL) {
            first_serial = qw_pdf_view_document_serial(first);
            CHECK(first_serial != 0u, "glyph first handle has a nonzero serial");
            CHECK(render_once(first, 4.0, &hash) == QW_STATUS_OK &&
                      hash == cold_hash,
                  "first serial-bound glyph render preserves pixels");
            qw_pdf_view_close(first);
            second = open_fixture("text-repeated.pdf");
            CHECK(second != NULL, "reopened glyph fixture handle opens");
            if (second != NULL) {
                CHECK(qw_pdf_view_document_serial(second) != 0u &&
                          qw_pdf_view_document_serial(second) != first_serial,
                      "reopened glyph handle receives a fresh serial");
                CHECK(render_once(second, 4.0, &hash) == QW_STATUS_OK &&
                          hash == cold_hash && read_stats(&stats) &&
                          stats.document_changes >= 1u,
                      "glyph serial change drops entries even if the address is reused");
                qw_pdf_view_close(second);
            }
        }
    }
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_glyph_cache_api_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_raster_glyph_cache_api_test: %d checks passed\n", checks);
    return 0;
}
