/*
 * /SMask ownership regression for the PDF view image snapshots.
 *
 * The page-image list and the single-image scope API both own the decoded
 * /SMask copy. Releasing either entry must free the mask, a failed extraction
 * must not leak a copy that was already attached, and a second free is a
 * no-op. The error fixture is the same 16x8 image with /Width changed from 16
 * to 99: the decoded RGB payload is 16*8*3 samples while the declared size
 * needs 99*8*3, so the stream is rejected after its /SMask was attached.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view.h"

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_image_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

int main(void) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwPdfViewPageImages images;
    QwPdfViewScope *scope = NULL;
    QwPdfViewImage image;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    snprintf(path, sizeof(path), "%s/image-smask.pdf", data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "smask fixture opens");
    if (doc == NULL) return 1;
    memset(&images, 0, sizeof(images));
    images.struct_size = sizeof(images);
    check(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK,
          "smask page images enumerate");
    check(images.count == 1u, "smask page has one image");
    if (images.count == 1u) {
        const QwPdfViewImage *entry = &images.items[0];
        check(entry->mask != NULL, "smask copy is attached");
        check(entry->mask_size == 128u,
              "smask copy has one byte per mask pixel");
        check(entry->mask_width == 16u && entry->mask_height == 8u,
              "smask dimensions are retained");
    }
    qw_pdf_view_page_images_free(&images);
    qw_pdf_view_page_images_free(&images);

    memset(&image, 0, sizeof(image));
    check(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK,
          "smask page scope opens");
    if (scope != NULL) {
        check(qw_pdf_view_image_in_scope(doc, scope, "Im0", &image) ==
                  QW_STATUS_OK,
              "in-scope smask image extracts");
        check(image.mask != NULL && image.mask_size == 128u,
              "in-scope smask copy is attached");
        qw_pdf_view_image_free(&image);
        qw_pdf_view_image_free(&image);
        check(image.mask == NULL && image.data == NULL,
              "image free clears the entry");
        qw_pdf_view_scope_free(scope);
    }
    qw_pdf_view_close(doc);

    doc = NULL;
    snprintf(path, sizeof(path), "%s/image-smask-size-mismatch.pdf",
             data_dir());
    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "smask size-mismatch fixture opens");
    if (doc != NULL) {
        memset(&images, 0, sizeof(images));
        images.struct_size = sizeof(images);
        check(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK,
              "smask size-mismatch page images returns");
        check(images.count == 0u,
              "smask image whose samples overflow the payload is skipped");
        qw_pdf_view_page_images_free(&images);

        scope = NULL;
        memset(&image, 0, sizeof(image));
        check(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK,
              "smask size-mismatch page scope opens");
        if (scope != NULL) {
            check(qw_pdf_view_image_in_scope(doc, scope, "Im0", &image) ==
                      QW_STATUS_ERR_UNSUPPORTED,
                  "smask size-mismatch in-scope image is rejected");
            qw_pdf_view_image_free(&image);
            qw_pdf_view_scope_free(scope);
        }
        qw_pdf_view_close(doc);
    }
    if (failures != 0) {
        fprintf(stderr, "pdf_view_image_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_view_image_test: all checks passed");
    return 0;
}
