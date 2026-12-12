/*
 * Deterministic mutation smoke test for the rasterizer: mutate a valid PDF,
 * open it through the view layer, then rasterize with a bounded pixel budget
 * and a thumbnail request. The test asserts that the library returns and every
 * image it hands out can be released.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#define FUZZ_SEED UINT32_C(0x2545f491)
#define FUZZ_RUNS 60u

static uint32_t rng_state = FUZZ_SEED;

static uint32_t next_random(void) {
    uint32_t value = rng_state;
    value ^= value << 13u;
    value ^= value >> 17u;
    value ^= value << 5u;
    rng_state = value;
    return value;
}

static unsigned char *read_file(const char *path, size_t *out_size) {
    FILE *file = fopen(path, "rb");
    unsigned char *data;
    long length;
    if (file == NULL) return NULL;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return NULL; }
    length = ftell(file);
    if (length < 0 || fseek(file, 0, SEEK_SET) != 0) { fclose(file); return NULL; }
    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) { fclose(file); return NULL; }
    if (fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data); fclose(file); return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static size_t mutate(const unsigned char *seed, size_t seed_size,
                     unsigned char *buffer, size_t capacity) {
    size_t length = seed_size > capacity ? capacity : seed_size;
    unsigned int flips = 1u + next_random() % 5u;
    size_t index;
    memcpy(buffer, seed, length);
    if (next_random() % 6u == 0u && length > 1u) {
        length = 1u + next_random() % length;
    }
    for (index = 0u; index < flips && length > 0u; ++index) {
        size_t position = next_random() % length;
        buffer[position] = (unsigned char)(buffer[position] ^
                                           (unsigned char)(1u << (next_random() % 8u)));
    }
    return length;
}

static void exercise(const unsigned char *seed, size_t seed_size,
                     const char *label) {
    unsigned char *buffer = (unsigned char *)malloc(seed_size + 64u);
    size_t ok = 0u;
    size_t rejected = 0u;
    size_t run;
    if (buffer == NULL) return;
    for (run = 0u; run < FUZZ_RUNS; ++run) {
        QwPdfViewDoc *doc = NULL;
        size_t size = mutate(seed, seed_size, buffer, seed_size + 64u);
        if (qw_pdf_view_open_memory(buffer, size, NULL, &doc, NULL) ==
            QW_STATUS_OK) {
            QwPdfRasterOptions options;
            QwPdfRasterImage image;
            ++ok;
            qw_pdf_raster_options_init(&options);
            options.scale = 0.5;
            options.max_pixels = 200000u;
            options.allow_truncated = 1;
            memset(&image, 0, sizeof(image));
            if (qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK) {
                QwPdfRasterOptions thumbnail_options;
                QwPdfRasterImage thumbnail;
                qw_pdf_raster_options_init(&thumbnail_options);
                memset(&thumbnail, 0, sizeof(thumbnail));
                if (qw_pdf_raster_thumbnail(doc, 0u, 64u, 64u,
                                            &thumbnail_options,
                                            &thumbnail) == QW_STATUS_OK) {
                    qw_pdf_raster_image_free(&thumbnail);
                }
                qw_pdf_raster_image_free(&image);
            }
            qw_pdf_view_close(doc);
        } else {
            ++rejected;
        }
    }
    free(buffer);
    printf("%s: %zu opened, %zu rejected\n", label, ok, rejected);
}

int main(void) {
    const char *dir = getenv("QW_PDF_RASTER_FUZZ_DATA_DIR");
    const char *names[] = {"alpha-fill.pdf", "bezier-circle.pdf",
                           "image-icc-mab.pdf"};
    char path[1024];
    size_t i;

    if (dir == NULL) dir = "tests/data/pdf";
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t size = 0u;
        unsigned char *data;
        snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        data = read_file(path, &size);
        if (data == NULL) {
            fprintf(stderr, "pdf_raster_fuzz_smoke: missing %s\n", path);
            return 1;
        }
        exercise(data, size, names[i]);
        free(data);
    }
    printf("pdf_raster_fuzz_smoke: ok\n");
    return 0;
}
