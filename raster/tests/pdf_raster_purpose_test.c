/*
 * Screen/print purpose API regression: view snapshots, display-list
 * diagnostics and raster diagnostics. Pixel-region expectations live in
 * tests/data/purpose/matrix.json and are checked by
 * pdf_raster_purpose_matrix.py.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_render/pdf_render.h"
#include "quirewise/pdf_view/pdf_view.h"

static int failures;

#define CHECK(cond, label)                                                     \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "pdf_raster_purpose_test: %s\n", label);           \
            ++failures;                                                        \
        }                                                                      \
    } while (0)

static char *fixture_path(const char *env_name, const char *name) {
    static char buffer[1024];
    const char *dir = getenv(env_name);
    if (dir == NULL) {
        return NULL;
    }
    snprintf(buffer, sizeof(buffer), "%s/%s", dir, name);
    return buffer;
}

static QwPdfViewDoc *open_fixture(const char *env_name, const char *name) {
    QwPdfViewDoc *doc = NULL;
    char *path = fixture_path(env_name, name);
    if (path == NULL) {
        return NULL;
    }
    if (qw_pdf_view_open_file(path, NULL, &doc, NULL) != QW_STATUS_OK) {
        return NULL;
    }
    return doc;
}

static void test_view_annotations(void) {
    QwPdfViewDoc *doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR",
                                     "purpose-annotations.pdf");
    QwPdfViewPageAnnotationInfo info;
    QwPdfViewPageAnnotations legacy;
    static const uint32_t expected_flags[4] = {0u, 36u, 6u, 4u};
    static const int expected_view[4] = {1, 0, 0, 1};
    static const int expected_print[4] = {0, 1, 0, 1};
    static const int expected_hidden[4] = {0, 0, 1, 0};
    static const int expected_printable[4] = {0, 1, 1, 1};
    static const int expected_no_view[4] = {0, 1, 0, 0};
    size_t i;

    CHECK(doc != NULL, "purpose annotations fixture opens");
    if (doc == NULL) return;
    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_annotations_for_purpose(
              doc, 0u, QW_PDF_PURPOSE_VIEW, &info) == QW_STATUS_OK,
          "purpose annotation snapshot (view)");
    CHECK(info.count == 4u, "four annotation dictionaries");
    CHECK(info.missing_appearance == 0u, "view has no missing appearances");
    CHECK(info.missing_widget_appearance == 0u, "view has no missing widgets");
    CHECK(info.needs_appearances == 0, "fixture has no NeedAppearances");
    if (info.count == 4u) {
        for (i = 0u; i < info.count; ++i) {
            const QwPdfViewAnnotationInfo *item = &info.items[i];
            CHECK(item->subtype != NULL &&
                      strcmp(item->subtype, "Square") == 0,
                  "annotation subtype is Square");
            CHECK(item->flags == expected_flags[i], "raw /F flag value");
            CHECK(item->hidden == expected_hidden[i], "Hidden flag parse");
            CHECK(item->printable == expected_printable[i], "Print flag parse");
            CHECK(item->no_view == expected_no_view[i], "NoView flag parse");
            CHECK(item->paint == expected_view[i], "view paint decision");
            CHECK(item->oc_visible == 1, "no /OC means visible");
            CHECK(item->has_appearance == 1, "appearance is present");
            CHECK(item->missing_appearance == 0, "appearance is usable");
            CHECK(item->annotation_index == i, "raw /Annots index preserved");
        }
    }
    qw_pdf_view_page_annotation_info_free(&info);
    CHECK(info.items == NULL && info.count == 0u, "purpose snapshot free clears");

    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_annotations_for_purpose(
              doc, 0u, QW_PDF_PURPOSE_PRINT, &info) == QW_STATUS_OK,
          "purpose annotation snapshot (print)");
    CHECK(info.count == 4u, "print sees four annotation dictionaries");
    if (info.count == 4u) {
        for (i = 0u; i < info.count; ++i) {
            CHECK(info.items[i].paint == expected_print[i],
                  "print paint decision");
        }
    }
    qw_pdf_view_page_annotation_info_free(&info);

    memset(&legacy, 0, sizeof(legacy));
    CHECK(qw_pdf_view_page_annotations(doc, 0u, &legacy) == QW_STATUS_OK,
          "legacy annotation snapshot");
    CHECK(legacy.count == 4u, "legacy snapshot keeps all annotations");
    if (legacy.count == 4u) {
        for (i = 0u; i < legacy.count; ++i) {
            CHECK(legacy.items[i].visible == 1,
                  "legacy visible ignores /F as before");
        }
    }
    qw_pdf_view_page_annotations_free(&legacy);

    memset(&info, 0, sizeof(info));
    CHECK(qw_pdf_view_page_annotations_for_purpose(
              doc, 0u, (QwPdfPurpose)7, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "invalid purpose is rejected");
    qw_pdf_view_close(doc);
}

static void test_view_forms(void) {
    QwPdfViewDoc *doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR",
                                     "purpose-forms.pdf");
    QwPdfViewPageAnnotationInfo info;
    QwPdfPurpose purposes[2] = {QW_PDF_PURPOSE_VIEW, QW_PDF_PURPOSE_PRINT};
    size_t p;

    CHECK(doc != NULL, "purpose forms fixture opens");
    if (doc == NULL) return;
    for (p = 0u; p < 2u; ++p) {
        memset(&info, 0, sizeof(info));
        CHECK(qw_pdf_view_page_annotations_for_purpose(
                  doc, 0u, purposes[p], &info) == QW_STATUS_OK,
              "purpose form snapshot");
        CHECK(info.count == 3u, "three widget dictionaries");
        CHECK(info.missing_appearance == 1u, "one missing appearance");
        CHECK(info.missing_widget_appearance == 1u, "one missing widget");
        CHECK(info.needs_appearances == 1, "NeedAppearances is reported");
        if (info.count == 3u) {
            CHECK(info.items[0].is_widget == 1, "selected item is a widget");
            CHECK(info.items[0].paint == 1, "selected widget paints");
            CHECK(info.items[0].has_appearance == 1,
                  "selected widget has an appearance");
            CHECK(info.items[0].field_type != NULL &&
                      strcmp(info.items[0].field_type, "Btn") == 0,
                  "field type inherited from widget");
            CHECK(info.items[0].appearance_state != NULL &&
                      strcmp(info.items[0].appearance_state, "Yes") == 0,
                  "selected state /AS /Yes is resolved");
            CHECK(info.items[1].appearance_state != NULL &&
                      strcmp(info.items[1].appearance_state, "Off") == 0,
                  "unselected state /AS /Off is resolved");
            CHECK(info.items[2].paint == 1, "missing widget would paint");
            CHECK(info.items[2].has_appearance == 0,
                  "missing widget has no appearance");
            CHECK(info.items[2].missing_appearance == 1,
                  "missing widget is diagnosed");
            CHECK(info.items[2].field_type != NULL &&
                      strcmp(info.items[2].field_type, "Tx") == 0,
                  "missing widget field type");
        }
        qw_pdf_view_page_annotation_info_free(&info);
    }
    qw_pdf_view_close(doc);
}

static void test_view_ocg(void) {
    QwPdfViewDoc *doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR",
                                     "purpose-ocg.pdf");
    QwPdfViewScope *scope = NULL;
    QwPdfViewPageForms forms;
    QwPdfViewPageImages images;
    size_t i;

    CHECK(doc != NULL, "purpose ocg fixture opens");
    if (doc == NULL) return;
    CHECK(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK,
          "page scope opens");
    if (scope != NULL) {
        int visible = -1;
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC1", QW_PDF_PURPOSE_VIEW, &visible) ==
                  QW_STATUS_OK && visible == 1,
              "MC1 visible for view");
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC1", QW_PDF_PURPOSE_PRINT, &visible) ==
                  QW_STATUS_OK && visible == 0,
              "MC1 hidden for print");
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC2", QW_PDF_PURPOSE_VIEW, &visible) ==
                  QW_STATUS_OK && visible == 0,
              "MC2 hidden for view");
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC2", QW_PDF_PURPOSE_PRINT, &visible) ==
                  QW_STATUS_OK && visible == 1,
              "MC2 visible for print");
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC3", QW_PDF_PURPOSE_PRINT, &visible) ==
                  QW_STATUS_OK && visible == 0,
              "MC3 hidden for print");
        CHECK(qw_pdf_view_oc_visible_in_scope_for_purpose(
                  doc, scope, "MC3", (QwPdfPurpose)9, &visible) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "invalid purpose rejected by scope helper");
    }

    memset(&forms, 0, sizeof(forms));
    CHECK(qw_pdf_view_page_forms_for_purpose(
              doc, 0u, QW_PDF_PURPOSE_PRINT, &forms) == QW_STATUS_OK,
          "purpose form snapshot");
    CHECK(forms.count == 2u, "two forms");
    if (forms.count == 2u) {
        for (i = 0u; i < forms.count; ++i) {
            const QwPdfViewForm *form = &forms.items[i];
            if (form->name != NULL && strcmp(form->name, "FmView") == 0) {
                CHECK(form->visible == 0, "screen form hidden in print");
            } else if (form->name != NULL &&
                       strcmp(form->name, "FmPrint") == 0) {
                CHECK(form->visible == 1, "print form visible in print");
            } else {
                CHECK(0, "unexpected form name");
            }
        }
    }
    qw_pdf_view_page_forms_free(&forms);

    memset(&images, 0, sizeof(images));
    CHECK(qw_pdf_view_page_images_for_purpose(
              doc, 0u, QW_PDF_PURPOSE_PRINT, &images) == QW_STATUS_OK,
          "purpose image snapshot");
    CHECK(images.count == 2u, "two images");
    if (images.count == 2u) {
        for (i = 0u; i < images.count; ++i) {
            const QwPdfViewImage *image = &images.items[i];
            if (image->name != NULL && strcmp(image->name, "ImView") == 0) {
                CHECK(image->visible == 0, "screen image hidden in print");
            } else if (image->name != NULL &&
                       strcmp(image->name, "ImPrint") == 0) {
                CHECK(image->visible == 1, "print image visible in print");
            } else {
                CHECK(0, "unexpected image name");
            }
        }
    }
    qw_pdf_view_page_images_free(&images);
    qw_pdf_view_scope_free(scope);
    qw_pdf_view_close(doc);

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-ocg-nested.pdf");
    CHECK(doc != NULL, "nested ocg fixture opens");
    if (doc != NULL) {
        QwPdfViewScope *page_scope = NULL;
        QwPdfViewScope *form_scope = NULL;
        QwPdfViewImage image;

        CHECK(qw_pdf_view_scope_page(doc, 0u, &page_scope) == QW_STATUS_OK,
              "nested page scope opens");
        if (page_scope != NULL) {
            CHECK(qw_pdf_view_scope_form(doc, 0u, page_scope, "FmNested",
                                         &form_scope) == QW_STATUS_OK,
                  "nested form scope opens");
        }
        if (form_scope != NULL) {
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_view_image_in_scope_for_purpose(
                      doc, form_scope, "ImScreen", QW_PDF_PURPOSE_VIEW,
                      &image) == QW_STATUS_OK &&
                      image.visible == 1,
                  "screen image inside form visible for view");
            qw_pdf_view_image_free(&image);
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_view_image_in_scope_for_purpose(
                      doc, form_scope, "ImScreen", QW_PDF_PURPOSE_PRINT,
                      &image) == QW_STATUS_OK &&
                      image.visible == 0,
                  "screen image inside form hidden for print");
            qw_pdf_view_image_free(&image);
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_view_image_in_scope_for_purpose(
                      doc, form_scope, "ImPrint", QW_PDF_PURPOSE_VIEW,
                      &image) == QW_STATUS_OK &&
                      image.visible == 0,
                  "print image inside form hidden for view");
            qw_pdf_view_image_free(&image);
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_view_image_in_scope_for_purpose(
                      doc, form_scope, "ImPrint", QW_PDF_PURPOSE_PRINT,
                      &image) == QW_STATUS_OK &&
                      image.visible == 1,
                  "print image inside form visible for print");
            qw_pdf_view_image_free(&image);
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_view_image_in_scope(doc, form_scope, "ImPrint",
                                             &image) == QW_STATUS_OK &&
                      image.visible == 1,
                  "legacy image lookup inside form keeps default visibility");
            qw_pdf_view_image_free(&image);
            CHECK(qw_pdf_view_image_in_scope_for_purpose(
                      doc, form_scope, "ImPrint", (QwPdfPurpose)4,
                      &image) == QW_STATUS_ERR_INVALID_ARGUMENT,
                  "invalid purpose rejected by image scope helper");
        }
        qw_pdf_view_scope_free(form_scope);
        qw_pdf_view_scope_free(page_scope);
        qw_pdf_view_close(doc);
    }
}

static void test_render_diagnostics(void) {
    QwPdfViewDoc *doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR",
                                     "purpose-annotations.pdf");
    QwPdfDisplayList list;
    QwPdfRenderDiagnostics diagnostics;

    CHECK(doc != NULL, "render annotations fixture opens");
    if (doc != NULL) {
        memset(&list, 0, sizeof(list));
        CHECK(qw_pdf_render_page(doc, 0u, &list) == QW_STATUS_OK,
              "legacy render succeeds");
        {
            size_t legacy_ops = list.op_count;
            qw_pdf_display_list_free(&list);
            memset(&diagnostics, 0, sizeof(diagnostics));
            CHECK(qw_pdf_render_page_for_purpose(
                      doc, 0u, QW_PDF_PURPOSE_VIEW, &list, &diagnostics) ==
                      QW_STATUS_OK,
                  "purpose view render succeeds");
            CHECK((list.flags & QW_PDF_DISPLAY_LIST_FLAG_VIEW_PURPOSE) != 0u,
                  "view display list is marked");
            CHECK(list.op_count < legacy_ops,
                  "view drops NoView/Hidden annotations that legacy painted");
            CHECK(diagnostics.struct_size == sizeof(diagnostics),
                  "render diagnostics struct size");
            CHECK(diagnostics.purpose == QW_PDF_PURPOSE_VIEW,
                  "render diagnostics purpose");
            CHECK(diagnostics.annotations_total == 4u, "four annotations");
            CHECK(diagnostics.annotations_for_purpose == 2u,
                  "two annotations belong to the view");
            CHECK(diagnostics.annotations_painted == 2u,
                  "two annotations painted for the view");
            CHECK(diagnostics.annotations_missing_appearance == 0u,
                  "view render has no missing appearances");
            qw_pdf_display_list_free(&list);
        }
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_render_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_PRINT, &list, &diagnostics) ==
                  QW_STATUS_OK,
              "purpose print render succeeds");
        CHECK((list.flags & QW_PDF_DISPLAY_LIST_FLAG_PRINT_PURPOSE) != 0u,
              "print display list is marked");
        CHECK(diagnostics.annotations_for_purpose == 2u,
              "two annotations belong to print");
        CHECK(diagnostics.annotations_painted == 2u,
              "two annotations painted for print");
        qw_pdf_display_list_free(&list);
        CHECK(qw_pdf_render_page_for_purpose(
                  doc, 0u, (QwPdfPurpose)5, &list, &diagnostics) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "invalid render purpose rejected");
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-forms.pdf");
    CHECK(doc != NULL, "render forms fixture opens");
    if (doc != NULL) {
        memset(&list, 0, sizeof(list));
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_render_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_PRINT, &list, &diagnostics) ==
                  QW_STATUS_OK,
              "purpose print render of forms succeeds");
        CHECK(diagnostics.annotations_total == 3u, "three widgets");
        CHECK(diagnostics.annotations_for_purpose == 3u,
              "all widget annotations belong to print");
        CHECK(diagnostics.annotations_painted == 2u,
              "two widgets have appearances");
        CHECK(diagnostics.annotations_missing_appearance == 1u,
              "one widget lacks an appearance");
        CHECK(diagnostics.widgets_missing_appearance == 1u,
              "missing widget count");
        CHECK(diagnostics.needs_appearances == 1, "NeedAppearances flagged");
        qw_pdf_display_list_free(&list);
        qw_pdf_view_close(doc);
    }
}

static int same_image(const QwPdfRasterImage *a, const QwPdfRasterImage *b) {
    return a->width == b->width && a->height == b->height &&
           a->bytes == b->bytes &&
           (a->bytes == 0u || memcmp(a->pixels, b->pixels, a->bytes) == 0);
}

static unsigned sample_rgb(const QwPdfRasterImage *image, int x, int y) {
    size_t offset = ((size_t)y * (size_t)image->width + (size_t)x) * 4u;
    return ((unsigned)image->pixels[offset] << 16) |
           ((unsigned)image->pixels[offset + 1u] << 8) |
           (unsigned)image->pixels[offset + 2u];
}

/*
 * The historical entry points keep their pre-purpose behaviour: annotations
 * are painted without consulting /F, and optional content only follows the
 * default configuration's /ON and /OFF arrays (no /AS or /Usage evaluation).
 * The explicit VIEW purpose is the spec-aware screen mode. This fixture has
 * /Usage effects, so its legacy and VIEW pixels intentionally differ.
 */
static void test_legacy_defaults(void) {
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    static const unsigned legacy_ocg[7] = {
        0xff0000u, 0x00ff00u, 0xffffffu, 0x0000ffu,
        0xffff00u, 0x0000ffu, 0xff0000u};
    static const int legacy_ocg_x[7] = {50, 150, 250, 50, 150, 230, 275};
    static const int legacy_ocg_y[7] = {50, 50, 50, 150, 150, 150, 150};
    static const unsigned legacy_annot[4] = {
        0xff0000u, 0x00ff00u, 0x0000ffu, 0xcc00ccu};
    size_t i;

    qw_pdf_raster_options_init(&options);
    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-ocg.pdf");
    CHECK(doc != NULL, "legacy ocg fixture opens");
    if (doc != NULL) {
        QwPdfViewScope *scope = NULL;
        int visible = -1;
        CHECK(qw_pdf_view_scope_page(doc, 0u, &scope) == QW_STATUS_OK,
              "legacy page scope opens");
        if (scope != NULL) {
            CHECK(qw_pdf_view_oc_visible_in_scope(doc, scope, "MC1",
                                                  &visible) == QW_STATUS_OK &&
                      visible == 1,
                  "legacy scope ignores /Usage for MC1");
            CHECK(qw_pdf_view_oc_visible_in_scope(doc, scope, "MC2",
                                                  &visible) == QW_STATUS_OK &&
                      visible == 1,
                  "legacy scope ignores /Usage for MC2");
            qw_pdf_view_scope_free(scope);
        }
        {
            QwPdfViewPageForms forms;
            QwPdfViewPageImages images;
            memset(&forms, 0, sizeof(forms));
            memset(&images, 0, sizeof(images));
            CHECK(qw_pdf_view_page_forms(doc, 0u, &forms) == QW_STATUS_OK &&
                      forms.count == 2u,
                  "legacy form snapshot has both forms");
            CHECK(forms.count == 2u && forms.items[0].visible == 1 &&
                      forms.items[1].visible == 1,
                  "legacy form visibility ignores /Usage");
            qw_pdf_view_page_forms_free(&forms);
            CHECK(qw_pdf_view_page_images(doc, 0u, &images) == QW_STATUS_OK &&
                      images.count == 2u,
                  "legacy image snapshot has both images");
            CHECK(images.count == 2u && images.items[0].visible == 1 &&
                      images.items[1].visible == 1,
                  "legacy image visibility ignores /Usage");
            qw_pdf_view_page_images_free(&images);
        }
        memset(&image, 0, sizeof(image));
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              "legacy raster of purpose-ocg");
        if (image.pixels != NULL && image.width == 300 &&
            image.height == 200) {
            for (i = 0u; i < 7u; ++i) {
                CHECK(sample_rgb(&image, legacy_ocg_x[i], legacy_ocg_y[i]) ==
                          legacy_ocg[i],
                      "legacy OCG pixel keeps default /ON /OFF state");
            }
        } else {
            CHECK(0, "legacy OCG raster geometry");
        }
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-annotations.pdf");
    CHECK(doc != NULL, "legacy annotations fixture opens");
    if (doc != NULL) {
        memset(&image, 0, sizeof(image));
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              "legacy raster of purpose-annotations");
        if (image.pixels != NULL && image.width == 300 &&
            image.height == 200) {
            for (i = 0u; i < 4u; ++i) {
                CHECK(sample_rgb(&image, 50 + (int)i * 70, 155) ==
                          legacy_annot[i],
                      "legacy annotation paints regardless of /F");
            }
        } else {
            CHECK(0, "legacy annotation raster geometry");
        }
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-ocg-nested.pdf");
    CHECK(doc != NULL, "legacy nested ocg fixture opens");
    if (doc != NULL) {
        static const int nested_x[2] = {40, 85};
        static const unsigned nested_rgb[2] = {0x0000ffu, 0xff0000u};
        memset(&image, 0, sizeof(image));
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &image) == QW_STATUS_OK,
              "legacy raster of purpose-ocg-nested");
        if (image.pixels != NULL && image.width == 300 &&
            image.height == 200) {
            for (i = 0u; i < 2u; ++i) {
                CHECK(sample_rgb(&image, nested_x[i], 150) == nested_rgb[i],
                      "legacy image in form keeps default /ON state");
            }
        } else {
            CHECK(0, "legacy nested image raster geometry");
        }
        qw_pdf_raster_image_free(&image);
        qw_pdf_view_close(doc);
    }
}

static void test_raster_diagnostics(void) {
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwPdfRasterImage legacy;
    QwPdfRasterImage view;
    QwPdfRasterImage print;
    QwPdfRasterDiagnostics diagnostics;

    qw_pdf_raster_options_init(&options);

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR", "purpose-forms.pdf");
    CHECK(doc != NULL, "raster forms fixture opens");
    if (doc != NULL) {
        memset(&legacy, 0, sizeof(legacy));
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_raster_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_VIEW, &options, &legacy,
                  &diagnostics) == QW_STATUS_OK,
              "purpose raster of forms succeeds");
        CHECK(diagnostics.struct_size == sizeof(diagnostics),
              "raster diagnostics struct size");
        CHECK(diagnostics.flags ==
                  (QW_PDF_RASTER_DIAG_FLAG_PURPOSE_APPLIED |
                   QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE |
                   QW_PDF_RASTER_DIAG_FLAG_NEEDS_APPEARANCES),
              "raster flags mark incomplete purpose render");
        CHECK(diagnostics.annotations_missing_appearance == 1u,
              "raster reports the missing annotation");
        CHECK(diagnostics.widgets_missing_appearance == 1u,
              "raster reports the missing widget");
        CHECK(diagnostics.needs_appearances == 1,
              "raster reports NeedAppearances");
        qw_pdf_raster_image_free(&legacy);
        {
            QwPdfRasterOptions limited = options;
            QwPdfRasterImage clipped;
            memset(&clipped, 0, sizeof(clipped));
            memset(&diagnostics, 0, sizeof(diagnostics));
            limited.max_pixels = 1024u;
            limited.allow_truncated = 0;
            CHECK(qw_pdf_raster_page_for_purpose(
                      doc, 0u, QW_PDF_PURPOSE_PRINT, &limited, &clipped,
                      &diagnostics) == QW_STATUS_ERR_RESOURCE_LIMIT,
                  "purpose render rejects an over-budget page");
            CHECK(clipped.pixels == NULL, "budget error allocates no pixels");
            CHECK(diagnostics.purpose == QW_PDF_PURPOSE_PRINT,
                  "budget error still reports the requested purpose");
            memset(&clipped, 0, sizeof(clipped));
            memset(&diagnostics, 0, sizeof(diagnostics));
            limited.allow_truncated = 1;
            CHECK(qw_pdf_raster_page_for_purpose(
                      doc, 0u, QW_PDF_PURPOSE_PRINT, &limited, &clipped,
                      &diagnostics) == QW_STATUS_OK,
                  "purpose render allows truncation when requested");
            CHECK(clipped.truncated == 1 && clipped.width == 300 &&
                      clipped.height == 3,
                  "purpose render clips rows and reports truncated");
            CHECK(diagnostics.annotations_missing_appearance == 1u &&
                      diagnostics.widgets_missing_appearance == 1u &&
                      (diagnostics.flags &
                       QW_PDF_RASTER_DIAG_FLAG_INCOMPLETE) != 0u,
                  "same truncated print call still reports missing appearance");
            qw_pdf_raster_image_free(&clipped);
            /*
             * Composition with a region request: one print call carries the
             * purpose, viewport, pixel budget/truncation and missing-appearance
             * diagnostics. U04's viewport/UserUnit mapping must keep passing
             * these options through the same purpose path.
             */
            memset(&clipped, 0, sizeof(clipped));
            memset(&diagnostics, 0, sizeof(diagnostics));
            memset(&limited, 0, sizeof(limited));
            qw_pdf_raster_options_init(&limited);
            limited.has_viewport = 1;
            limited.viewport_x0 = 0.0;
            limited.viewport_y0 = 40.0;
            limited.viewport_x1 = 300.0;
            limited.viewport_y1 = 120.0;
            limited.max_pixels = 9000u;
            limited.allow_truncated = 1;
            CHECK(qw_pdf_raster_page_for_purpose(
                      doc, 0u, QW_PDF_PURPOSE_PRINT, &limited, &clipped,
                      &diagnostics) == QW_STATUS_OK,
                  "purpose + viewport + truncation succeeds");
            CHECK(clipped.width == 300 && clipped.height == 30 &&
                      clipped.truncated == 1,
                  "viewport sized the page and the budget clipped rows");
            CHECK(diagnostics.purpose == QW_PDF_PURPOSE_PRINT &&
                      (diagnostics.flags &
                       QW_PDF_RASTER_DIAG_FLAG_PURPOSE_APPLIED) != 0u &&
                      diagnostics.annotations_missing_appearance == 1u,
                  "purpose, viewport and missing appearance share one call");
            qw_pdf_raster_image_free(&clipped);
        }
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_raster_page_for_purpose(
                  doc, 0u, (QwPdfPurpose)12, &options, &legacy,
                  &diagnostics) == QW_STATUS_ERR_INVALID_ARGUMENT,
              "invalid raster purpose rejected");
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("QW_PDF_PURPOSE_DATA_DIR",
                       "purpose-transparency-font.pdf");
    CHECK(doc != NULL, "transparency/font fixture opens");
    if (doc != NULL) {
        memset(&legacy, 0, sizeof(legacy));
        memset(&view, 0, sizeof(view));
        memset(&print, 0, sizeof(print));
        memset(&diagnostics, 0, sizeof(diagnostics));
        CHECK(qw_pdf_raster_page(doc, 0u, &options, &legacy) == QW_STATUS_OK,
              "legacy transparency/font render");
        CHECK(qw_pdf_raster_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_VIEW, &options, &view,
                  &diagnostics) == QW_STATUS_OK,
              "view transparency/font render");
        CHECK(diagnostics.flags == QW_PDF_RASTER_DIAG_FLAG_PURPOSE_APPLIED,
              "view transparency render is complete");
        CHECK(same_image(&legacy, &view),
              "legacy and explicit view pixels match for printable content");
        CHECK(qw_pdf_raster_page_for_purpose(
                  doc, 0u, QW_PDF_PURPOSE_PRINT, &options, &print,
                  &diagnostics) == QW_STATUS_OK,
              "print transparency/font render");
        CHECK(same_image(&legacy, &print),
              "print keeps transparency and embedded font pixels");
        qw_pdf_raster_image_free(&legacy);
        qw_pdf_raster_image_free(&view);
        qw_pdf_raster_image_free(&print);
        qw_pdf_view_close(doc);
    }

    /* Existing fixtures without /F or /OC usage must stay pixel-identical. */
    {
        static const char *names[2] = {"annot-appearance.pdf",
                                       "ocg-hidden.pdf"};
        size_t n;
        for (n = 0u; n < 2u; ++n) {
            doc = open_fixture("QW_PDF_RASTER_DATA_DIR", names[n]);
            CHECK(doc != NULL, "default-behaviour fixture opens");
            if (doc == NULL) continue;
            memset(&legacy, 0, sizeof(legacy));
            memset(&view, 0, sizeof(view));
            memset(&diagnostics, 0, sizeof(diagnostics));
            CHECK(qw_pdf_raster_page(doc, 0u, &options, &legacy) ==
                      QW_STATUS_OK,
                  "legacy default render");
            CHECK(qw_pdf_raster_page_for_purpose(
                      doc, 0u, QW_PDF_PURPOSE_VIEW, &options, &view,
                      &diagnostics) == QW_STATUS_OK,
                  "explicit view render");
            CHECK(same_image(&legacy, &view),
                  "explicit view keeps the default screen pixels");
            qw_pdf_raster_image_free(&legacy);
            qw_pdf_raster_image_free(&view);
            qw_pdf_view_close(doc);
        }
    }
}

int main(void) {
    test_view_annotations();
    test_view_forms();
    test_view_ocg();
    test_render_diagnostics();
    test_raster_diagnostics();
    test_legacy_defaults();
    if (failures != 0) {
        fprintf(stderr, "pdf_raster_purpose_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("pdf_raster_purpose_test: ok\n");
    return 0;
}
