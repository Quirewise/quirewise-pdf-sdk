/*
 * Public decoded-image-cache API test. Uses only installed public headers so
 * it runs against both static and shared libraries and exercises the exported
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

int main(void) {
    QwPdfRasterImageCacheStats stats, warm, base, after;
    QwPdfViewDoc *doc = NULL;
    QwPdfViewDoc *other = NULL;
    char path[1024];
    uint64_t cold_hash = 0u, warm_hash = 0u, pressure_hash = 0u;
    uint64_t off_hash = 0u;

    setvbuf(stderr, NULL, _IONBF, 0);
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
    }
    qw_pdf_raster_image_cache_set_budget(0u);
    qw_pdf_raster_image_cache_clear();
    qw_pdf_view_close(doc);
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_image_cache_api_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_raster_image_cache_api_test: %d checks passed\n", checks);
    return 0;
}
