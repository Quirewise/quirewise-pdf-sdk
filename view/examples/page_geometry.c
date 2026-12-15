/*
 * Page-geometry example: prints the raw page boxes, coordinate units, rotation
 * direction, display size and logical page label of every page.
 *
 * The three coordinate facts are deliberately kept apart:
 *   - media_box / crop_box are raw PDF user space (unrotated, before /UserUnit);
 *   - width/height are display points (rotated CropBox * /UserUnit, once);
 *   - start_page / index are real 0-based page indices, while the logical page
 *     label is derived from /PageLabels (default decimal numbering when absent).
 *
 * Build (inside a Quirewise build tree):
 *   cmake --build <build> --target quirewise_page_geometry_example
 * Run:
 *   quirewise_page_geometry_example tests/data/pdf/geometry-labels-prefs.pdf
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_view/pdf_view.h"

static int check(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        return 0;
    }
    return 1;
}

static void append_roman(char *out, size_t capacity, int number) {
    static const struct {
        int value;
        const char *token;
    } table[] = {
        {1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"},
        {90, "XC"},  {50, "L"},   {40, "XL"},  {10, "X"},   {9, "IX"},
        {5, "V"},    {4, "IV"},   {1, "I"},
    };
    size_t i;
    int rest = number;
    for (i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        while (rest >= table[i].value) {
            strncat(out, table[i].token, capacity - strlen(out) - 1u);
            rest -= table[i].value;
        }
    }
}

static void append_alpha(char *out, size_t capacity, int number, int upper) {
    char digits[16];
    int count = 0;
    int rest = number;
    while (rest > 0 && count < (int)sizeof(digits)) {
        rest -= 1;
        digits[count++] = (char)((upper ? 'A' : 'a') + rest % 26);
        rest /= 26;
    }
    while (count > 0) {
        char one[2];
        one[0] = digits[--count];
        one[1] = '\0';
        strncat(out, one, capacity - strlen(out) - 1u);
    }
}

/* Logical label of a real page: largest range with start_page <= index, or the
 * PDF default decimal numbering (1-based) before the first range / when absent.
 * Mirrors the Dart PageLabels.labelFor() contract. */
static void logical_label(const QwPdfViewPageLabel *ranges, size_t count,
                          size_t page_index, char *out, size_t capacity) {
    const QwPdfViewPageLabel *best = NULL;
    size_t i;
    long long number;

    for (i = 0; i < count; ++i) {
        if (ranges[i].start_page <= page_index &&
            (best == NULL || ranges[i].start_page >= best->start_page)) {
            best = &ranges[i];
        }
    }
    if (best == NULL) {
        snprintf(out, capacity, "%zu", page_index + 1u);
        return;
    }
    snprintf(out, capacity, "%s", best->prefix != NULL ? best->prefix : "");
    number = (long long)best->start_number +
             (long long)(page_index - best->start_page);
    if (number <= 0) {
        char digits[32];
        snprintf(digits, sizeof(digits), "%lld", number);
        strncat(out, digits, capacity - strlen(out) - 1u);
    } else if (best->style == 1 || best->style == 2) {
        char text[64] = "";
        append_roman(text, sizeof(text), (int)number);
        if (best->style == 2) {
            size_t k;
            for (k = 0; text[k] != '\0'; ++k) {
                if (text[k] >= 'A' && text[k] <= 'Z') {
                    text[k] = (char)(text[k] - 'A' + 'a');
                }
            }
        }
        strncat(out, text, capacity - strlen(out) - 1u);
    } else if (best->style == 3 || best->style == 4) {
        char text[64] = "";
        append_alpha(text, sizeof(text), (int)number, best->style == 3);
        strncat(out, text, capacity - strlen(out) - 1u);
    } else {
        char digits[32];
        snprintf(digits, sizeof(digits), "%lld", number);
        strncat(out, digits, capacity - strlen(out) - 1u);
    }
}

/* One display-space point -> raw user space; /UserUnit is divided once. */
static void display_to_user_point(const QwPdfViewPageInfo *info, double dx,
                                  double dy, double *ux, double *uy) {
    const QwPdfViewBox *crop = &info->crop_box;
    double uu = info->user_unit;
    double sx = dx / uu;
    double sy = dy / uu;

    switch (info->rotation) {
    case 90:
        *ux = crop->x0 + sy;
        *uy = crop->y0 + sx;
        break;
    case 180:
        *ux = crop->x1 - sx;
        *uy = crop->y0 + sy;
        break;
    case 270:
        *ux = crop->x1 - sy;
        *uy = crop->y1 - sx;
        break;
    default:
        *ux = crop->x0 + sx;
        *uy = crop->y1 - sy;
        break;
    }
}

/* Display-space full page -> raw user space. It must invert to the effective
 * CropBox, proving /Rotate and /UserUnit are undone exactly once. */
static void full_display_to_user(const QwPdfViewPageInfo *info, double *out) {
    double x0, y0, x1, y1;
    display_to_user_point(info, 0.0, 0.0, &x0, &y0);
    display_to_user_point(info, info->width, info->height, &x1, &y1);
    out[0] = x0 < x1 ? x0 : x1;
    out[1] = y0 < y1 ? y0 : y1;
    out[2] = x0 < x1 ? x1 : x0;
    out[3] = y0 < y1 ? y1 : y0;
}

int main(int argc, char **argv) {
    QwPdfViewDoc *doc = NULL;
    QwError error;
    QwPdfViewPageLabel *labels = NULL;
    size_t label_count = 0u;
    QwPdfViewPreferences prefs;
    size_t pages;
    size_t page;
    int ok = 1;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <file.pdf>\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    qw_error_clear(&error);
    if (qw_pdf_view_open_file(argv[1], NULL, &doc, &error) != QW_STATUS_OK) {
        fprintf(stderr, "open failed: %s\n", error.message);
        return 1;
    }
    pages = qw_pdf_view_page_count(doc);
    ok = check(pages > 0u, "the document has at least one page") && ok;
    printf("pages: %zu\n", pages);

    memset(&prefs, 0, sizeof(prefs));
    if (qw_pdf_view_preferences(doc, &prefs) != QW_STATUS_OK) {
        fprintf(stderr, "preferences failed\n");
        qw_pdf_view_close(doc);
        return 1;
    }
    printf("viewer preferences: print_scaling_none=%d direction=%d "
           "hide_toolbar=%d hide_menubar=%d hide_window_ui=%d fit_window=%d "
           "display_doc_title=%d\n",
           prefs.print_scaling_none, prefs.direction, prefs.hide_toolbar,
           prefs.hide_menubar, prefs.hide_window_ui, prefs.fit_window,
           prefs.display_doc_title);

    if (qw_pdf_view_page_labels(doc, &labels, &label_count) != QW_STATUS_OK) {
        fprintf(stderr, "page labels failed\n");
        qw_pdf_view_close(doc);
        return 1;
    }
    printf("label ranges: %zu\n", label_count);
    {
        size_t i;
        for (i = 0; i < label_count; ++i) {
            printf("  range start_page=%zu (real 0-based) style=%d "
                   "start_number=%d prefix=\"%s\"\n",
                   labels[i].start_page, labels[i].style,
                   labels[i].start_number,
                   labels[i].prefix != NULL ? labels[i].prefix : "");
        }
    }

    for (page = 0; page < pages; ++page) {
        QwPdfViewPageInfo info;
        char label[96];
        double back[4];

        memset(&info, 0, sizeof(info));
        if (qw_pdf_view_page_info(doc, page, &info) != QW_STATUS_OK) {
            fprintf(stderr, "page %zu: page_info failed\n", page);
            ok = 0;
            break;
        }
        logical_label(labels, label_count, page, label, sizeof(label));
        full_display_to_user(&info, back);
        printf("page %zu: real_index=%zu label=\"%s\"\n", page, info.index,
               label);
        printf("  raw user space: media=[%g %g %g %g] crop=[%g %g %g %g] "
               "has_crop=%d\n",
               info.media_box.x0, info.media_box.y0, info.media_box.x1,
               info.media_box.y1, info.crop_box.x0, info.crop_box.y0,
               info.crop_box.x1, info.crop_box.y1, info.has_crop_box);
        printf("  display: rotate=%d(user_unit=%g applied once) "
               "size=%gx%g pt; display origin top-left, y down\n",
               info.rotation, info.user_unit, info.width, info.height);
        printf("  full display [0,0,%g,%g] -> user [%g %g %g %g]\n",
               info.width, info.height, back[0], back[1], back[2], back[3]);
        ok = check(back[0] <= back[2] && back[1] <= back[3],
                   "display page maps back to an ordered user rectangle") &&
             ok;
        ok = check(back[0] == info.crop_box.x0 && back[1] == info.crop_box.y0 &&
                       back[2] == info.crop_box.x1 &&
                       back[3] == info.crop_box.y1,
                   "full display page maps back to the raw CropBox once") &&
             ok;
    }

    qw_pdf_view_page_labels_free(labels, label_count);
    qw_pdf_view_close(doc);
    if (!ok) return 1;
    printf("page-geometry example: ok\n");
    return 0;
}
