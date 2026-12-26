/*
 * Regression tests for the additive raster diagnostics:
 *   - coverage bits and the unchanged raster ABI;
 *   - a page whose image payload fails to decode still renders and is counted;
 *   - skips inside a soft-mask group propagate to the page report;
 *   - the pixel budget still fails strictly or truncates only when allowed;
 *   - repeated failure/truncation/success calls do not leak pixel buffers.
 *
 * Synthetic PDFs keep the test independent of the fixture data directory.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <unistd.h>
#if defined(__APPLE__)
#include "darwin_memory.h"
#endif
#endif

#include "quirewise/pdf_raster/pdf_raster.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_diagnostics_test: %s\n", label);       \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

typedef struct PdfObject {
    char dict[512];
    const unsigned char *data;
    size_t size;
} PdfObject;

/* Writes a PDF from preformatted dictionaries; stream payloads are binary. */
static char *write_pdf(const char *name, const PdfObject *objects,
                       size_t count) {
    static char path[1024];
    const char *dir = getenv("QW_PDF_RASTER_TMP_DIR");
    FILE *file;
    long offsets[16];
    long xref;
    size_t i;

    if (count > 16u) return NULL;
    if (dir == NULL) dir = getenv("TEMP");
    if (dir == NULL) dir = ".";
    snprintf(path, sizeof(path), "%s/qw-raster-diag-%s.pdf", dir, name);
    file = fopen(path, "wb");
    if (file == NULL) return NULL;
    fputs("%PDF-1.5\n%\x80\x90\xa0\xb0\n", file);
    for (i = 0u; i < count; ++i) {
        offsets[i] = ftell(file);
        fprintf(file, "%u 0 obj\n%s\n", (unsigned)(i + 1u), objects[i].dict);
        if (objects[i].data != NULL) {
            fputs("stream\n", file);
            fwrite(objects[i].data, 1u, objects[i].size, file);
            fputs("\nendstream\n", file);
        }
        fputs("endobj\n", file);
    }
    xref = ftell(file);
    fprintf(file, "xref\n0 %u\n0000000000 65535 f \n",
            (unsigned)(count + 1u));
    for (i = 0u; i < count; ++i) {
        fprintf(file, "%010ld 00000 n \n", offsets[i]);
    }
    fprintf(file,
            "trailer\n<< /Size %u /Root 1 0 R >>\nstartxref\n%ld\n%%%%EOF\n",
            (unsigned)(count + 1u), xref);
    if (fclose(file) != 0) return NULL;
    return path;
}

static char *fixture_normal(void) {
    static const unsigned char content[] = "0 0 200 300 re f";
    PdfObject objects[4];
    memset(objects, 0, sizeof(objects));
    strcpy(objects[0].dict, "<< /Type /Catalog /Pages 2 0 R >>");
    strcpy(objects[1].dict, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    strcpy(objects[2].dict,
           "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] "
           "/Contents 4 0 R >>");
    snprintf(objects[3].dict, sizeof(objects[3].dict), "<< /Length %zu >>",
             sizeof(content) - 1u);
    objects[3].data = content;
    objects[3].size = sizeof(content) - 1u;
    return write_pdf("normal", objects, 4u);
}

static char *fixture_corrupt_image(void) {
    static const unsigned char content[] = "q 200 0 0 300 0 0 cm /Im0 Do Q";
    static const unsigned char bad_jpeg[] = "\xff\xd8\xff";
    PdfObject objects[5];
    memset(objects, 0, sizeof(objects));
    strcpy(objects[0].dict, "<< /Type /Catalog /Pages 2 0 R >>");
    strcpy(objects[1].dict, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    strcpy(objects[2].dict,
           "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] "
           "/Contents 4 0 R /Resources << /XObject << /Im0 5 0 R >> >> >>");
    snprintf(objects[3].dict, sizeof(objects[3].dict), "<< /Length %zu >>",
             sizeof(content) - 1u);
    objects[3].data = content;
    objects[3].size = sizeof(content) - 1u;
    strcpy(objects[4].dict,
           "<< /Type /XObject /Subtype /Image /Width 64 /Height 48 "
           "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode "
           "/Length 3 >>");
    objects[4].data = bad_jpeg;
    objects[4].size = 3u;
    return write_pdf("corrupt-image", objects, 5u);
}

static char *fixture_soft_mask(int corrupt) {
    static const unsigned char content[] = "/GS1 gs 1 0 0 rg 0 0 200 300 re f";
    static const unsigned char mask_bad[] = "q 200 0 0 300 0 0 cm /Bad Do Q";
    static const unsigned char mask_ok[] = "0.5 g 0 0 200 300 re f";
    static const unsigned char bad_jpeg[] = "\xff\xd8\xff";
    const unsigned char *mask = corrupt ? mask_bad : mask_ok;
    size_t mask_size = corrupt ? sizeof(mask_bad) - 1u : sizeof(mask_ok) - 1u;
    PdfObject objects[6];
    memset(objects, 0, sizeof(objects));
    strcpy(objects[0].dict, "<< /Type /Catalog /Pages 2 0 R >>");
    strcpy(objects[1].dict, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    strcpy(objects[2].dict,
           "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] "
           "/Contents 4 0 R /Resources << /ExtGState << /GS1 << /Type "
           "/ExtGState /SMask << /S /Luminosity /G 5 0 R >> >> >> >> >>");
    snprintf(objects[3].dict, sizeof(objects[3].dict), "<< /Length %zu >>",
             sizeof(content) - 1u);
    objects[3].data = content;
    objects[3].size = sizeof(content) - 1u;
    snprintf(objects[4].dict, sizeof(objects[4].dict),
             "<< /Type /XObject /Subtype /Form /BBox [0 0 200 300] "
             "/Resources << /XObject << /Bad 6 0 R >> >> /Length %zu >>",
             mask_size);
    objects[4].data = mask;
    objects[4].size = mask_size;
    strcpy(objects[5].dict,
           "<< /Type /XObject /Subtype /Image /Width 64 /Height 48 "
           "/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode "
           "/Length 3 >>");
    objects[5].data = bad_jpeg;
    objects[5].size = 3u;
    return write_pdf(corrupt ? "soft-mask-corrupt" : "soft-mask-normal", objects,
                     6u);
}

static QwPdfViewDoc *open_pdf(const char *path) {
    QwPdfViewDoc *doc = NULL;
    if (path == NULL) return NULL;
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static QwStatus render(QwPdfViewDoc *doc, size_t max_pixels,
                       int allow_truncated, QwPdfRasterImage *image) {
    QwPdfRasterOptions options;
    memset(image, 0, sizeof(*image));
    if (qw_pdf_raster_options_init(&options) != QW_STATUS_OK) {
        return QW_STATUS_ERR_INTERNAL;
    }
    options.max_pixels = max_pixels;
    options.allow_truncated = allow_truncated;
    return qw_pdf_raster_page(doc, 0u, &options, image);
}

/* Process private bytes, or -1 when the platform has no cheap counter. */
static long private_kb(void) {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters;
    memset(&counters, 0, sizeof(counters));
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              (PROCESS_MEMORY_COUNTERS *)&counters,
                              sizeof(counters))) {
        return -1;
    }
    return (long)(counters.PrivateUsage / 1024u);
#elif defined(__APPLE__)
    return darwin_resident_kb(NULL);
#else
    FILE *file = fopen("/proc/self/statm", "r");
    long size = 0;
    long resident = 0;
    if (file == NULL) return -1;
    if (fscanf(file, "%ld %ld", &size, &resident) != 2) resident = -1;
    fclose(file);
    return resident < 0 ? -1 : resident * (long)(sysconf(_SC_PAGESIZE) / 1024);
#endif
}

static void test_coverage(void) {
    uint32_t coverage = qw_pdf_raster_diagnostic_coverage();
    CHECK((coverage & QW_PDF_RASTER_DIAG_OPERATIONS) != 0u,
          "diagnostics cover operations");
    CHECK((coverage & QW_PDF_RASTER_DIAG_IMAGE_DECODE) != 0u,
          "diagnostics cover encoded image decode");
    CHECK((coverage & QW_PDF_RASTER_DIAG_TRUNCATION) != 0u,
          "diagnostics cover truncation");
    CHECK((coverage & QW_PDF_RASTER_DIAG_COMPLETE_ACCOUNTING) != 0u,
          "diagnostics declare complete accounting");
    CHECK(qw_pdf_raster_abi_version() == 4u, "raster ABI is 4 (layout additions)");
}

static void test_image_payload_accounting(void) {
    QwPdfRasterImage image;
    QwPdfViewDoc *doc;
    char *path = fixture_normal();

    doc = open_pdf(path);
    CHECK(doc != NULL, "normal fixture opens");
    if (doc != NULL) {
        CHECK(render(doc, 1000000u, 0, &image) == QW_STATUS_OK,
              "normal page renders");
        CHECK(image.width == 200 && image.height == 300,
              "normal page dimensions");
        CHECK(image.ops_skipped == 0u, "normal page has no skipped operations");
        CHECK(image.truncated == 0, "normal page is not truncated");
        CHECK(image.pixels != NULL && image.bytes == 200u * 300u * 4u,
              "normal page returns a full buffer");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);

    path = fixture_corrupt_image();
    doc = open_pdf(path);
    CHECK(doc != NULL, "corrupt-image fixture opens");
    if (doc != NULL) {
        CHECK(render(doc, 1000000u, 0, &image) == QW_STATUS_OK,
              "a page with a corrupt image still renders");
        CHECK(image.width == 200 && image.height == 300,
              "corrupt-image page dimensions");
        CHECK(image.ops_skipped > 0u,
              "a failed image decode is counted as a skipped operation");
        CHECK(image.truncated == 0, "a failed image decode is not truncation");
        CHECK(image.pixels != NULL, "corrupt-image page returns a buffer");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);
}

static void test_soft_mask_accounting(void) {
    QwPdfRasterImage image;
    QwPdfViewDoc *doc;
    char *path = fixture_soft_mask(0);

    doc = open_pdf(path);
    CHECK(doc != NULL, "soft-mask fixture opens");
    if (doc != NULL) {
        CHECK(render(doc, 1000000u, 0, &image) == QW_STATUS_OK,
              "soft-mask page renders");
        CHECK(image.ops_skipped == 0u,
              "a complete soft-mask page has no skipped operations");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);

    path = fixture_soft_mask(1);
    doc = open_pdf(path);
    CHECK(doc != NULL, "corrupt soft-mask fixture opens");
    if (doc != NULL) {
        CHECK(render(doc, 1000000u, 0, &image) == QW_STATUS_OK,
              "a page with a corrupt soft-mask image still renders");
        CHECK(image.ops_skipped > 0u,
              "skips inside a soft-mask group reach the page report");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);
}

static void test_budget_and_truncation(void) {
    QwPdfRasterImage image;
    QwPdfViewDoc *doc;
    char *path = fixture_normal();

    doc = open_pdf(path);
    CHECK(doc != NULL, "budget fixture opens");
    if (doc != NULL) {
        CHECK(render(doc, 10000u, 0, &image) ==
                  QW_STATUS_ERR_RESOURCE_LIMIT,
              "a strict pixel budget is rejected");
        CHECK(render(doc, 10000u, 1, &image) == QW_STATUS_OK,
              "an allowed pixel budget truncates instead of failing");
        CHECK(image.truncated == 1, "truncated flag is reported");
        CHECK(image.width == 200 && image.height == 50,
              "truncated extent follows the budget");
        CHECK(image.bytes == 200u * 50u * 4u,
              "truncated buffer covers the returned rows");
        CHECK(image.ops_skipped == 0u, "truncation is not a skipped operation");
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);
}

static void test_failure_path_releases_pixels(void) {
    QwPdfRasterImage image;
    QwPdfViewDoc *doc;
    char *path = fixture_normal();
    long before;
    long after;
    int i;

    doc = open_pdf(path);
    CHECK(doc != NULL, "leak fixture opens");
    if (doc != NULL) {
        before = private_kb();
        for (i = 0; i < 200; ++i) {
            CHECK(render(doc, 10000u, 0, &image) ==
                      QW_STATUS_ERR_RESOURCE_LIMIT,
                  "repeated strict budget rejection");
            CHECK(image.pixels == NULL && image.bytes == 0u,
                  "a rejected call retains no pixel buffer");
            CHECK(render(doc, 10000u, 1, &image) == QW_STATUS_OK,
                  "repeated truncation succeeds");
            qw_pdf_raster_image_free(&image);
            CHECK(render(doc, 1000000u, 0, &image) == QW_STATUS_OK,
                  "repeated full render succeeds");
            qw_pdf_raster_image_free(&image);
        }
        after = private_kb();
#if !defined(__SANITIZE_ADDRESS__)
        /* AddressSanitizer's quarantine/shadow inflate resident pages. */
        CHECK(before <= 0 || after <= 0 || after - before < 8192,
              "failure and truncation paths do not grow private bytes");
#else
        (void)before;
        (void)after;
#endif
        qw_pdf_view_close(doc);
    }
    if (path != NULL) remove(path);
}

int main(void) {
    test_coverage();
    test_image_payload_accounting();
    test_soft_mask_accounting();
    test_budget_and_truncation();
    test_failure_path_releases_pixels();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_diagnostics_test: %d failure(s)\n",
                failures);
        return 1;
    }
    return 0;
}
