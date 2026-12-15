#ifndef QW_PDF_VIEW_TEST_UTIL_H
#define QW_PDF_VIEW_TEST_UTIL_H

/* Shared harness for the view test binaries: assertion counter, fixture
 * directory lookup and fixture reader. Each translation unit gets its own
 * static state so the binaries stay independent. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "quirewise/pdf_view/pdf_view.h"

#ifndef QW_VIEW_TEST_NAME
#define QW_VIEW_TEST_NAME "pdf_view_test"
#endif

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "%s: %s\n", QW_VIEW_TEST_NAME, message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static unsigned char *read_fixture(const char *name, size_t *out_size) {
    char path[1024];
    FILE *file;
    long length;
    unsigned char *data;

    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL || fread(data, 1u, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

#endif /* QW_PDF_VIEW_TEST_UTIL_H */
