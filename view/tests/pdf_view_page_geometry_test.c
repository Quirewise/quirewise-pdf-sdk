/*
 * U08: page geometry, viewer preferences and logical page labels.
 *
 * Verifies the contract documented in pdf_view.h on the deterministic fixtures
 * produced by tests/generate_geometry_samples.py:
 *   - raw MediaBox/CropBox stay in unrotated user space and never include
 *     /UserUnit; width/height are the rotated CropBox size with /UserUnit
 *     applied exactly once;
 *   - /Rotate is normalised (450 -> 90, -90 -> 270) and applied clockwise;
 *   - display-space rectangles invert /Rotate and /UserUnit exactly once;
 *   - /PageLabels ranges keep the real 0-based start_page separate from the
 *     logical numbering; no labels means the PDF default decimal numbering;
 *   - /ViewerPreferences values are independent from print permission and
 *     default to zero/false when absent;
 *   - preferences and labels require an unlocked handle.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view.h"

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_page_geometry_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

static int close_enough(double actual, double expected) {
    return fabs(actual - expected) < 1e-9;
}

typedef struct ExpectedPage {
    const char *name;
    double media[4];
    double crop[4];
    int has_crop_box;
    int rotation;      /* normalised /Rotate, clockwise */
    double user_unit;
    double width;      /* display points, UserUnit applied once */
    double height;
    double block[4];   /* a user-space rectangle inside the crop */
    double display[4]; /* the same rectangle in display space */
} ExpectedPage;

static const ExpectedPage kGeometryPages[12] = {
    {"cover-1", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 0, 1.0, 200, 300,
     {30, 40, 90, 120}, {10, 210, 70, 290}},
    {"cover-2", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 90, 1.0, 300, 200,
     {30, 40, 90, 120}, {10, 10, 90, 70}},
    {"roman-i", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 180, 1.0, 200, 300,
     {30, 40, 90, 120}, {130, 10, 190, 90}},
    {"roman-ii", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 270, 1.0, 300, 200,
     {30, 40, 90, 120}, {210, 130, 290, 190}},
    {"upper-iv", {0, 0, 120, 80}, {10, 20, 110, 70}, 1, 0, 2.0, 200, 100,
     {20, 30, 50, 60}, {20, 20, 80, 80}},
    {"upper-v", {0, 0, 120, 80}, {10, 20, 110, 70}, 1, 90, 2.0, 100, 200,
     {20, 30, 50, 60}, {20, 20, 80, 80}},
    {"alpha-b", {0, 0, 120, 80}, {10, 20, 110, 70}, 1, 180, 2.0, 200, 100,
     {20, 30, 50, 60}, {120, 20, 180, 80}},
    {"alpha-c", {0, 0, 120, 80}, {10, 20, 110, 70}, 1, 270, 2.0, 100, 200,
     {20, 30, 50, 60}, {20, 120, 80, 180}},
    {"no-crop-aa", {10, 20, 210, 320}, {10, 20, 210, 320}, 0, 90, 1.0, 300, 200,
     {20, 30, 60, 80}, {10, 10, 60, 50}},
    {"no-crop-ab", {10, 20, 210, 320}, {10, 20, 210, 320}, 0, 270, 2.0, 600, 400,
     {20, 30, 60, 80}, {480, 300, 580, 380}},
    {"rotate-450", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 90, 1.0, 300, 200,
     {30, 40, 90, 120}, {10, 10, 90, 70}},
    {"rotate-minus-90", {0, 0, 300, 400}, {20, 30, 220, 330}, 1, 270, 1.0, 300, 200,
     {30, 40, 90, 120}, {210, 130, 290, 190}},
};

static const struct {
    size_t start_page; /* real 0-based page index */
    int style;
    int start_number;
    const char *prefix;
} kGeometryLabels[5] = {
    {0u, 0, 1, "Cover "},
    {2u, 2, 1, ""},
    {4u, 1, 4, ""},
    {6u, 4, 2, "App-"},
    {8u, 3, 27, ""},
};

/* Raw user-space rectangle -> display space (top-left origin, y down, points).
 * /Rotate is clockwise; /UserUnit is multiplied exactly once. */
static void user_to_display(const QwPdfViewPageInfo *info, const double user[4],
                            double display[4]) {
    const QwPdfViewBox *crop = &info->crop_box;
    double uu = info->user_unit;
    double x, y;
    int i;

    for (i = 0; i < 2; ++i) {
        double ux = i == 0 ? user[0] : user[2];
        double uy = i == 0 ? user[1] : user[3];
        switch (info->rotation) {
        case 90:
            x = (uy - crop->y0) * uu;
            y = (ux - crop->x0) * uu;
            break;
        case 180:
            x = (crop->x1 - ux) * uu;
            y = (uy - crop->y0) * uu;
            break;
        case 270:
            x = (crop->y1 - uy) * uu;
            y = (crop->x1 - ux) * uu;
            break;
        default:
            x = (ux - crop->x0) * uu;
            y = (crop->y1 - uy) * uu;
            break;
        }
        display[i == 0 ? 0 : 2] = x;
        display[i == 0 ? 1 : 3] = y;
    }
    if (display[0] > display[2]) {
        double swap = display[0];
        display[0] = display[2];
        display[2] = swap;
    }
    if (display[1] > display[3]) {
        double swap = display[1];
        display[1] = display[3];
        display[3] = swap;
    }
}

/* Display-space rectangle -> raw user space, the inverse used for viewports.
 * /UserUnit is divided exactly once (the C viewport stays in user space). */
static void display_to_user(const QwPdfViewPageInfo *info,
                            const double display[4], double user[4]) {
    const QwPdfViewBox *crop = &info->crop_box;
    double uu = info->user_unit;
    double x, y;
    int i;

    for (i = 0; i < 2; ++i) {
        double dx = (i == 0 ? display[0] : display[2]) / uu;
        double dy = (i == 0 ? display[1] : display[3]) / uu;
        switch (info->rotation) {
        case 90:
            x = crop->x0 + dy;
            y = crop->y0 + dx;
            break;
        case 180:
            x = crop->x1 - dx;
            y = crop->y0 + dy;
            break;
        case 270:
            x = crop->x1 - dy;
            y = crop->y1 - dx;
            break;
        default:
            x = crop->x0 + dx;
            y = crop->y1 - dy;
            break;
        }
        user[i == 0 ? 0 : 2] = x;
        user[i == 0 ? 1 : 3] = y;
    }
    if (user[0] > user[2]) {
        double swap = user[0];
        user[0] = user[2];
        user[2] = swap;
    }
    if (user[1] > user[3]) {
        double swap = user[1];
        user[1] = user[3];
        user[3] = swap;
    }
}

static QwPdfViewDoc *open_fixture(const char *name) {
    char path[1024];
    QwPdfViewDoc *doc = NULL;
    QwError error;

    snprintf(path, sizeof(path), "%s/%s", data_dir(), name);
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(path, NULL, &doc, &error) != QW_STATUS_OK) {
        fprintf(stderr, "pdf_view_page_geometry_test: cannot open %s: %s\n",
                name, error.message);
        return NULL;
    }
    return doc;
}

static void test_geometry_and_labels(void) {
    QwPdfViewDoc *doc = open_fixture("geometry-labels-prefs.pdf");
    QwPdfViewPageLabel *labels = NULL;
    size_t count = 0u;
    QwPdfViewPreferences prefs;
    size_t i;

    check(doc != NULL, "geometry fixture opens");
    if (doc == NULL) return;
    check(qw_pdf_view_page_count(doc) == 12u, "geometry fixture page count");

    for (i = 0; i < 12u; ++i) {
        const ExpectedPage *expected = &kGeometryPages[i];
        QwPdfViewPageInfo info;
        double mapped[4];
        double back[4];
        char label[96];

        memset(&info, 0, sizeof(info));
        check(qw_pdf_view_page_info(doc, i, &info) == QW_STATUS_OK,
              "geometry page info");
        snprintf(label, sizeof(label), "page %zu (%s)", i, expected->name);
        check(info.struct_size == sizeof(info), "page info struct_size");
        check(info.index == i, "page info real index");
        check(close_enough(info.media_box.x0, expected->media[0]) &&
                  close_enough(info.media_box.y0, expected->media[1]) &&
                  close_enough(info.media_box.x1, expected->media[2]) &&
                  close_enough(info.media_box.y1, expected->media[3]),
              "raw MediaBox");
        check(info.has_crop_box == expected->has_crop_box, "has_crop_box");
        check(close_enough(info.crop_box.x0, expected->crop[0]) &&
                  close_enough(info.crop_box.y0, expected->crop[1]) &&
                  close_enough(info.crop_box.x1, expected->crop[2]) &&
                  close_enough(info.crop_box.y1, expected->crop[3]),
              "raw effective CropBox");
        check(info.rotation == expected->rotation, "normalised clockwise rotation");
        check(close_enough(info.user_unit, expected->user_unit), "user_unit");
        /* Display size: rotated CropBox * UserUnit, applied exactly once. */
        check(close_enough(info.width, expected->width) &&
                  close_enough(info.height, expected->height),
              "display size includes UserUnit exactly once");

        user_to_display(&info, expected->block, mapped);
        display_to_user(&info, expected->display, back);
        check(close_enough(mapped[0], expected->display[0]) &&
                  close_enough(mapped[1], expected->display[1]) &&
                  close_enough(mapped[2], expected->display[2]) &&
                  close_enough(mapped[3], expected->display[3]),
              "user -> display mapping");
        check(close_enough(back[0], expected->block[0]) &&
                  close_enough(back[1], expected->block[1]) &&
                  close_enough(back[2], expected->block[2]) &&
                  close_enough(back[3], expected->block[3]),
              "display -> user mapping applies UserUnit once");
        /* A non-zero crop origin must not leak into display coordinates. */
        check(mapped[0] >= 0.0 && mapped[1] >= 0.0 &&
                  mapped[2] <= info.width && mapped[3] <= info.height,
              "display rectangle stays in the display page");
    }

    check(qw_pdf_view_page_info(doc, 12u, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null page info output rejected");
    {
        QwPdfViewPageInfo info;
        memset(&info, 0, sizeof(info));
        check(qw_pdf_view_page_info(doc, 12u, &info) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "out-of-range page rejected");
    }

    check(qw_pdf_view_page_labels(doc, &labels, &count) == QW_STATUS_OK,
          "labels resolve");
    check(count == 5u, "five label ranges");
    for (i = 0; i < count && i < 5u; ++i) {
        check(labels[i].start_page == kGeometryLabels[i].start_page,
              "label range start_page is the real page index");
        check(labels[i].style == kGeometryLabels[i].style, "label style");
        check(labels[i].start_number == kGeometryLabels[i].start_number,
              "label start number");
        check(labels[i].prefix != NULL &&
                  strcmp(labels[i].prefix, kGeometryLabels[i].prefix) == 0,
              "label prefix");
    }
    qw_pdf_view_page_labels_free(labels, count);
    qw_pdf_view_page_labels_free(NULL, 0u);

    memset(&prefs, 0, sizeof(prefs));
    check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK,
          "preferences resolve");
    check(prefs.hide_toolbar == 1 && prefs.hide_menubar == 1 &&
              prefs.hide_window_ui == 1 && prefs.fit_window == 1 &&
              prefs.display_doc_title == 1,
          "boolean viewer preferences");
    check(prefs.direction == 1, "direction R2L");
    check(prefs.print_scaling_none == 1, "PrintScaling /None");
    qw_pdf_view_close(doc);
}

static void test_defaults_and_no_crop(void) {
    QwPdfViewDoc *doc = open_fixture("prefs-appdefault.pdf");
    QwPdfViewPageInfo info;
    QwPdfViewPreferences prefs;
    QwPdfViewPageLabel *labels = NULL;
    size_t count = 0u;

    check(doc != NULL, "appdefault fixture opens");
    if (doc != NULL) {
        memset(&info, 0, sizeof(info));
        check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
              "appdefault page info");
        check(info.has_crop_box == 0, "missing CropBox reported");
        check(close_enough(info.media_box.x0, 10.0) &&
                  close_enough(info.media_box.y0, 20.0) &&
                  close_enough(info.media_box.x1, 210.0) &&
                  close_enough(info.media_box.y1, 320.0),
              "appdefault raw MediaBox");
        check(close_enough(info.crop_box.x0, info.media_box.x0) &&
                  close_enough(info.crop_box.y0, info.media_box.y0) &&
                  close_enough(info.crop_box.x1, info.media_box.x1) &&
                  close_enough(info.crop_box.y1, info.media_box.y1),
              "absent CropBox defaults to MediaBox");
        check(info.rotation == 270, "/Rotate -90 normalises to 270");
        check(close_enough(info.user_unit, 2.0), "appdefault UserUnit");
        check(close_enough(info.width, 600.0) &&
                  close_enough(info.height, 400.0),
              "appdefault display size (200x300 user * 2, rotated 270)");
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK,
              "appdefault preferences resolve");
        check(prefs.print_scaling_none == 0,
              "PrintScaling /AppDefault is not None");
        check(prefs.hide_toolbar == 0 && prefs.hide_menubar == 0 &&
                  prefs.hide_window_ui == 0 && prefs.fit_window == 0 &&
                  prefs.display_doc_title == 0 && prefs.direction == 0,
              "missing preference keys report known defaults");
        check(qw_pdf_view_page_labels(doc, &labels, &count) == QW_STATUS_OK,
              "appdefault labels resolve");
        check(count == 0u && labels == NULL,
              "no /PageLabels reports an empty range list");
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("page-labels-gap.pdf");
    check(doc != NULL, "gap labels fixture opens");
    if (doc != NULL) {
        check(qw_pdf_view_page_count(doc) == 4u, "gap fixture page count");
        check(qw_pdf_view_page_labels(doc, &labels, &count) == QW_STATUS_OK,
              "gap labels resolve");
        check(count == 1u && labels != NULL, "gap has one range");
        if (count == 1u && labels != NULL) {
            check(labels[0].start_page == 2u,
                  "gap range starts at real page 2");
            check(labels[0].style == 0 && labels[0].start_number == 5,
                  "gap range decimal from 5");
            check(labels[0].prefix != NULL &&
                      strcmp(labels[0].prefix, "P-") == 0,
                  "gap range prefix");
        }
        qw_pdf_view_page_labels_free(labels, count);
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK &&
                  prefs.print_scaling_none == 0,
              "missing ViewerPreferences is known not-None");
        qw_pdf_view_close(doc);
    }

    doc = open_fixture("rotated.pdf");
    check(doc != NULL, "rotated fixture opens");
    if (doc != NULL) {
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK &&
                  prefs.print_scaling_none == 0 &&
                  prefs.direction == 0,
              "rotated fixture has no viewer preferences");
        check(qw_pdf_view_page_labels(doc, &labels, &count) == QW_STATUS_OK &&
                  count == 0u,
              "rotated fixture has no page labels");
        qw_pdf_view_close(doc);
    }
}

static void test_locked_and_errors(void) {
    QwPdfViewDoc *doc = open_fixture("encrypted-rc4.pdf");
    QwPdfViewPageInfo info;
    QwPdfViewPreferences prefs;
    QwPdfViewPageLabel *labels = NULL;
    size_t count = 0u;
    QwError error;

    check(doc != NULL, "encrypted fixture opens as a locked handle");
    if (doc != NULL) {
        memset(&info, 0, sizeof(info));
        memset(&prefs, 0, sizeof(prefs));
        check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_ERR_SECURITY,
              "page info denied while locked");
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_ERR_SECURITY,
              "preferences denied while locked");
        check(qw_pdf_view_page_labels(doc, &labels, &count) ==
                  QW_STATUS_ERR_SECURITY,
              "labels denied while locked");
        check(labels == NULL && count == 0u,
              "locked labels leave no allocation");
        qw_error_clear(&error);
        check(qw_pdf_view_unlock(doc, "secret", &error) == QW_STATUS_OK,
              "encrypted fixture unlocks");
        check(qw_pdf_view_page_info(doc, 0u, &info) == QW_STATUS_OK,
              "page info after unlock");
        check(close_enough(info.width, 595.0) &&
                  close_enough(info.height, 842.0) && info.rotation == 0,
              "unlocked geometry");
        check(qw_pdf_view_preferences(doc, &prefs) == QW_STATUS_OK &&
                  prefs.print_scaling_none == 0,
              "preferences after unlock");
        check(qw_pdf_view_page_labels(doc, &labels, &count) == QW_STATUS_OK &&
                  count == 0u && labels == NULL,
              "labels after unlock");
        qw_pdf_view_close(doc);
    }

    /* Bad arguments never touch the outputs. */
    memset(&prefs, 0, sizeof(prefs));
    check(qw_pdf_view_preferences(NULL, &prefs) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null handle rejected by preferences");
    check(qw_pdf_view_preferences(NULL, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null output rejected by preferences");
    check(qw_pdf_view_page_labels(NULL, &labels, &count) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null handle rejected by labels");
    check(qw_pdf_view_page_labels(NULL, NULL, NULL) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null outputs rejected by labels");
    check(qw_pdf_view_page_info(NULL, 0u, &info) ==
              QW_STATUS_ERR_INVALID_ARGUMENT,
          "null handle rejected by page info");

    doc = open_fixture("cropbox.pdf");
    if (doc != NULL) {
        check(qw_pdf_view_preferences(doc, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "null prefs output rejected with a valid handle");
        check(qw_pdf_view_page_labels(doc, NULL, &count) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "null labels output rejected with a valid handle");
        check(qw_pdf_view_page_labels(doc, &labels, NULL) ==
                  QW_STATUS_ERR_INVALID_ARGUMENT,
              "null count output rejected with a valid handle");
        qw_pdf_view_close(doc);
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    test_geometry_and_labels();
    test_defaults_and_no_crop();
    test_locked_and_errors();
    if (failures != 0) {
        fprintf(stderr, "pdf_view_page_geometry_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_view_page_geometry_test: all checks passed");
    return 0;
}
