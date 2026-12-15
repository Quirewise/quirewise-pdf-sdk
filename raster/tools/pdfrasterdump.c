/* pdfrasterdump: stable structural digest of a rasterized page. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/pdf_raster/pdf_raster.h"

int main(int argc, char **argv) {
    const char *path = NULL;
    const char *rgba_path = NULL;
    const char *purpose_name = NULL;
    long page = 0;
    double scale = 1.0;
    int purpose = -1;
    int show_diagnostics = 0;
    QwPdfViewDoc *doc = NULL;
    QwPdfRasterOptions options;
    QwPdfRasterImage image;
    QwPdfRasterDiagnostics diagnostics;
    QwError error;
    QwStatus status;
    long long non_background = 0;
    long long x0 = -1, y0 = -1, x1 = -1, y1 = -1;
    long long sum_r = 0, sum_g = 0, sum_b = 0;
    int x;
    int y;
    size_t i;

    for (i = 1u; i < (size_t)argc; ++i) {
        if (strcmp(argv[i], "--page") == 0 && i + 1u < (size_t)argc) {
            page = strtol(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--scale") == 0 &&
                   i + 1u < (size_t)argc) {
            scale = strtod(argv[++i], NULL);
        } else if (strcmp(argv[i], "--purpose") == 0 &&
                   i + 1u < (size_t)argc) {
            purpose_name = argv[++i];
            if (strcmp(purpose_name, "view") == 0) {
                purpose = (int)QW_PDF_PURPOSE_VIEW;
            } else if (strcmp(purpose_name, "print") == 0) {
                purpose = (int)QW_PDF_PURPOSE_PRINT;
            } else {
                fprintf(stderr, "unknown purpose: %s\n", purpose_name);
                return 2;
            }
        } else if (strcmp(argv[i], "--rgba") == 0 &&
                   i + 1u < (size_t)argc) {
            rgba_path = argv[++i];
        } else if (strcmp(argv[i], "--diagnostics") == 0) {
            show_diagnostics = 1;
        } else if (path == NULL) {
            path = argv[i];
        }
    }
    if (path == NULL) {
        fprintf(stderr, "usage: %s [--page N] [--scale S] "
                        "[--purpose view|print] [--rgba OUT] [--diagnostics] "
                        "FILE.pdf\n",
                argv[0]);
        return 2;
    }
    qw_error_clear(&error);
    status = qw_pdf_view_open_file(path, NULL, &doc, &error);
    if (status != QW_STATUS_OK) {
        fprintf(stderr, "open failed: %s\n", qw_status_name(status));
        return 1;
    }
    qw_pdf_raster_options_init(&options);
    options.scale = scale;
    memset(&image, 0, sizeof(image));
    memset(&diagnostics, 0, sizeof(diagnostics));
    if (purpose >= 0) {
        status = qw_pdf_raster_page_for_purpose(
            doc, (size_t)page, (QwPdfPurpose)purpose, &options, &image,
            &diagnostics);
    } else {
        status = qw_pdf_raster_page(doc, (size_t)page, &options, &image);
    }
    if (status != QW_STATUS_OK) {
        fprintf(stderr, "raster failed: %s\n", qw_status_name(status));
        qw_pdf_view_close(doc);
        return 1;
    }
    for (y = 0; y < image.height; ++y) {
        for (x = 0; x < image.width; ++x) {
            const uint8_t *p =
                image.pixels + ((size_t)y * (size_t)image.width + (size_t)x) *
                                   4u;
            if (p[0] == 255u && p[1] == 255u && p[2] == 255u) {
                continue;
            }
            ++non_background;
            if (x0 < 0 || x < x0) x0 = x;
            if (y0 < 0 || y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
            sum_r += p[0];
            sum_g += p[1];
            sum_b += p[2];
        }
    }
    printf("raster w=%d h=%d nonbg=%lld bbox=%lld,%lld,%lld,%lld "
           "avg=%lld,%lld,%lld skipped=%zu\n",
           image.width, image.height, non_background, x0, y0, x1, y1,
           non_background > 0 ? sum_r / non_background : 0,
           non_background > 0 ? sum_g / non_background : 0,
           non_background > 0 ? sum_b / non_background : 0,
           image.ops_skipped);
    if (show_diagnostics || purpose_name != NULL) {
        printf("diagnostics purpose=%s missing_annotations=%llu "
               "missing_widgets=%llu needs_appearances=%d flags=%u\n",
               purpose_name != NULL ? purpose_name : "legacy",
               (unsigned long long)diagnostics.annotations_missing_appearance,
               (unsigned long long)diagnostics.widgets_missing_appearance,
               diagnostics.needs_appearances, diagnostics.flags);
    }
    if (rgba_path != NULL) {
        FILE *rgba = fopen(rgba_path, "wb");
        if (rgba == NULL) {
            fprintf(stderr, "cannot write %s\n", rgba_path);
        } else {
            size_t written = fwrite(image.pixels, 1u, image.bytes, rgba);
            fclose(rgba);
            if (written != image.bytes) {
                fprintf(stderr, "short write to %s\n", rgba_path);
            }
        }
    }
    qw_pdf_raster_image_free(&image);
    qw_pdf_view_close(doc);
    return 0;
}
