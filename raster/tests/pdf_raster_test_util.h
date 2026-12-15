#ifndef QW_PDF_RASTER_TEST_UTIL_H
#define QW_PDF_RASTER_TEST_UTIL_H

/* Shared harness for the raster test binaries: assertion macro, fixture path
 * lookup, document opener and pixel helpers. Each translation unit gets its own
 * static state so the binaries stay independent. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"

#ifndef QW_RASTER_TEST_NAME
#define QW_RASTER_TEST_NAME "pdf_raster_test"
#endif

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "%s: %s\n", QW_RASTER_TEST_NAME, label);           \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static char *fixture_path(const char *name) {
    const char *dir = getenv("QW_PDF_RASTER_DATA_DIR");
    static char buffer[1024];
    if (dir == NULL) {
        return NULL;
    }
    snprintf(buffer, sizeof(buffer), "%s/%s", dir, name);
    return buffer;
}

static QwPdfViewDoc *open_fixture(const char *name) {
    QwPdfViewDoc *doc = NULL;
    char *path = fixture_path(name);
    if (path == NULL) {
        return NULL;
    }
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static const uint8_t *pixel_at(const QwPdfRasterImage *image, int x, int y) {
    return image->pixels + ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
}

static int is_white(const uint8_t *p) {
    return p[0] > 250 && p[1] > 250 && p[2] > 250;
}

#endif /* QW_PDF_RASTER_TEST_UTIL_H */
