/*
 * Second real page source for the standalone Graphics -> Raster consumer:
 * Quirewise::Png decodes a real interlaced PNG page; its RGB samples are
 * borrowed into the same QgrDisplayList type produced by PDF Render and
 * rendered through the public standalone Raster entry.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "quirewise/graphics/display_list.h"
#include "quirewise/pdf_raster/pdf_raster.h"
#include "quirewise/pdf_raster/pdf_raster_graphics.h"
#include "quirewise/png/png.h"

static int checks;
static int failures;

#define CHECK(condition, message)                                              \
    do {                                                                       \
        ++checks;                                                              \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            fprintf(stderr, "raster_graphics_png_source: %s\n", message);     \
        }                                                                      \
    } while (0)

static uint8_t *read_file(const char *path, size_t *out_size) {
    FILE *file = fopen(path, "rb");
    long length;
    uint8_t *bytes;
    if (file == NULL || fseek(file, 0, SEEK_END) != 0 ||
        (length = ftell(file)) < 0 || fseek(file, 0, SEEK_SET) != 0) {
        if (file != NULL) fclose(file);
        return NULL;
    }
    bytes = (uint8_t *)malloc((size_t)length);
    if (bytes == NULL ||
        fread(bytes, 1u, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return bytes;
}

int main(void) {
    size_t png_size = 0u, source_size;
    uint8_t *png = read_file(QW_PNG_FIXTURE, &png_size);
    uint8_t *rgb = NULL;
    uint32_t width = 0u, height = 0u, x, y;
    QgrDisplayList *list = NULL;
    QgrImageResource resource;
    QwPdfRasterGraphicsTarget target;
    QwPdfRasterImage image;
    uint32_t index = 0u;
    size_t mismatches = 0u;
    CHECK(png != NULL && png_size > 0u, "read real interlaced PNG fixture");
    if (png != NULL)
        CHECK(qwpng_decode_rgb8(png, png_size, &rgb, &width, &height) ==
                  QW_STATUS_OK && rgb != NULL,
              "Quirewise::Png decodes real page samples");
    CHECK(width == 24u && height == 16u,
          "real PNG page dimensions are 24x16");
    source_size = (size_t)width * (size_t)height * 3u;
    memset(&resource, 0, sizeof(resource));
    resource.data = rgb;
    resource.size = source_size;
    resource.media_type = "application/octet-stream";
    resource.width = width;
    resource.height = height;
    resource.bits_per_component = 8;
    resource.color_components = 3;
    if (rgb != NULL && width == 24u && height == 16u) {
        list = qgr_display_list_create();
        CHECK(list != NULL, "create Graphics page for PNG source");
        if (list != NULL) {
            CHECK(qgr_display_list_add_image_borrowed(list, &resource,
                                                       &index) ==
                      QGR_STATUS_OK, "borrow decoded PNG page into Graphics");
            CHECK(qgr_display_list_draw_image(list, index, 0.0, 0.0, 24.0,
                                              16.0) == QGR_STATUS_OK &&
                      qgr_display_list_finish(list) == QGR_STATUS_OK,
                  "draw PNG page as Graphics image command");
            qw_pdf_raster_graphics_target_init(&target);
            target.width = 24;
            target.height = 16;
            target.scale = 1.0;
            target.origin_x = 0.0;
            target.origin_y = 16.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.width == 24 && image.height == 16,
                  "standalone Raster consumer renders PNG-produced Graphics");
            if (image.pixels != NULL) {
                for (y = 0u; y < height; y++) {
                    for (x = 0u; x < width; x++) {
                        const uint8_t *src =
                            rgb + ((size_t)y * width + x) * 3u;
                        const uint8_t *dst =
                            image.pixels + ((size_t)y * width + x) * 4u;
                        if (dst[0] != src[0] || dst[1] != src[1] ||
                            dst[2] != src[2] || dst[3] != 255u)
                            mismatches++;
                    }
                }
                CHECK(mismatches == 0u,
                      "all 384 PNG page pixels equal rendered RGBA");
            }
            qw_pdf_raster_image_free(&image);
            target.width = 48;
            target.height = 32;
            target.scale = 2.0;
            target.origin_y = 16.0;
            memset(&image, 0, sizeof(image));
            CHECK(qw_pdf_raster_graphics_display(list, &target, &image) ==
                      QW_STATUS_OK && image.pixels != NULL &&
                      image.width == 48 && image.height == 32,
                  "standalone Raster scales real PNG-produced Graphics 2x");
            if (image.pixels != NULL) {
                size_t scaled_mismatches = 0u;
                for (y = 0u; y < 32u; y++) {
                    for (x = 0u; x < 48u; x++) {
                        const uint8_t *src =
                            rgb + ((size_t)(y / 2u) * width + x / 2u) * 3u;
                        const uint8_t *dst =
                            image.pixels + ((size_t)y * 48u + x) * 4u;
                        if (dst[0] != src[0] || dst[1] != src[1] ||
                            dst[2] != src[2] || dst[3] != 255u)
                            scaled_mismatches++;
                    }
                }
                CHECK(scaled_mismatches == 0u,
                      "all 1536 2x-scaled PNG page pixels replicate RGBA");
            }
            qw_pdf_raster_image_free(&image);
            qgr_display_list_destroy(list);
            list = NULL;
        }
    }
    qwpng_free(rgb);
    free(png);
    printf("pdf_raster_graphics_png_source_test: %d checks, %d failures\n",
           checks, failures);
    return failures == 0 ? 0 : 1;
}
