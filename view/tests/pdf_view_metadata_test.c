/*
 * Document metadata snapshot tests: same-open-handle decoding, missing/empty/
 * invalid states, UTF-16/UTF-8/PDFDocEncoding, size bounds, snapshot stability
 * after the file is moved or replaced, and locked/unlocked encrypted metadata.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "quirewise/pdf_view/pdf_view.h"

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_metadata_test: %s\n", message);
    }
}

typedef struct ByteBuffer {
    unsigned char *data;
    size_t size;
    size_t capacity;
} ByteBuffer;

static void buffer_init(ByteBuffer *buffer) {
    memset(buffer, 0, sizeof(*buffer));
}

static void buffer_free(ByteBuffer *buffer) {
    free(buffer->data);
    memset(buffer, 0, sizeof(*buffer));
}

static void buffer_reserve(ByteBuffer *buffer, size_t extra) {
    size_t need = buffer->size + extra;
    size_t capacity;
    unsigned char *data;

    if (need <= buffer->capacity) {
        return;
    }
    capacity = buffer->capacity != 0u ? buffer->capacity : 256u;
    while (capacity < need) {
        capacity *= 2u;
    }
    data = (unsigned char *)realloc(buffer->data, capacity);
    if (data == NULL) {
        fprintf(stderr, "pdf_view_metadata_test: out of memory\n");
        exit(2);
    }
    buffer->data = data;
    buffer->capacity = capacity;
}

static void buffer_append(ByteBuffer *buffer, const void *data, size_t size) {
    if (size == 0u) {
        return;
    }
    buffer_reserve(buffer, size);
    memcpy(buffer->data + buffer->size, data, size);
    buffer->size += size;
}

static void buffer_text(ByteBuffer *buffer, const char *text) {
    buffer_append(buffer, text, strlen(text));
}

static void buffer_hex(ByteBuffer *buffer, const unsigned char *data,
                       size_t size) {
    static const char digits[] = "0123456789ABCDEF";
    size_t index;

    buffer_text(buffer, "<");
    buffer_reserve(buffer, size * 2u);
    for (index = 0u; index < size; ++index) {
        char pair[2];
        pair[0] = digits[data[index] >> 4];
        pair[1] = digits[data[index] & 15u];
        buffer_append(buffer, pair, 2u);
    }
    buffer_text(buffer, ">");
}

static void buffer_utf16(ByteBuffer *buffer, const uint16_t *units,
                         size_t count) {
    static const unsigned char bom[2] = {0xFEu, 0xFFu};
    size_t index;

    buffer_append(buffer, bom, sizeof(bom));
    for (index = 0u; index < count; ++index) {
        unsigned char pair[2];
        pair[0] = (unsigned char)(units[index] >> 8);
        pair[1] = (unsigned char)(units[index] & 0xFFu);
        buffer_append(buffer, pair, 2u);
    }
}

static void buffer_repeat(ByteBuffer *buffer, unsigned char byte, size_t count) {
    size_t index;

    buffer_reserve(buffer, count);
    for (index = 0u; index < count; ++index) {
        buffer->data[buffer->size + index] = byte;
    }
    buffer->size += count;
}

static void info_begin(ByteBuffer *info) {
    buffer_text(info, "<<");
}

static void info_end(ByteBuffer *info) {
    buffer_text(info, " >>");
}

static void info_raw(ByteBuffer *info, const char *key, const char *raw) {
    buffer_text(info, " /");
    buffer_text(info, key);
    buffer_text(info, " ");
    buffer_text(info, raw);
}

static void info_hex(ByteBuffer *info, const char *key,
                     const unsigned char *data, size_t size) {
    buffer_text(info, " /");
    buffer_text(info, key);
    buffer_text(info, " ");
    buffer_hex(info, data, size);
}

static void info_utf16(ByteBuffer *info, const char *key,
                       const uint16_t *units, size_t count) {
    ByteBuffer raw;
    buffer_init(&raw);
    buffer_utf16(&raw, units, count);
    info_hex(info, key, raw.data, raw.size);
    buffer_free(&raw);
}

static void info_utf8bom(ByteBuffer *info, const char *key,
                         const unsigned char *data, size_t size) {
    ByteBuffer raw;
    static const unsigned char bom[3] = {0xEFu, 0xBBu, 0xBFu};
    buffer_init(&raw);
    buffer_append(&raw, bom, sizeof(bom));
    buffer_append(&raw, data, size);
    info_hex(info, key, raw.data, raw.size);
    buffer_free(&raw);
}

static void info_repeat_hex(ByteBuffer *info, const char *key,
                            unsigned char byte, size_t count) {
    ByteBuffer raw;
    buffer_init(&raw);
    buffer_repeat(&raw, byte, count);
    info_hex(info, key, raw.data, raw.size);
    buffer_free(&raw);
}

/*
 * Builds a one-page PDF.  Object 4 is the /Info dictionary when include_info
 * is set; its bytes are the raw object body (usually a dictionary).  When
 * include_info is clear, the document has no /Info entry.
 */
static unsigned char *build_pdf(const unsigned char *info, size_t info_size,
                                int include_info, unsigned width,
                                unsigned height, size_t *out_size) {
    static const char content[] = "q 0 0 1 rg 20 20 80 60 re f Q";
    ByteBuffer pdf;
    size_t offsets[6] = {0};
    char text[512];
    int number;
    size_t xref;

    buffer_init(&pdf);
    buffer_text(&pdf, "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");
    offsets[1] = pdf.size;
    buffer_text(&pdf, "1 0 obj\n<< /Type /Catalog /Pages 2 0 R >>\nendobj\n");
    offsets[2] = pdf.size;
    buffer_text(&pdf,
                "2 0 obj\n<< /Type /Pages /Kids [3 0 R] /Count 1 >>\nendobj\n");
    offsets[3] = pdf.size;
    snprintf(text, sizeof(text),
             "3 0 obj\n<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %u %u] "
             "/Resources << >> /Contents 5 0 R >>\nendobj\n",
             width, height);
    buffer_text(&pdf, text);
    if (include_info) {
        offsets[4] = pdf.size;
        buffer_text(&pdf, "4 0 obj\n");
        buffer_append(&pdf, info, info_size);
        buffer_text(&pdf, "\nendobj\n");
    }
    offsets[5] = pdf.size;
    snprintf(text, sizeof(text), "5 0 obj\n<< /Length %zu >>\nstream\n",
             strlen(content));
    buffer_text(&pdf, text);
    buffer_text(&pdf, content);
    buffer_text(&pdf, "\nendstream\nendobj\n");
    xref = pdf.size;
    buffer_text(&pdf, "xref\n0 6\n0000000000 65535 f \n");
    for (number = 1; number <= 5; ++number) {
        if (offsets[number] == 0u) {
            buffer_text(&pdf, "0000000000 65535 f \n");
        } else {
            snprintf(text, sizeof(text), "%010zu 00000 n \n",
                     offsets[number]);
            buffer_text(&pdf, text);
        }
    }
    snprintf(text, sizeof(text),
             "trailer\n<< /Size 6 /Root 1 0 R%s >>\nstartxref\n%zu\n%%%%EOF\n",
             include_info ? " /Info 4 0 R" : "", xref);
    buffer_text(&pdf, text);
    *out_size = pdf.size;
    return pdf.data;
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
    if (data == NULL || fread(data, 1u, (size_t)length, file) !=
                            (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static int write_file(const char *path, const unsigned char *data,
                      size_t size) {
    FILE *file = fopen(path, "wb");
    int ok;

    if (file == NULL) {
        return 0;
    }
    ok = fwrite(data, 1u, size, file) == size;
    fclose(file);
    return ok;
}

static int make_temp_path(char *path, size_t capacity) {
#if defined(_WIN32)
    return GetTempFileNameA(".", "qwm", 0, path) != 0 &&
           capacity > 0u;
#else
    return snprintf(path, capacity, "/tmp/quirewise-meta-%ld.pdf",
                    (long)getpid()) > 0;
#endif
}

/* Chinese expectations as explicit UTF-8 bytes, independent of source charset. */
#define UTF8_TITLE "\xE6\x96\x87\xE6\xA1\xA3\xE6\xA0\x87\xE9\xA2\x98" \
                   "\xEF\xBC\x9A\xE5\x9B\x9B\xE5\xAD\xA3"
#define UTF8_AUTHOR "\xE6\x9D\x8E\xE9\x9B\xB7"
#define UTF8_SUBJECT "\xE4\xB8\xBB\xE9\xA2\x98\xEF\xBC\x9A" \
                     "\xE5\x9B\x9B\xE5\xAD\xA3"
#define UTF8_CREATOR "\x51\x75\x69\x72\x65\x77\x69\x73\x65\x20" \
                     "\xE6\xB5\x8B\xE8\xAF\x95"
#define UTF8_UTF16_EXTRA "\xE4\xB8\xAD\xE6\x96\x87\xE6\xA0\x87\xE9\xA2\x98" \
                         "\xF0\x9F\x8C\x8A"
#define UTF8_AUTHOR2 "\xE4\xBD\x9C\xE8\x80\x85\xEF\xBC\x9A" \
                     "\xE6\x9D\x8E\xE9\x9B\xB7"
#define UTF8_LONG_AUTHOR "\xE9\x95\xBF\xE4\xBD\x9C\xE8\x80\x85"
#define UTF8_NORMAL_AUTHOR "\xE6\xAD\xA3\xE5\xB8\xB8\xE4\xBD\x9C\xE8\x80\x85"
#define UTF8_VALID_AUTHOR "\xE6\x9C\x89\xE6\x95\x88\xE4\xBD\x9C\xE8\x80\x85"
#define UTF8_SNAP_A "\xE5\xBF\xAB\xE7\x85\xA7\x20\x41"
#define UTF8_SNAP_A_AUTHOR "\xE4\xBD\x9C\xE8\x80\x85\x20\x41"
#define UTF8_SNAP_B "\xE5\xBF\xAB\xE7\x85\xA7\x20\x42"
#define UTF8_SNAP_B_AUTHOR "\xE4\xBD\x9C\xE8\x80\x85\x20\x42"

static QwPdfViewDoc *open_bytes(const unsigned char *pdf, size_t size,
                                const QwPdfViewOptions *options,
                                const char *label) {
    QwPdfViewDoc *doc = NULL;
    QwStatus status = qw_pdf_view_open_memory(pdf, size, options, &doc, NULL);

    check(status == QW_STATUS_OK && doc != NULL, label);
    return doc;
}

static void check_page_navigation(QwPdfViewDoc *doc, double width,
                                  double height) {
    QwPdfViewPageInfo page;
    const uint8_t *content = NULL;
    size_t content_size = 0u;

    memset(&page, 0, sizeof(page));
    check(qw_pdf_view_page_count(doc) == 1u,
          "metadata does not disturb the page count");
    check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK,
          "page info still works with damaged or absent metadata");
    check(page.width == width && page.height == height,
          "page geometry is unchanged by metadata");
    check(qw_pdf_view_page_content(doc, 0u, &content, &content_size) ==
                  QW_STATUS_OK &&
              content != NULL && content_size > 0u,
          "page content is still readable");
}

static void test_rich_metadata(void) {
    static const uint16_t title16[] = {0x6587, 0x6863, 0x6807, 0x9898,
                                       0xFF1A, 0x56DB, 0x5B63};
    static const uint16_t author16[] = {0x674E, 0x96F7};
    static const uint16_t creator16[] = {0x51, 0x75, 0x69, 0x72, 0x65,
                                         0x77, 0x69, 0x73, 0x65, 0x20,
                                         0x6D4B, 0x8BD5};
    static const unsigned char subject8[] = {
        0xE4, 0xB8, 0xBB, 0xE9, 0xA2, 0x98, 0xEF, 0xBC, 0x9A,
        0xE5, 0x9B, 0x9B, 0xE5, 0xAD, 0xA3};
    static const unsigned char keywords[] = "four,seasons";
    static const unsigned char created[] = "D:20261215153000+08'00'";
    static const unsigned char modified[] = "D:20261215073000Z";
    ByteBuffer info;
    ByteBuffer producer;
    static const uint16_t producer16[] = {0x51, 0x75, 0x69, 0x72, 0x65,
                                          0x77, 0x69, 0x73, 0x65, 0x20,
                                          0x53, 0x44, 0x4B};
    unsigned char *pdf;
    size_t pdf_size = 0u;
    QwPdfViewDoc *doc;
    QwPdfViewMetadata meta;
    QwPdfViewMetadata again;
    QwPdfViewMetadata empty;
    size_t bytes;

    buffer_init(&info);
    buffer_init(&producer);
    info_begin(&info);
    info_utf16(&info, "Title", title16,
               sizeof(title16) / sizeof(title16[0]));
    info_utf16(&info, "Author", author16,
               sizeof(author16) / sizeof(author16[0]));
    info_utf8bom(&info, "Subject", subject8, sizeof(subject8));
    info_hex(&info, "Keywords", keywords, sizeof(keywords) - 1u);
    info_utf16(&info, "Creator", creator16,
               sizeof(creator16) / sizeof(creator16[0]));
    buffer_utf16(&producer, producer16,
                 sizeof(producer16) / sizeof(producer16[0]));
    info_hex(&info, "Producer", producer.data, producer.size);
    info_hex(&info, "CreationDate", created, sizeof(created) - 1u);
    info_hex(&info, "ModDate", modified, sizeof(modified) - 1u);
    info_end(&info);
    buffer_free(&producer);

    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "rich metadata document opens");
    free(pdf);
    if (doc == NULL) {
        return;
    }

    memset(&meta, 0, sizeof(meta));
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
          "rich metadata query succeeds");
    check(meta.struct_size == sizeof(meta), "metadata struct_size is filled");
    check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT,
          "rich /Info is present");
    check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT && meta.title != NULL &&
              strcmp(meta.title, UTF8_TITLE) == 0,
          "UTF-16BE Chinese title decodes to UTF-8");
    check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.author != NULL && strcmp(meta.author, UTF8_AUTHOR) == 0,
          "UTF-16BE Chinese author decodes to UTF-8");
    check(meta.subject_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.subject != NULL && strcmp(meta.subject, UTF8_SUBJECT) == 0,
          "UTF-8 BOM subject decodes to UTF-8");
    check(meta.keywords_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.keywords != NULL && strcmp(meta.keywords, "four,seasons") == 0,
          "PDFDocEncoding keywords decode to UTF-8");
    check(meta.creator_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.creator != NULL && strcmp(meta.creator, UTF8_CREATOR) == 0,
          "UTF-16BE creator decodes to UTF-8");
    check(meta.producer_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.producer != NULL &&
              strcmp(meta.producer, "Quirewise SDK") == 0,
          "UTF-16BE producer decodes to UTF-8");
    check(meta.created_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.created != NULL &&
              strcmp(meta.created, "D:20261215153000+08'00'") == 0,
          "CreationDate with +08'00' timezone is returned verbatim");
    check(meta.modified_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.modified != NULL &&
              strcmp(meta.modified, "D:20261215073000Z") == 0,
          "ModDate with Z timezone is returned verbatim");

    bytes = qw_pdf_view_document_bytes(doc);
    memset(&again, 0, sizeof(again));
    check(qw_pdf_view_metadata(doc, &again) == QW_STATUS_OK,
          "second metadata query succeeds");
    check(again.title == meta.title && again.author == meta.author &&
              again.created == meta.created,
          "repeated query returns the same cached snapshot pointers");
    check(qw_pdf_view_document_bytes(doc) == bytes,
          "repeated query does not grow the document arena");

    memset(&empty, 0, sizeof(empty));
    check(qw_pdf_view_metadata(NULL, &empty) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL handle is rejected");
    check(empty.struct_size == sizeof(empty) &&
              empty.info_state == QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE &&
              empty.title_state == QW_PDF_VIEW_METADATA_UNAVAILABLE &&
              empty.title == NULL,
          "NULL handle reports UNAVAILABLE, not ABSENT");
    check(qw_pdf_view_metadata(doc, NULL) == QW_STATUS_ERR_INVALID_ARGUMENT,
          "NULL output is rejected");
    check_page_navigation(doc, 200.0, 300.0);
    qw_pdf_view_close(doc);
}

static void test_missing_empty_and_whitespace(void) {
    unsigned char *pdf;
    size_t pdf_size = 0u;
    QwPdfViewDoc *doc;
    QwPdfViewMetadata meta;
    ByteBuffer info;

    /* 1. No /Info at all. */
    pdf = build_pdf(NULL, 0u, 0, 200u, 300u, &pdf_size);
    doc = open_bytes(pdf, pdf_size, NULL, "document without /Info opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "missing /Info query succeeds");
        check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_ABSENT,
              "missing /Info is reported ABSENT");
        check(meta.title_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.author_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.title == NULL && meta.author == NULL,
              "fields of a missing /Info are ABSENT with NULL pointers");
        check_page_navigation(doc, 200.0, 300.0);
        qw_pdf_view_close(doc);
    }

    /* 2. /Info present but only an unrelated key. */
    buffer_init(&info);
    info_begin(&info);
    info_hex(&info, "Subject", (const unsigned char *)"only subject", 12u);
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "partial /Info document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "partial /Info query succeeds");
        check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT,
              "partial /Info is PRESENT");
        check(meta.title_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.author_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.title == NULL && meta.author == NULL,
              "missing keys are ABSENT, distinct from an empty string");
        check(meta.subject_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.subject != NULL &&
                  strcmp(meta.subject, "only subject") == 0,
              "present key is decoded");
        qw_pdf_view_close(doc);
    }

    /* 3. Empty strings, whitespace, and an explicit PDF null. */
    buffer_init(&info);
    info_begin(&info);
    info_raw(&info, "Title", "()");
    info_raw(&info, "Author", "()");
    info_raw(&info, "Subject", "(   )");
    info_raw(&info, "Keywords", "null");
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "empty-string /Info opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "empty-string query succeeds");
        check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT,
              "empty-string /Info is PRESENT");
        check(meta.title_state == QW_PDF_VIEW_METADATA_EMPTY &&
                  meta.title != NULL && meta.title[0] == '\0',
              "empty Title is EMPTY with an empty string, not NULL");
        check(meta.author_state == QW_PDF_VIEW_METADATA_EMPTY &&
                  meta.author != NULL && meta.author[0] == '\0',
              "empty Author is EMPTY with an empty string");
        check(meta.subject_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.subject != NULL && strcmp(meta.subject, "   ") == 0,
              "whitespace is a present value, not empty");
        check(meta.keywords_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.keywords == NULL,
              "an explicit null entry is ABSENT");
        check_page_navigation(doc, 200.0, 300.0);
        qw_pdf_view_close(doc);
    }
}

static void test_encodings_and_names(void) {
    static const unsigned char pdfdoc_title[] = {0x43, 0x61, 0x66, 0xE9};
    static const unsigned char pdfdoc_subject[] = {0x80};
    static const unsigned char utf8_subject[] = {
        0xE4, 0xB8, 0xBB, 0xE9, 0xA2, 0x98, 0xEF, 0xBC, 0x9A,
        0xE5, 0x9B, 0x9B, 0xE5, 0xAD, 0xA3};
    static const uint16_t extra_title[] = {0x4E2D, 0x6587, 0x6807, 0x9898,
                                           0xD83C, 0xDF0A};
    static const uint16_t extra_author[] = {0x4F5C, 0x8005, 0xFF1A, 0x674E,
                                            0x96F7};
    ByteBuffer info;
    unsigned char *pdf;
    size_t pdf_size = 0u;
    QwPdfViewDoc *doc;
    QwPdfViewMetadata meta;

    buffer_init(&info);
    info_begin(&info);
    info_hex(&info, "Title", pdfdoc_title, sizeof(pdfdoc_title));
    info_hex(&info, "Author", (const unsigned char *)"Auteur", 6u);
    info_hex(&info, "Subject", pdfdoc_subject, sizeof(pdfdoc_subject));
    info_utf8bom(&info, "Keywords", utf8_subject, sizeof(utf8_subject));
    info_raw(&info, "Creator", "/MyName");
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "PDFDoc/name document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "PDFDoc/name query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.title != NULL &&
                  strcmp(meta.title, "Caf\xC3\xA9") == 0,
              "PDFDocEncoding 0xE9 becomes UTF-8 Café");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL && strcmp(meta.author, "Auteur") == 0,
              "ASCII author is present");
        check(meta.subject_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.subject != NULL &&
                  strcmp(meta.subject, "\xE2\x80\xA2") == 0,
              "PDFDocEncoding 0x80 becomes the bullet U+2022");
        check(meta.keywords_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.keywords != NULL &&
                  strcmp(meta.keywords, UTF8_SUBJECT) == 0,
              "UTF-8 BOM value is decoded");
        check(meta.creator_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.creator != NULL && strcmp(meta.creator, "MyName") == 0,
              "a PDF name value follows the shared decoder");
        qw_pdf_view_close(doc);
    }

    buffer_init(&info);
    info_begin(&info);
    info_utf16(&info, "Title", extra_title,
               sizeof(extra_title) / sizeof(extra_title[0]));
    info_utf16(&info, "Author", extra_author,
               sizeof(extra_author) / sizeof(extra_author[0]));
    info_hex(&info, "CreationDate",
             (const unsigned char *)"D:20261214233000-05'00'",
             sizeof("D:20261214233000-05'00'") - 1u);
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "UTF-16 surrogate document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "UTF-16 surrogate query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.title != NULL &&
                  strcmp(meta.title, UTF8_UTF16_EXTRA) == 0,
              "UTF-16BE surrogate pair becomes four UTF-8 bytes");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL &&
                  strcmp(meta.author, UTF8_AUTHOR2) == 0,
              "UTF-16BE author decodes");
        check(meta.created_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.created != NULL &&
                  strcmp(meta.created, "D:20261214233000-05'00'") == 0,
              "CreationDate with -05'00' timezone is returned verbatim");
        qw_pdf_view_close(doc);
    }
}

static void test_damaged_and_oversized_fields(void) {
    static const unsigned char invalid_utf8[] = {0xEFu, 0xBBu, 0xBFu, 0xFFu,
                                                 0xFEu};
    static const unsigned char embedded_nul[] = {0xFEu, 0xFFu, 0x00u, 0x41u,
                                                 0x00u, 0x00u, 0x00u, 0x42u};
    static const unsigned char unpaired[] = {0xFEu, 0xFFu, 0xD8u, 0x00u,
                                             0x00u, 0x41u};
    static const unsigned char odd_utf16[] = {0xFEu, 0xFFu, 0x00u, 0x41u,
                                              0x00u};
    static const unsigned char mod_date[] = "D:20261215073000Z";
    static const uint16_t valid_author[] = {0x6709, 0x6548, 0x4F5C, 0x8005};
    static const uint16_t normal_author[] = {0x6B63, 0x5E38, 0x4F5C, 0x8005};
    static const uint16_t long_author[] = {0x957F, 0x4F5C, 0x8005};
    ByteBuffer info;
    unsigned char *pdf;
    size_t pdf_size = 0u;
    QwPdfViewDoc *doc;
    QwPdfViewMetadata meta;

    /* Wrong types, invalid UTF-8, embedded NUL; page queries still work. */
    buffer_init(&info);
    info_begin(&info);
    info_raw(&info, "Title", "12345");
    info_raw(&info, "Author", "[(a)]");
    info_raw(&info, "Subject", "true");
    info_raw(&info, "Keywords", "null");
    info_hex(&info, "Creator", invalid_utf8, sizeof(invalid_utf8));
    info_hex(&info, "Producer", embedded_nul, sizeof(embedded_nul));
    info_raw(&info, "CreationDate", "17");
    info_hex(&info, "ModDate", mod_date, sizeof(mod_date) - 1u);
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "invalid-type metadata document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "invalid-type metadata query succeeds");
        check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT,
              "invalid fields still have a present /Info");
        check(meta.title_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.title == NULL,
              "integer Title is INVALID");
        check(meta.author_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.author == NULL,
              "array Author is INVALID");
        check(meta.subject_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.subject == NULL,
              "boolean Subject is INVALID");
        check(meta.keywords_state == QW_PDF_VIEW_METADATA_ABSENT &&
                  meta.keywords == NULL,
              "null Keywords is ABSENT");
        check(meta.creator_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.creator == NULL,
              "invalid UTF-8 after a BOM is INVALID");
        check(meta.producer_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.producer == NULL,
              "embedded NUL in UTF-16 is INVALID");
        check(meta.created_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.created == NULL,
              "integer CreationDate is INVALID");
        check(meta.modified_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.modified != NULL &&
                  strcmp(meta.modified, "D:20261215073000Z") == 0,
              "one damaged field does not hide a valid sibling");
        check_page_navigation(doc, 200.0, 300.0);
        qw_pdf_view_close(doc);
    }

    /* Broken indirect reference on one field. */
    buffer_init(&info);
    info_begin(&info);
    info_raw(&info, "Title", "99 0 R");
    info_utf16(&info, "Author", valid_author,
               sizeof(valid_author) / sizeof(valid_author[0]));
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "broken-reference document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "broken-reference query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.title == NULL,
              "broken reference is INVALID, not ABSENT");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL &&
                  strcmp(meta.author, UTF8_VALID_AUTHOR) == 0,
              "valid author survives a broken sibling");
        qw_pdf_view_close(doc);
    }

    /* /Info resolves to a non-dictionary object. */
    {
        static const unsigned char not_a_dict[] = "42";
        pdf = build_pdf(not_a_dict, sizeof(not_a_dict) - 1u, 1, 200u, 300u,
                        &pdf_size);
        doc = open_bytes(pdf, pdf_size, NULL,
                         "non-dictionary /Info document opens");
        free(pdf);
        if (doc != NULL) {
            memset(&meta, 0, sizeof(meta));
            check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
                  "non-dictionary /Info query succeeds");
            check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_INVALID,
                  "non-dictionary /Info is INVALID");
            check(meta.title_state == QW_PDF_VIEW_METADATA_INVALID &&
                      meta.author_state == QW_PDF_VIEW_METADATA_INVALID &&
                      meta.title == NULL && meta.author == NULL,
                  "fields of an invalid /Info are INVALID");
            check_page_navigation(doc, 200.0, 300.0);
            qw_pdf_view_close(doc);
        }
    }

    /* A UTF-16 unpaired surrogate becomes U+FFFD; an odd tail byte is dropped. */
    buffer_init(&info);
    info_begin(&info);
    info_hex(&info, "Title", unpaired, sizeof(unpaired));
    info_hex(&info, "Author", odd_utf16, sizeof(odd_utf16));
    info_hex(&info, "Subject", embedded_nul, sizeof(embedded_nul));
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "damaged-UTF-16 document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "damaged-UTF-16 query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.title != NULL &&
                  strcmp(meta.title, "\xEF\xBF\xBD" "A") == 0,
              "unpaired surrogate becomes U+FFFD followed by A");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL && strcmp(meta.author, "A") == 0,
              "odd trailing UTF-16 byte is ignored by the decoder");
        check(meta.subject_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.subject == NULL,
              "embedded NUL is still rejected");
        qw_pdf_view_close(doc);
    }

    /* Over the 64 KiB raw limit versus a long but accepted field. */
    buffer_init(&info);
    info_begin(&info);
    info_repeat_hex(&info, "Title", 'T', 65537u);
    info_utf16(&info, "Author", normal_author,
               sizeof(normal_author) / sizeof(normal_author[0]));
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "overlong-title document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "overlong-title query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_INVALID &&
                  meta.title == NULL,
              "a field over 64 KiB raw is INVALID and not decoded");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL &&
                  strcmp(meta.author, UTF8_NORMAL_AUTHOR) == 0,
              "a normal sibling of an oversized field is unaffected");
        check_page_navigation(doc, 200.0, 300.0);
        qw_pdf_view_close(doc);
    }

    buffer_init(&info);
    info_begin(&info);
    info_repeat_hex(&info, "Title", 'A', 60000u);
    info_utf16(&info, "Author", long_author,
               sizeof(long_author) / sizeof(long_author[0]));
    info_end(&info);
    pdf = build_pdf(info.data, info.size, 1, 200u, 300u, &pdf_size);
    buffer_free(&info);
    doc = open_bytes(pdf, pdf_size, NULL, "long-title document opens");
    free(pdf);
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
              "long-title query succeeds");
        check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.title != NULL && strlen(meta.title) == 60000u &&
                  meta.title[0] == 'A' && meta.title[59999] == 'A',
              "a 60,000-byte title is returned in full");
        check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                  meta.author != NULL &&
                  strcmp(meta.author, UTF8_LONG_AUTHOR) == 0,
              "author of a long-title document decodes");
        qw_pdf_view_close(doc);
    }
}

static void test_snapshot_survives_file_change(void) {
    static const uint16_t snap_a_title[] = {0x5FEB, 0x7167, 0x20, 0x41};
    static const uint16_t snap_a_author[] = {0x4F5C, 0x8005, 0x20, 0x41};
    static const uint16_t snap_b_title[] = {0x5FEB, 0x7167, 0x20, 0x42};
    static const uint16_t snap_b_author[] = {0x4F5C, 0x8005, 0x20, 0x42};
    ByteBuffer info_a;
    ByteBuffer info_b;
    unsigned char *pdf_a;
    unsigned char *pdf_b;
    size_t size_a = 0u;
    size_t size_b = 0u;
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewMetadata meta;
    QwPdfViewPageInfo page;

    buffer_init(&info_a);
    info_begin(&info_a);
    info_utf16(&info_a, "Title", snap_a_title,
               sizeof(snap_a_title) / sizeof(snap_a_title[0]));
    info_utf16(&info_a, "Author", snap_a_author,
               sizeof(snap_a_author) / sizeof(snap_a_author[0]));
    info_end(&info_a);
    pdf_a = build_pdf(info_a.data, info_a.size, 1, 200u, 300u, &size_a);
    buffer_free(&info_a);

    buffer_init(&info_b);
    info_begin(&info_b);
    info_utf16(&info_b, "Title", snap_b_title,
               sizeof(snap_b_title) / sizeof(snap_b_title[0]));
    info_utf16(&info_b, "Author", snap_b_author,
               sizeof(snap_b_author) / sizeof(snap_b_author[0]));
    info_end(&info_b);
    pdf_b = build_pdf(info_b.data, info_b.size, 1, 300u, 400u, &size_b);
    buffer_free(&info_b);

    check(make_temp_path(path, sizeof(path)), "temporary snapshot path");
    check(write_file(path, pdf_a, size_a), "snapshot A written");
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK &&
              doc != NULL,
          "snapshot file opens");
    if (doc == NULL) {
        remove(path);
        free(pdf_a);
        free(pdf_b);
        return;
    }
    memset(&meta, 0, sizeof(meta));
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
          "snapshot A metadata query");
    check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.title != NULL && strcmp(meta.title, UTF8_SNAP_A) == 0 &&
              meta.author != NULL &&
              strcmp(meta.author, UTF8_SNAP_A_AUTHOR) == 0,
          "snapshot A metadata read before replacement");

    /* Replace the path with a different document while the handle is open. */
    check(write_file(path, pdf_b, size_b), "snapshot path replaced with B");
    memset(&page, 0, sizeof(page));
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
          "metadata query after replacement");
    check(meta.title_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.title != NULL && strcmp(meta.title, UTF8_SNAP_A) == 0 &&
              meta.author != NULL &&
              strcmp(meta.author, UTF8_SNAP_A_AUTHOR) == 0,
          "replaced file does not change the opened snapshot metadata");
    check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK &&
              page.width == 200.0 && page.height == 300.0,
          "replaced file does not change the opened snapshot page");

    /* Delete the path entirely; the snapshot still answers. */
    check(remove(path) == 0, "snapshot path removed");
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK &&
              meta.title != NULL && strcmp(meta.title, UTF8_SNAP_A) == 0,
          "deleted file leaves the opened snapshot metadata intact");
    check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK &&
              page.width == 200.0,
          "deleted file leaves the opened snapshot page intact");
    qw_pdf_view_close(doc);

    /* A fresh open of the new path yields B. */
    check(write_file(path, pdf_b, size_b), "snapshot B written");
    doc = NULL;
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK &&
              doc != NULL,
          "snapshot B opens");
    if (doc != NULL) {
        memset(&meta, 0, sizeof(meta));
        check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK &&
                  meta.title != NULL && strcmp(meta.title, UTF8_SNAP_B) == 0 &&
                  meta.author != NULL &&
                  strcmp(meta.author, UTF8_SNAP_B_AUTHOR) == 0,
              "a fresh open reads snapshot B");
        check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK &&
                  page.width == 300.0 && page.height == 400.0,
              "a fresh open reads snapshot B page geometry");
        qw_pdf_view_close(doc);
    }
    remove(path);
    free(pdf_a);
    free(pdf_b);
}

static void test_encrypted_locked_and_unlocked(void) {
    size_t size = 0u;
    unsigned char *bytes = read_fixture("encrypted-rc4.pdf", &size);
    QwPdfViewDoc *doc = NULL;
    QwPdfViewMetadata meta;
    QwPdfViewOptions options;
    QwPdfViewPageInfo page;
    QwError error;

    check(bytes != NULL, "encrypted metadata fixture present");
    if (bytes == NULL) {
        return;
    }
    qw_error_clear(&error);
    check(qw_pdf_view_open_memory(bytes, size, NULL, &doc, &error) ==
              QW_STATUS_OK &&
              doc != NULL,
          "encrypted document opens as a locked handle");
    free(bytes);
    if (doc == NULL) {
        return;
    }
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_LOCKED,
          "encrypted document is locked");
    memset(&meta, 0, sizeof(meta));
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
          "locked metadata query succeeds");
    check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE &&
              meta.title_state == QW_PDF_VIEW_METADATA_UNAVAILABLE &&
              meta.author_state == QW_PDF_VIEW_METADATA_UNAVAILABLE &&
              meta.created_state == QW_PDF_VIEW_METADATA_UNAVAILABLE &&
              meta.title == NULL && meta.author == NULL,
          "locked metadata reports UNAVAILABLE with NULL strings");
    check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_ERR_SECURITY,
          "locked document still rejects page geometry");
    check(qw_pdf_view_unlock(doc, "wrong", &error) ==
              QW_STATUS_ERR_SECURITY,
          "wrong password is rejected");
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK &&
              meta.info_state == QW_PDF_VIEW_METADATA_INFO_UNAVAILABLE,
          "wrong-password handle keeps metadata UNAVAILABLE");

    check(qw_pdf_view_unlock(doc, "secret", &error) == QW_STATUS_OK,
          "correct password unlocks the document");
    memset(&meta, 0, sizeof(meta));
    check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK,
          "unlocked metadata query succeeds");
    check(meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT,
          "unlocked encrypted /Info is PRESENT");
    check(meta.title_state == QW_PDF_VIEW_METADATA_ABSENT &&
              meta.title == NULL,
          "encrypted fixture has no Title");
    check(meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.author != NULL &&
              strcmp(meta.author, "Evangelos Vlachogiannis") == 0,
          "encrypted Author decrypts to the original UTF-8 string");
    check(meta.creator_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.creator != NULL && strcmp(meta.creator, "Writer") == 0,
          "encrypted Creator decrypts to the original UTF-8 string");
    check(meta.producer_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.producer != NULL &&
              strcmp(meta.producer, "OpenOffice.org 2.1") == 0,
          "encrypted Producer decrypts to the original UTF-8 string");
    check(meta.created_state == QW_PDF_VIEW_METADATA_PRESENT &&
              meta.created != NULL &&
              strcmp(meta.created, "D:20070223175637+02'00'") == 0,
          "encrypted CreationDate decrypts with its timezone suffix");
    check(qw_pdf_view_page_info(doc, 0u, &page) == QW_STATUS_OK &&
              page.width == 595.0 && page.height == 842.0,
          "page geometry works after unlock");
    qw_pdf_view_close(doc);

    /* Opening with the password directly yields metadata immediately. */
    bytes = read_fixture("encrypted-rc4.pdf", &size);
    if (bytes != NULL) {
        qw_pdf_view_options_init(&options);
        options.password = "secret";
        doc = open_bytes(bytes, size, &options,
                         "encrypted document opens with password");
        free(bytes);
        if (doc != NULL) {
            memset(&meta, 0, sizeof(meta));
            check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_UNLOCKED,
                  "password open is unlocked");
            check(qw_pdf_view_metadata(doc, &meta) == QW_STATUS_OK &&
                      meta.info_state == QW_PDF_VIEW_METADATA_INFO_PRESENT &&
                      meta.author_state == QW_PDF_VIEW_METADATA_PRESENT &&
                      meta.author != NULL &&
                      strcmp(meta.author, "Evangelos Vlachogiannis") == 0,
                  "password open exposes metadata without a second reopen");
            qw_pdf_view_close(doc);
        }
    }
}

int main(void) {
    test_rich_metadata();
    test_missing_empty_and_whitespace();
    test_encodings_and_names();
    test_damaged_and_oversized_fields();
    test_snapshot_survives_file_change();
    test_encrypted_locked_and_unlocked();
    if (failures != 0) {
        fprintf(stderr, "pdf_view_metadata_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_view_metadata_test: all checks passed\n");
    return 0;
}
