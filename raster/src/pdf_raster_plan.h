/* Internal extent/budget planner for qw_pdf_raster_page(). */
#ifndef QUIREWISE_PDF_RASTER_PLAN_H
#define QUIREWISE_PDF_RASTER_PLAN_H

#include <stddef.h>

#include "quirewise/types/status.h"

/*
 * Computes the output raster size for a page-space extent `width x height`
 * (rotated CropBox / viewport, in raw user units), `scale` device pixels per
 * display point and `user_unit` (/UserUnit, already excluded from the extent).
 * Applies the pixel budget strictly: an image larger than `max_pixels` is
 * refused unless `allow_truncated` is set, in which case bottom rows are
 * dropped to whole rows. A budget that cannot hold even one full row is still
 * refused. On success writes the extent and sets *out_truncated to 1 only when
 * rows were dropped.
 */
QwStatus qw_raster_plan_extent(double width, double height, double scale,
                               double user_unit, size_t max_pixels,
                               int allow_truncated, int *out_width,
                               int *out_height, int *out_truncated);

/* Extent for a device-aligned band: the width and height are already integer
 * device pixels, so no display/user round trip can add a row or column. The
 * pixel budget and whole-bottom-row truncation behave like
 * qw_raster_plan_extent(). */
QwStatus qw_raster_plan_device_extent(int width, int height,
                                      size_t max_pixels, int allow_truncated,
                                      int *out_width, int *out_height,
                                      int *out_truncated);

#endif /* QUIREWISE_PDF_RASTER_PLAN_H */
