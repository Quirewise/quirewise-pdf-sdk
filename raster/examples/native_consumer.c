/*
 * Minimal native consumer for the static Quirewise PDF SDK.
 *
 * The happy path never touches a path, a temporary PDF or Flutter: it builds a
 * one-page PDF in memory, opens it with qw_pdf_view_open_memory(), overwrites
 * and frees the input buffer immediately, renders 128x96 thumbnails twenty
 * times with qw_pdf_raster_thumbnail(), frees every image and closes the
 * document. It also checks empty/corrupt input, the pixel budget, reuse of a
 * freed image and a locked (encrypted) document.
 *
 * Build (inside a configured SDK build tree):
 *   cmake --build <build> --target quirewise_native_consumer
 * Run:
 *   quirewise_native_consumer
 *   quirewise_native_consumer --encrypted <encrypted.pdf>   # password "secret"
 *
 * Only public headers and Quirewise::PdfRaster are used. The file is kept
 * valid as C and as C++ so the same source can smoke-test both consumers.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_view/pdf_view.h"

#define THUMB_WIDTH 128u
#define THUMB_HEIGHT 96u
#define THUMB_REPEATS 20
#define PDF_BUFFER_SIZE 4096u

typedef struct PdfBuffer {
    unsigned char data[PDF_BUFFER_SIZE];
    size_t size;
} PdfBuffer;

static int checks;
static int failures;

static void check(int condition, const char *what) {
    ++checks;
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

static int expect_status(QwStatus actual, QwStatus expected, const char *what) {
    ++checks;
    if (actual != expected) {
        fprintf(stderr, "FAIL: %s (status %d '%s', expected %d '%s')\n", what,
                (int)actual, qw_status_name(actual), (int)expected,
                qw_status_name(expected));
        ++failures;
        return 0;
    }
    return 1;
}

static int pdf_append(PdfBuffer *buffer, const void *data, size_t size) {
    if (size > PDF_BUFFER_SIZE - buffer->size) {
        return 0;
    }
    memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
    return 1;
}

static int pdf_puts(PdfBuffer *buffer, const char *text) {
    return pdf_append(buffer, text, strlen(text));
}

static int pdf_printf(PdfBuffer *buffer, const char *format, ...) {
    char text[512];
    va_list args;
    int written;

    va_start(args, format);
    written = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (written < 0 || (size_t)written >= sizeof(text)) {
        return 0;
    }
    return pdf_append(buffer, text, (size_t)written);
}

/* Builds a valid one-page PDF with a red fill covering the 640x480 MediaBox. */
static int build_sample_pdf(unsigned char **out_data, size_t *out_size) {
    static const char content[] = "q 1 0 0 rg 0 0 640 480 re f Q";
    PdfBuffer buffer;
    size_t offsets[5];
    size_t xref;
    unsigned char *copy;
    int index;

    buffer.size = 0;
    offsets[0] = 0;
    if (!pdf_puts(&buffer, "%PDF-1.5\n")) {
        return 0;
    }
    offsets[1] = buffer.size;
    if (!pdf_puts(&buffer,
                  "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n")) {
        return 0;
    }
    offsets[2] = buffer.size;
    if (!pdf_puts(&buffer,
                  "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\n"
                  "endobj\n")) {
        return 0;
    }
    offsets[3] = buffer.size;
    if (!pdf_puts(&buffer,
                  "3 0 obj\n<< /Type /Page /Parent 2 0 R "
                  "/MediaBox [0 0 640 480] /Contents 4 0 R >>\nendobj\n")) {
        return 0;
    }
    offsets[4] = buffer.size;
    if (!pdf_printf(&buffer, "4 0 obj\n<< /Length %lu >>\nstream\n",
                    (unsigned long)strlen(content))) {
        return 0;
    }
    if (!pdf_puts(&buffer, content)) {
        return 0;
    }
    if (!pdf_puts(&buffer, "\nendstream\nendobj\n")) {
        return 0;
    }
    xref = buffer.size;
    if (!pdf_puts(&buffer, "xref\n0 5\n0000000000 65535 f \n")) {
        return 0;
    }
    for (index = 1; index < 5; ++index) {
        if (!pdf_printf(&buffer, "%010lu 00000 n \n",
                        (unsigned long)offsets[index])) {
            return 0;
        }
    }
    if (!pdf_printf(&buffer,
                    "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n%lu\n"
                    "%%%%EOF\n",
                    (unsigned long)xref)) {
        return 0;
    }
    copy = (unsigned char *)malloc(buffer.size);
    if (copy == NULL) {
        return 0;
    }
    memcpy(copy, buffer.data, buffer.size);
    *out_data = copy;
    *out_size = buffer.size;
    return 1;
}

static int read_file(const char *path, unsigned char **out_data,
                     size_t *out_size) {
    FILE *file;
    long length;
    unsigned char *data;

    file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 0;
    }
    length = ftell(file);
    if (length <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return 0;
    }
    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        fclose(file);
        return 0;
    }
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return 0;
    }
    fclose(file);
    *out_data = data;
    *out_size = (size_t)length;
    return 1;
}

static void test_self_contained_memory_pdf(void) {
    unsigned char *pdf = NULL;
    size_t pdf_size = 0;
    QwPdfViewOptions view_options;
    QwPdfRasterOptions raster_options;
    QwPdfRasterOptions tight_budget;
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterImage image;
    QwError error;
    QwStatus status;
    unsigned char *reference = NULL;
    size_t reference_size = 0;
    int iteration;

    printf("-- self-contained memory PDF --\n");
    check(build_sample_pdf(&pdf, &pdf_size), "build a sample PDF in memory");
    if (pdf == NULL) {
        return;
    }
    printf("input: %lu PDF bytes built in memory (no path, no temp file)\n",
           (unsigned long)pdf_size);

    qw_pdf_view_options_init(&view_options);
    qw_pdf_raster_options_init(&raster_options);
    memset(&error, 0, sizeof(error));

    /* Empty and corrupt inputs must be rejected without a handle. */
    doc = NULL;
    status = qw_pdf_view_open_memory(NULL, 0, &view_options, &doc, &error);
    expect_status(status, QW_STATUS_ERR_INVALID_ARGUMENT,
                  "empty input (NULL, 0) is rejected");
    check(doc == NULL, "empty input leaves no document handle");

    doc = NULL;
    {
        unsigned char dummy = 0;
        status = qw_pdf_view_open_memory(&dummy, 0, &view_options, &doc,
                                         &error);
        expect_status(status, QW_STATUS_ERR_INVALID_ARGUMENT,
                      "zero-length input is rejected");
        check(doc == NULL, "zero-length input leaves no document handle");
    }

    {
        static const char corrupt[] = "%PDF-1.7\nthis is not a valid PDF\n";
        doc = NULL;
        status = qw_pdf_view_open_memory(corrupt, sizeof(corrupt) - 1,
                                         &view_options, &doc, &error);
        check(status != QW_STATUS_OK, "corrupt input is rejected");
        check(doc == NULL, "corrupt input leaves no document handle");
    }

    {
        unsigned char *truncated = (unsigned char *)malloc(pdf_size / 2u);
        check(truncated != NULL, "allocate a truncated input copy");
        if (truncated != NULL) {
            memcpy(truncated, pdf, pdf_size / 2u);
            doc = NULL;
            status = qw_pdf_view_open_memory(truncated, pdf_size / 2u,
                                             &view_options, &doc, &error);
            check(status != QW_STATUS_OK, "truncated input is rejected");
            check(doc == NULL, "truncated input leaves no document handle");
            free(truncated);
        }
    }
    printf("rejected: empty, zero-length, corrupt and truncated inputs\n");

    /* Open from memory, then immediately overwrite and free the caller buffer. */
    doc = NULL;
    qw_error_clear(&error);
    status = qw_pdf_view_open_memory(pdf, pdf_size, &view_options, &doc,
                                     &error);
    if (!expect_status(status, QW_STATUS_OK, "open PDF from memory") ||
        doc == NULL) {
        free(pdf);
        return;
    }
    check(qw_pdf_view_page_count(doc) == 1u, "memory PDF has one page");
    check(qw_pdf_view_document_bytes(doc) >= pdf_size,
          "document arena holds a private copy of the input");
    memset(pdf, 0xA5, pdf_size);
    free(pdf);
    pdf = NULL;
    printf("ownership: input overwritten with 0xA5 and freed right after open\n");

    /* Twenty bounded thumbnails from the copied input. */
    for (iteration = 0; iteration < THUMB_REPEATS; ++iteration) {
        memset(&image, 0, sizeof(image));
        status = qw_pdf_raster_thumbnail(doc, 0, THUMB_WIDTH, THUMB_HEIGHT,
                                         &raster_options, &image);
        if (!expect_status(status, QW_STATUS_OK,
                           "thumbnail from the copied input")) {
            qw_pdf_raster_image_free(&image);
            break;
        }
        if (iteration == 0) {
            printf("thumbnail: %dx%d RGBA, ops applied=%lu skipped=%lu, "
                   "repeated %d times\n",
                   image.width, image.height, (unsigned long)image.ops_applied,
                   (unsigned long)image.ops_skipped, THUMB_REPEATS);
        }
        check(image.width > 0 && image.width <= (int)THUMB_WIDTH,
              "thumbnail width stays within the request");
        check(image.height > 0 && image.height <= (int)THUMB_HEIGHT,
              "thumbnail height stays within the request");
        check(image.width == (int)THUMB_WIDTH &&
                  image.height == (int)THUMB_HEIGHT,
              "640x480 page fits the 128x96 request exactly");
        check(image.pixels != NULL &&
                  image.bytes == (size_t)image.width * (size_t)image.height * 4u,
              "thumbnail buffer covers width x height RGBA");
        check(image.ops_skipped == 0u,
              "path-only sample renders without skipped operations");
        if (image.pixels != NULL) {
            size_t offset =
                ((size_t)(image.height / 2) * (size_t)image.width +
                 (size_t)(image.width / 2)) * 4u;
            const unsigned char *pixel = image.pixels + offset;
            check(pixel[0] == 255u && pixel[1] == 0u && pixel[2] == 0u &&
                      pixel[3] == 255u,
                  "center pixel is the red page fill");
            if (iteration == 0) {
                reference = (unsigned char *)malloc(image.bytes);
                check(reference != NULL, "allocate a reference image copy");
                if (reference != NULL) {
                    reference_size = image.bytes;
                    memcpy(reference, image.pixels, image.bytes);
                }
            } else if (reference != NULL && reference_size == image.bytes) {
                check(memcmp(reference, image.pixels, image.bytes) == 0,
                      "repeated thumbnails are pixel-identical");
            }
        }
        qw_pdf_raster_image_free(&image);
        check(image.pixels == NULL && image.bytes == 0u,
              "image free resets the image struct");
        qw_pdf_raster_image_free(&image);
    }
    qw_pdf_raster_image_free(NULL);
    free(reference);
    printf("image lifecycle: %d frees, one double-free and one NULL free\n",
           THUMB_REPEATS);

    /* Budget and argument checks on the same handle. */
    qw_pdf_raster_options_init(&tight_budget);
    tight_budget.max_pixels = 1024u;
    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_thumbnail(doc, 0, THUMB_WIDTH, THUMB_HEIGHT,
                                     &tight_budget, &image);
    expect_status(status, QW_STATUS_ERR_RESOURCE_LIMIT,
                  "pixel budget rejects a 128x96 thumbnail");
    check(image.pixels == NULL, "rejected thumbnail leaves no pixel buffer");
    qw_pdf_raster_image_free(&image);

    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_thumbnail(doc, 0, 0u, THUMB_HEIGHT, &raster_options,
                                     &image);
    expect_status(status, QW_STATUS_ERR_INVALID_ARGUMENT,
                  "zero-width thumbnail request is rejected");
    check(image.pixels == NULL, "invalid thumbnail request leaves no pixels");
    qw_pdf_raster_image_free(&image);

    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_thumbnail(doc, 1, THUMB_WIDTH, THUMB_HEIGHT,
                                     &raster_options, &image);
    expect_status(status, QW_STATUS_ERR_INVALID_ARGUMENT,
                  "out-of-range page thumbnail is rejected");
    check(image.pixels == NULL, "out-of-range page leaves no pixels");
    qw_pdf_raster_image_free(&image);
    printf("limits: 1024-pixel budget, zero width and page 1 rejected\n");

    qw_pdf_view_close(doc);
    qw_pdf_view_close(NULL);
    check(qw_pdf_raster_abi_version() == QUIREWISE_PDF_RASTER_ABI_VERSION,
          "raster ABI version matches the header");
}

static void test_locked_document(const char *path) {
    unsigned char *pdf = NULL;
    size_t pdf_size = 0;
    QwPdfViewOptions view_options;
    QwPdfRasterOptions raster_options;
    QwPdfRasterImage image;
    QwPdfViewDoc *doc = NULL;
    QwError error;
    QwStatus status;

    printf("-- locked (encrypted) document --\n");
    if (!read_file(path, &pdf, &pdf_size)) {
        check(0, "read the encrypted fixture");
        return;
    }
    qw_pdf_view_options_init(&view_options);
    qw_pdf_raster_options_init(&raster_options);
    qw_error_clear(&error);
    status = qw_pdf_view_open_memory(pdf, pdf_size, &view_options, &doc,
                                     &error);
    if (!expect_status(status, QW_STATUS_OK, "open encrypted PDF from memory") ||
        doc == NULL) {
        free(pdf);
        return;
    }
    memset(pdf, 0x5A, pdf_size);
    free(pdf);
    pdf = NULL;
    printf("encrypted: %lu bytes opened from memory, input then overwritten\n",
           (unsigned long)pdf_size);

    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_LOCKED,
          "encrypted document starts LOCKED");
    check(qw_pdf_view_page_count(doc) > 0u,
          "locked document exposes its page count");

    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_page(doc, 0, &raster_options, &image);
    expect_status(status, QW_STATUS_ERR_SECURITY,
                  "raster_page is refused while locked");
    check(image.pixels == NULL, "locked raster_page leaves no pixels");
    qw_pdf_raster_image_free(&image);

    qw_error_clear(&error);
    status = qw_pdf_view_unlock(doc, "wrong", &error);
    expect_status(status, QW_STATUS_ERR_SECURITY, "wrong password is rejected");
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_WRONG_PASSWORD,
          "wrong password sets WRONG_PASSWORD");
    check(error.status == QW_STATUS_ERR_SECURITY,
          "wrong password records a security error");

    qw_error_clear(&error);
    status = qw_pdf_view_unlock(doc, "secret", &error);
    expect_status(status, QW_STATUS_OK, "correct password unlocks");
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_UNLOCKED,
          "successful unlock reports UNLOCKED");

    memset(&image, 0, sizeof(image));
    status = qw_pdf_raster_thumbnail(doc, 0, THUMB_WIDTH, THUMB_HEIGHT,
                                     &raster_options, &image);
    if (expect_status(status, QW_STATUS_OK, "thumbnail after unlock")) {
        check(image.width > 0 && image.width <= (int)THUMB_WIDTH &&
                  image.height > 0 && image.height <= (int)THUMB_HEIGHT,
              "unlocked thumbnail respects the request bounds");
        check(image.pixels != NULL &&
                  image.bytes == (size_t)image.width * (size_t)image.height * 4u,
              "unlocked thumbnail has a complete RGBA buffer");
        qw_pdf_raster_image_free(&image);
    }
    printf("locked: raster_page refused, wrong password rejected, "
           "unlock and thumbnail succeeded\n");
    qw_pdf_view_close(doc);
}

int main(int argc, char **argv) {
    const char *encrypted = NULL;
    int index;

    for (index = 1; index < argc; ++index) {
        if (strcmp(argv[index], "--encrypted") == 0 && index + 1 < argc) {
            encrypted = argv[++index];
        } else {
            fprintf(stderr, "usage: %s [--encrypted <encrypted.pdf>]\n",
                    argv[0]);
            return 2;
        }
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("Quirewise native consumer: view ABI %lu, raster ABI %lu\n",
           (unsigned long)qw_pdf_view_abi_version(),
           (unsigned long)qw_pdf_raster_abi_version());

    test_self_contained_memory_pdf();
    if (encrypted != NULL) {
        test_locked_document(encrypted);
    } else {
        printf("-- locked document: skipped (pass --encrypted <file>) --\n");
    }

    if (failures != 0) {
        printf("FAILED: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("PASS: %d checks\n", checks);
    return 0;
}
