/*
 * Shared image entries inside one display list.
 *
 * Reuse is keyed by parsed document-object identity plus placement flip and
 * image interpretation parameters. Resource names and equal payload bytes
 * alone never merge entries. The cases cover repeated page XObjects, an
 * alias to the same object, opposite flips, /SMask, /Decode, two distinct
 * objects with identical pixels, form-resource shadowing, separate edited
 * snapshots and pre-cancelled rendering.
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_render/pdf_render.h"

static int failures;
static int checks;

#define CHECK(condition, message)                                           \
    do {                                                                    \
        ++checks;                                                           \
        if (!(condition)) {                                                 \
            ++failures;                                                     \
            fprintf(stderr, "pdf_render_image_reuse_test: %s\n", message); \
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
        while (next < b->size + size) {
            if (next > SIZE_MAX / 2u) {
                b->failed = 1;
                return;
            }
            next *= 2u;
        }
        unsigned char *grown = (unsigned char *)realloc(b->data, next);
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

static void pdf_begin(PdfBuilder *b) {
    pdf_append(b, "%PDF-1.4\n", 9u);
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

static void add_catalog_pages(PdfBuilder *b) {
    pdf_plain_object(b, 1, "<< /Type /Catalog /Pages 2 0 R >>");
    pdf_plain_object(b, 2, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
}

static void add_image_stream(PdfBuilder *b, int number, uint32_t width,
                             uint32_t height, const char *extra_dict,
                             const void *pixels, size_t size) {
    char dict[512];
    (void)snprintf(dict, sizeof(dict),
                   "/Type /XObject /Subtype /Image /Width %u /Height %u "
                   "/ColorSpace /DeviceRGB /BitsPerComponent 8 %s",
                   width, height, extra_dict != NULL ? extra_dict : "");
    pdf_stream_object(b, number, dict, pixels, size);
}

static void fill_bytes(unsigned char *bytes, size_t size, unsigned value) {
    size_t i;
    for (i = 0u; i < size; ++i) {
        bytes[i] = (unsigned char)((value + (unsigned)(i * 37u)) & 0xffu);
    }
}

static size_t collect_image_ops(const QwPdfDisplayList *list,
                                uint32_t *indices, size_t capacity) {
    size_t i;
    size_t count = 0u;
    for (i = 0u; i < list->op_count; ++i) {
        if (list->ops[i].kind != QW_PDF_RENDER_OP_IMAGE) continue;
        if (indices != NULL && count < capacity) {
            indices[count] = list->ops[i].data.image.image_index;
        }
        ++count;
    }
    return count;
}

static void test_page_xobject_reuses_one_entry(void) {
    PdfBuilder doc_builder = {0};
    PdfBuilder content = {0};
    unsigned char pixels[64u * 64u * 3u];
    QwPdfViewDoc *doc;
    QwPdfDisplayList list;
    uint32_t indices[100];
    size_t draws;
    int i;

    fill_bytes(pixels, sizeof(pixels), 11u);
    for (i = 0; i < 100; ++i) {
        pdf_append(&content, "/Im0 Do\n", 8u);
    }
    pdf_begin(&doc_builder);
    add_catalog_pages(&doc_builder);
    pdf_plain_object(&doc_builder, 3,
                     "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 64 64] "
                     "/Resources << /XObject << /Im0 5 0 R >> >> "
                     "/Contents 4 0 R >>");
    pdf_stream_object(&doc_builder, 4, "", content.data, content.size);
    add_image_stream(&doc_builder, 5, 64u, 64u, "", pixels, sizeof(pixels));
    pdf_finish(&doc_builder);
    doc = open_pdf(&doc_builder);
    CHECK(doc != NULL, "repeated image document opens");
    memset(&list, 0, sizeof(list));
    if (doc != NULL &&
        qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK) {
        draws = collect_image_ops(&list, indices, 100u);
        CHECK(draws == 100u, "100 image draws preserved");
        CHECK(list.image_count == 1u,
              "100 draws of one page image hold one image entry");
        CHECK(list.images[0].size == sizeof(pixels),
              "shared entry retains one image payload");
        CHECK(list.images[0].width == 64u && list.images[0].height == 64u &&
                  list.images[0].bits_per_component == 8 &&
                  list.images[0].color_components == 3 &&
                  list.images[0].mask == NULL && !list.images[0].has_decode &&
                  !list.images[0].flip_x && !list.images[0].flip_y,
              "shared entry retains image interpretation fields");
        for (i = 0; i < 100 && (size_t)i < draws; ++i) {
            CHECK(indices[i] == 0u, "every draw references shared entry");
        }
        qw_pdf_display_list_free(&list);
    } else {
        CHECK(0, "repeated image page renders");
        qw_pdf_display_list_free(&list);
    }
    if (doc != NULL) qw_pdf_view_close(doc);
    pdf_free(&content);
    pdf_free(&doc_builder);
}

static void test_identity_and_interpretation_are_not_content_keys(void) {
    static const char content_text[] =
        "/Im0 Do\n"
        "q -1 0 0 1 0 0 cm /Im0 Do Q\n"
        "q 1 0 0 -1 0 0 cm /Im0 Do Q\n"
        "/Alias Do\n"
        "/ImB Do\n"
        "/ImDec Do\n"
        "/ImMask Do\n"
        "/ImMask Do\n"
        "/ImMask2 Do\n";
    static const uint32_t expected[] = {0u, 1u, 2u, 0u, 3u, 4u, 5u, 5u, 6u};
    PdfBuilder b = {0};
    unsigned char pixels[16u * 16u * 3u];
    unsigned char mask[8u * 8u];
    QwPdfViewDoc *doc;
    QwPdfDisplayList list;
    uint32_t indices[16];
    size_t draws;
    size_t i;

    fill_bytes(pixels, sizeof(pixels), 23u);
    fill_bytes(mask, sizeof(mask), 7u);
    pdf_begin(&b);
    add_catalog_pages(&b);
    pdf_plain_object(&b, 3,
                     "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] "
                     "/Resources << /XObject << /Im0 5 0 R /Alias 5 0 R "
                     "/ImB 6 0 R /ImDec 7 0 R /ImMask 8 0 R "
                     "/ImMask2 10 0 R >> >> /Contents 4 0 R >>");
    pdf_stream_object(&b, 4, "", content_text, sizeof(content_text) - 1u);
    add_image_stream(&b, 5, 16u, 16u, "", pixels, sizeof(pixels));
    add_image_stream(&b, 6, 16u, 16u, "", pixels, sizeof(pixels));
    add_image_stream(&b, 7, 16u, 16u,
                     "/Decode [1 0 1 0 1 0]", pixels, sizeof(pixels));
    add_image_stream(&b, 8, 16u, 16u, "/SMask 9 0 R", pixels, sizeof(pixels));
    pdf_stream_object(&b, 9,
                      "/Type /XObject /Subtype /Image /Width 8 /Height 8 "
                      "/ColorSpace /DeviceGray /BitsPerComponent 8",
                      mask, sizeof(mask));
    add_image_stream(&b, 10, 16u, 16u, "/SMask 9 0 R", pixels, sizeof(pixels));
    pdf_finish(&b);
    doc = open_pdf(&b);
    CHECK(doc != NULL, "identity/flip/decode/mask document opens");
    memset(&list, 0, sizeof(list));
    if (doc != NULL &&
        qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK) {
        draws = collect_image_ops(&list, indices, 16u);
        CHECK(draws == 9u, "all nine image draws preserved");
        CHECK(list.image_count == 7u,
              "only identical source+flip+interpretation reuse an entry");
        for (i = 0u; i < 9u && i < draws; ++i) {
            CHECK(indices[i] == expected[i], "image reference order is exact");
        }
        if (list.image_count == 7u) {
            const QwPdfRenderImageEntry *entries = list.images;
            CHECK(!entries[0].flip_x && !entries[0].flip_y,
                  "normal orientation entry");
            CHECK(entries[1].flip_x && !entries[1].flip_y,
                  "x-mirrored entry is separate");
            CHECK(!entries[2].flip_x && entries[2].flip_y,
                  "y-mirrored entry is separate");
            CHECK(entries[0].data != entries[3].data &&
                      entries[3].size == entries[0].size &&
                      memcmp(entries[3].data, entries[0].data,
                             entries[0].size) == 0,
                  "same-pixel distinct object owns a separate payload");
            CHECK(!entries[0].has_decode && entries[4].has_decode &&
                      entries[4].decode[0] == 1.0 &&
                      entries[4].decode[1] == 0.0,
                  "/Decode produces a separate interpreted entry");
            CHECK(entries[5].mask != NULL && entries[5].mask_size == 64u &&
                      entries[5].mask_width == 8u &&
                      entries[5].mask_height == 8u &&
                      memcmp(entries[5].mask, mask, sizeof(mask)) == 0,
                  "masked image retains its owned soft mask");
            CHECK(entries[6].mask != NULL &&
                      entries[6].mask != entries[5].mask &&
                      entries[6].data != entries[5].data &&
                      memcmp(entries[6].mask, entries[5].mask, 64u) == 0,
                  "distinct masked object does not alias another mask");
            CHECK(entries[0].media_type != NULL &&
                      strcmp(entries[0].media_type,
                             "application/octet-stream") == 0,
                  "shared entry retains its media type");
        }
        qw_pdf_display_list_free(&list);
    } else {
        CHECK(0, "identity/flip/decode/mask page renders");
        qw_pdf_display_list_free(&list);
    }
    if (doc != NULL) qw_pdf_view_close(doc);
    pdf_free(&b);
}

static void test_form_shadowing_uses_object_identity(void) {
    static const char page_content[] = "/Im0 Do\n/F1 Do\n/F1 Do\n/F2 Do\n";
    static const char f1_content[] = "/Im0 Do\n/Im0 Do\n";
    static const char f2_content[] = "/Im0 Do\n";
    static const char f1_dict[] =
        "/Type /XObject /Subtype /Form /BBox [0 0 3 2] "
        "/Resources << /XObject << /Im0 7 0 R >> >>";
    static const char f2_dict[] =
        "/Type /XObject /Subtype /Form /BBox [0 0 3 2] "
        "/Resources << /XObject << /Im0 10 0 R >> >>";
    static const uint32_t expected[] = {0u, 1u, 1u, 1u, 1u, 2u};
    PdfBuilder b = {0};
    unsigned char a[18];
    unsigned char same_pixels[18];
    QwPdfViewDoc *doc;
    QwPdfDisplayList list;
    uint32_t indices[8];
    size_t draws;
    size_t i;

    memset(a, 0x11, sizeof(a));
    memset(same_pixels, 0x22, sizeof(same_pixels));
    pdf_begin(&b);
    add_catalog_pages(&b);
    pdf_plain_object(&b, 3,
                     "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 20 20] "
                     "/Resources << /XObject << /Im0 5 0 R /F1 6 0 R "
                     "/F2 9 0 R >> >> /Contents 4 0 R >>");
    pdf_stream_object(&b, 4, "", page_content, sizeof(page_content) - 1u);
    add_image_stream(&b, 5, 3u, 2u, "", a, sizeof(a));
    pdf_stream_object(&b, 6, f1_dict, f1_content, sizeof(f1_content) - 1u);
    add_image_stream(&b, 7, 3u, 2u, "", same_pixels, sizeof(same_pixels));
    pdf_stream_object(&b, 9, f2_dict, f2_content, sizeof(f2_content) - 1u);
    add_image_stream(&b, 10, 3u, 2u, "", same_pixels, sizeof(same_pixels));
    pdf_finish(&b);
    doc = open_pdf(&b);
    CHECK(doc != NULL, "form shadowing document opens");
    memset(&list, 0, sizeof(list));
    if (doc != NULL &&
        qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK) {
        draws = collect_image_ops(&list, indices, 8u);
        CHECK(draws == 6u, "page and form image draws preserved");
        CHECK(list.image_count == 3u,
              "repeated form lookup shares only its own object");
        for (i = 0u; i < 6u && i < draws; ++i) {
            CHECK(indices[i] == expected[i],
                  "shadowed form image reference order is exact");
        }
        if (list.image_count == 3u) {
            CHECK(list.images[0].data[0] == 0x11 &&
                      list.images[1].data[0] == 0x22 &&
                      list.images[2].data[0] == 0x22,
                  "page and shadowed form payloads remain distinct");
            CHECK(list.images[1].data != list.images[2].data,
                  "shadowing objects with equal pixels do not alias");
        }
        qw_pdf_display_list_free(&list);
    } else {
        CHECK(0, "form shadowing page renders");
        qw_pdf_display_list_free(&list);
    }
    if (doc != NULL) qw_pdf_view_close(doc);
    pdf_free(&b);
}

static void build_one_image_pdf(PdfBuilder *b, const unsigned char *pixels) {
    pdf_begin(b);
    add_catalog_pages(b);
    pdf_plain_object(b, 3,
                     "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 4 4] "
                     "/Resources << /XObject << /Im0 5 0 R >> >> "
                     "/Contents 4 0 R >>");
    pdf_stream_object(b, 4, "", "/Im0 Do\n", 8u);
    add_image_stream(b, 5, 4u, 4u, "", pixels, 4u * 4u * 3u);
    pdf_finish(b);
}

static void test_edited_snapshots_do_not_share(void) {
    PdfBuilder first_builder = {0};
    PdfBuilder second_builder = {0};
    unsigned char first_pixels[4u * 4u * 3u];
    unsigned char second_pixels[4u * 4u * 3u];
    unsigned char saved[sizeof(first_pixels)];
    QwPdfViewDoc *first_doc;
    QwPdfViewDoc *second_doc;
    QwPdfDisplayList first;
    QwPdfDisplayList second;
    size_t i;

    fill_bytes(first_pixels, sizeof(first_pixels), 41u);
    fill_bytes(second_pixels, sizeof(second_pixels), 97u);
    build_one_image_pdf(&first_builder, first_pixels);
    build_one_image_pdf(&second_builder, second_pixels);
    first_doc = open_pdf(&first_builder);
    second_doc = open_pdf(&second_builder);
    CHECK(first_doc != NULL && second_doc != NULL,
          "original and edited snapshots open");
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    if (first_doc != NULL && second_doc != NULL &&
        qw_pdf_render_page(first_doc, 0u, &first) == QW_STATUS_OK) {
        CHECK(first.image_count == 1u, "original snapshot has one image");
        if (first.image_count == 1u) {
            memcpy(saved, first.images[0].data, sizeof(saved));
        }
        CHECK(qw_pdf_render_page(second_doc, 0u, &second) == QW_STATUS_OK,
              "edited snapshot renders");
        CHECK(second.image_count == 1u &&
                  first.image_count == 1u &&
                  first.images[0].data != second.images[0].data &&
                  memcmp(first.images[0].data, second.images[0].data,
                         sizeof(saved)) != 0,
              "edited same-object-number snapshot gets separate payload");
        if (second.image_count == 1u) {
            int unchanged = 1;
            for (i = 0u; i < sizeof(saved); ++i) {
                if (first.images[0].data[i] != saved[i]) unchanged = 0;
            }
            CHECK(unchanged, "old snapshot stays unchanged after edit");
        }
    } else {
        CHECK(0, "original and edited snapshots render");
    }
    qw_pdf_display_list_free(&first);
    qw_pdf_display_list_free(&second);
    if (first_doc != NULL) qw_pdf_view_close(first_doc);
    if (second_doc != NULL) qw_pdf_view_close(second_doc);
    pdf_free(&first_builder);
    pdf_free(&second_builder);
}

static void test_cancelled_render_has_no_list_resources(void) {
    PdfBuilder b = {0};
    unsigned char pixels[4u * 4u * 3u];
    QwPdfViewDoc *doc;
    QwPdfDisplayList list;
    QwPdfViewOpId op = QW_PDF_VIEW_OP_NONE;
    QwStatus status;

    fill_bytes(pixels, sizeof(pixels), 55u);
    build_one_image_pdf(&b, pixels);
    doc = open_pdf(&b);
    CHECK(doc != NULL, "cancel probe document opens");
    memset(&list, 0, sizeof(list));
    if (doc != NULL) {
        CHECK(qw_pdf_view_op_open(&op) == QW_STATUS_OK,
              "render operation opens");
        CHECK(qw_pdf_view_op_cancel(op) == QW_STATUS_OK,
              "render operation is cancelled before entry");
        status = qw_pdf_render_page_op(doc, 0u, op, &list);
        CHECK(status == QW_STATUS_ERR_CANCELLED,
              "pre-cancelled render reports cancellation");
        CHECK(list.images == NULL && list.image_count == 0u &&
                  list.ops == NULL && list.op_count == 0u,
              "cancelled render exposes no display-list resources");
        CHECK(qw_pdf_view_op_release(op) == QW_STATUS_OK,
              "render operation releases");
        qw_pdf_display_list_free(&list);
        qw_pdf_view_close(doc);
    }
    pdf_free(&b);
}

int main(void) {
    test_page_xobject_reuses_one_entry();
    test_identity_and_interpretation_are_not_content_keys();
    test_form_shadowing_uses_object_identity();
    test_edited_snapshots_do_not_share();
    test_cancelled_render_has_no_list_resources();
    if (failures != 0) {
        fprintf(stderr, "pdf_render_image_reuse_test: %d failure(s)\n",
                failures);
        return 1;
    }
    printf("pdf_render_image_reuse_test: %d checks passed\n", checks);
    return 0;
}
