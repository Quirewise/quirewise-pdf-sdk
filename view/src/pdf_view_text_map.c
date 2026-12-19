/*
 * K4 coordinate mapping: page user space <-> display space (rotated effective
 * CropBox, top-left origin, /UserUnit applied) <-> device viewport (mirror,
 * fractional scale, ceil extent). Formulas and conventions follow the PDF
 * geometry module documented in pdf_view_semantic.h.
 */

#include "pdf_view_text_internal.h"

#include <limits.h>
#include <math.h>
#include <string.h>

#define T12_MAP_ERROR_INVALID "pdf/view/invalid_argument"

static QwStatus t12_map_error(QwError *error, const char *message) {
    if (error != NULL) {
        qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                     T12_MAP_ERROR_INVALID, message);
    }
    return QW_STATUS_ERR_INVALID_ARGUMENT;
}

static int t12_map_valid(const QwPdfViewTextMapping *mapping) {
    return mapping != NULL && mapping->rotation >= 0 &&
           mapping->rotation <= 270 && (mapping->rotation % 90) == 0 &&
           isfinite(mapping->user_unit) && mapping->user_unit > 0.0 &&
           isfinite(mapping->scale) && mapping->scale > 0.0 &&
           mapping->width >= 1 && mapping->height >= 1 &&
           isfinite(mapping->crop_box.x0) && isfinite(mapping->crop_box.y0) &&
           isfinite(mapping->crop_box.x1) && isfinite(mapping->crop_box.y1) &&
           mapping->crop_box.x1 > mapping->crop_box.x0 &&
           mapping->crop_box.y1 > mapping->crop_box.y0;
}

static int t12_space_valid(int space) {
    return space == QW_PDF_VIEW_TEXT_SPACE_USER ||
           space == QW_PDF_VIEW_TEXT_SPACE_DISPLAY ||
           space == QW_PDF_VIEW_TEXT_SPACE_DEVICE;
}

static void t12_user_to_display(const QwPdfViewTextMapping *mapping,
                                double ux, double uy, double *out_x,
                                double *out_y) {
    double u = (ux - mapping->crop_box.x0) * mapping->user_unit;
    double v = (mapping->crop_box.y1 - uy) * mapping->user_unit;
    double w0 = (mapping->crop_box.x1 - mapping->crop_box.x0) *
                mapping->user_unit;
    double h0 = (mapping->crop_box.y1 - mapping->crop_box.y0) *
                mapping->user_unit;
    switch (mapping->rotation) {
    case 90:
        *out_x = h0 - v;
        *out_y = u;
        break;
    case 180:
        *out_x = w0 - u;
        *out_y = h0 - v;
        break;
    case 270:
        *out_x = v;
        *out_y = w0 - u;
        break;
    default:
        *out_x = u;
        *out_y = v;
        break;
    }
}

static void t12_display_to_user(const QwPdfViewTextMapping *mapping,
                                double dx, double dy, double *out_x,
                                double *out_y) {
    double w0 = (mapping->crop_box.x1 - mapping->crop_box.x0) *
                mapping->user_unit;
    double h0 = (mapping->crop_box.y1 - mapping->crop_box.y0) *
                mapping->user_unit;
    double u;
    double v;
    switch (mapping->rotation) {
    case 90:
        u = dy;
        v = h0 - dx;
        break;
    case 180:
        u = w0 - dx;
        v = h0 - dy;
        break;
    case 270:
        u = w0 - dy;
        v = dx;
        break;
    default:
        u = dx;
        v = dy;
        break;
    }
    *out_x = mapping->crop_box.x0 + u / mapping->user_unit;
    *out_y = mapping->crop_box.y1 - v / mapping->user_unit;
}

static void t12_display_to_device(const QwPdfViewTextMapping *mapping,
                                  double dx, double dy, double *out_x,
                                  double *out_y) {
    double vw = mapping->viewport.x1 - mapping->viewport.x0;
    double vh = mapping->viewport.y1 - mapping->viewport.y0;
    double local_x = dx - mapping->viewport.x0;
    double local_y = dy - mapping->viewport.y0;
    if (mapping->mirror_x != 0) {
        local_x = vw - local_x;
    }
    if (mapping->mirror_y != 0) {
        local_y = vh - local_y;
    }
    *out_x = local_x * mapping->scale;
    *out_y = local_y * mapping->scale;
}

static void t12_device_to_display(const QwPdfViewTextMapping *mapping,
                                  double px, double py, double *out_x,
                                  double *out_y) {
    double vw = mapping->viewport.x1 - mapping->viewport.x0;
    double vh = mapping->viewport.y1 - mapping->viewport.y0;
    double local_x = px / mapping->scale;
    double local_y = py / mapping->scale;
    if (mapping->mirror_x != 0) {
        local_x = vw - local_x;
    }
    if (mapping->mirror_y != 0) {
        local_y = vh - local_y;
    }
    *out_x = mapping->viewport.x0 + local_x;
    *out_y = mapping->viewport.y0 + local_y;
}

static void t12_map_valid_point(const QwPdfViewTextMapping *mapping,
                                int from_space, double x, double y,
                                int to_space, double *out_x, double *out_y) {
    double dx;
    double dy;
    double ux;
    double uy;

    if (from_space == QW_PDF_VIEW_TEXT_SPACE_USER) {
        ux = x;
        uy = y;
        t12_user_to_display(mapping, ux, uy, &dx, &dy);
    } else if (from_space == QW_PDF_VIEW_TEXT_SPACE_DISPLAY) {
        dx = x;
        dy = y;
        t12_display_to_user(mapping, x, y, &ux, &uy);
    } else {
        t12_device_to_display(mapping, x, y, &dx, &dy);
        t12_display_to_user(mapping, dx, dy, &ux, &uy);
    }
    if (to_space == QW_PDF_VIEW_TEXT_SPACE_USER) {
        *out_x = ux;
        *out_y = uy;
    } else if (to_space == QW_PDF_VIEW_TEXT_SPACE_DISPLAY) {
        *out_x = dx;
        *out_y = dy;
    } else {
        t12_display_to_device(mapping, dx, dy, out_x, out_y);
    }
}

QwStatus qw_pdf_view_text_mapping_init(
    const QwPdfViewPageInfo *page_info, const QwPdfViewBox *viewport,
    double scale, int mirror_x, int mirror_y,
    QwPdfViewTextMapping *out_mapping, QwError *error) {
    QwPdfViewTextMapping mapping;
    double crop_w;
    double crop_h;
    double page_w;
    double page_h;
    double vx0;
    double vy0;
    double vx1;
    double vy1;
    double device_w;
    double device_h;
    int rotation;

    if (out_mapping == NULL || page_info == NULL || !isfinite(scale) ||
        !(scale > 0.0)) {
        return t12_map_error(error, "mapping requires page info and a "
                                    "positive finite scale");
    }
    memset(&mapping, 0, sizeof(mapping));
    if (!isfinite(page_info->crop_box.x0) ||
        !isfinite(page_info->crop_box.y0) ||
        !isfinite(page_info->crop_box.x1) ||
        !isfinite(page_info->crop_box.y1) ||
        !(page_info->crop_box.x1 > page_info->crop_box.x0) ||
        !(page_info->crop_box.y1 > page_info->crop_box.y0)) {
        return t12_map_error(error, "invalid CropBox");
    }
    rotation = page_info->rotation % 360;
    if (rotation < 0) {
        rotation += 360;
    }
    if (rotation != 0 && rotation != 90 && rotation != 180 &&
        rotation != 270) {
        return t12_map_error(error, "invalid page rotation");
    }
    if (!isfinite(page_info->user_unit) || !(page_info->user_unit > 0.0) ||
        page_info->user_unit > 1e6) {
        return t12_map_error(error, "invalid /UserUnit");
    }
    if ((mirror_x != 0 && mirror_x != 1) ||
        (mirror_y != 0 && mirror_y != 1)) {
        return t12_map_error(error, "mirror flags must be 0 or 1");
    }
    crop_w = page_info->crop_box.x1 - page_info->crop_box.x0;
    crop_h = page_info->crop_box.y1 - page_info->crop_box.y0;
    page_w = crop_w * page_info->user_unit;
    page_h = crop_h * page_info->user_unit;
    if (rotation == 90 || rotation == 270) {
        double swap = page_w;
        page_w = page_h;
        page_h = swap;
    }
    if (!isfinite(page_w) || !isfinite(page_h) || !(page_w > 0.0) ||
        !(page_h > 0.0)) {
        return t12_map_error(error, "invalid display page size");
    }
    if (viewport == NULL || (viewport->x0 == viewport->x1 &&
                             viewport->y0 == viewport->y1)) {
        vx0 = 0.0;
        vy0 = 0.0;
        vx1 = page_w;
        vy1 = page_h;
    } else {
        if (!isfinite(viewport->x0) || !isfinite(viewport->y0) ||
            !isfinite(viewport->x1) || !isfinite(viewport->y1)) {
            return t12_map_error(error, "invalid viewport");
        }
        vx0 = viewport->x0 < 0.0 ? 0.0 : viewport->x0;
        vy0 = viewport->y0 < 0.0 ? 0.0 : viewport->y0;
        vx1 = viewport->x1 > page_w ? page_w : viewport->x1;
        vy1 = viewport->y1 > page_h ? page_h : viewport->y1;
        if (!(vx1 > vx0) || !(vy1 > vy0)) {
            return t12_map_error(error, "viewport does not intersect the page");
        }
    }
    device_w = ceil((vx1 - vx0) * scale);
    device_h = ceil((vy1 - vy0) * scale);
    if (!isfinite(device_w) || !isfinite(device_h) || !(device_w >= 1.0) ||
        !(device_h >= 1.0) || device_w > (double)INT_MAX ||
        device_h > (double)INT_MAX) {
        return t12_map_error(error, "device extent is out of range");
    }
    mapping.struct_size = sizeof(mapping);
    mapping.crop_box = page_info->crop_box;
    mapping.rotation = rotation;
    mapping.user_unit = page_info->user_unit;
    mapping.display_width = page_w;
    mapping.display_height = page_h;
    mapping.viewport.x0 = vx0;
    mapping.viewport.y0 = vy0;
    mapping.viewport.x1 = vx1;
    mapping.viewport.y1 = vy1;
    mapping.scale = scale;
    mapping.mirror_x = mirror_x;
    mapping.mirror_y = mirror_y;
    mapping.width = (int)device_w;
    mapping.height = (int)device_h;
    *out_mapping = mapping;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_mapping_point(
    const QwPdfViewTextMapping *mapping, int from_space, double x, double y,
    int to_space, double *out_x, double *out_y) {
    if (!t12_map_valid(mapping) || out_x == NULL || out_y == NULL ||
        !t12_space_valid(from_space) || !t12_space_valid(to_space) ||
        !isfinite(x) || !isfinite(y)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    t12_map_valid_point(mapping, from_space, x, y, to_space, out_x, out_y);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_mapping_quad(
    const QwPdfViewTextMapping *mapping, int from_space,
    const QwPdfLayoutQuad *quad, int to_space, QwPdfLayoutQuad *out_quad) {
    QwPdfLayoutQuad result;
    int corner;
    if (!t12_map_valid(mapping) || quad == NULL || out_quad == NULL ||
        !t12_space_valid(from_space) || !t12_space_valid(to_space)) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    for (corner = 0; corner < 4; ++corner) {
        double x = quad->corner[corner].x;
        double y = quad->corner[corner].y;
        if (!isfinite(x) || !isfinite(y)) {
            return QW_STATUS_ERR_INVALID_ARGUMENT;
        }
        t12_map_valid_point(mapping, from_space, x, y, to_space,
                            &result.corner[corner].x,
                            &result.corner[corner].y);
    }
    *out_quad = result;
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_mapping_device_center_to_user(
    const QwPdfViewTextMapping *mapping, int px, int py, double *out_x,
    double *out_y) {
    if (!t12_map_valid(mapping) || out_x == NULL || out_y == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    t12_map_valid_point(mapping, QW_PDF_VIEW_TEXT_SPACE_DEVICE,
                        (double)px + 0.5, (double)py + 0.5,
                        QW_PDF_VIEW_TEXT_SPACE_USER, out_x, out_y);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_text_hit_test_space(
    const QwPdfViewTextSnapshot *snapshot,
    const QwPdfViewTextMapping *mapping, int space, double x, double y,
    QwPdfViewTextHit *out_hit, QwError *error) {
    double ux = x;
    double uy = y;
    if (!t12_space_valid(space)) {
        return t12_map_error(error, "unknown coordinate space");
    }
    if (space != QW_PDF_VIEW_TEXT_SPACE_USER) {
        if (!t12_map_valid(mapping) || !isfinite(x) || !isfinite(y)) {
            return t12_map_error(error, "invalid mapping or point");
        }
        t12_map_valid_point(mapping, space, x, y,
                            QW_PDF_VIEW_TEXT_SPACE_USER, &ux, &uy);
    }
    return qw_pdf_view_text_hit_test(snapshot, ux, uy, out_hit, error);
}

QwStatus qw_pdf_view_text_select_points_space(
    const QwPdfViewTextSnapshot *snapshot,
    const QwPdfViewTextMapping *mapping, int space, double anchor_x,
    double anchor_y, double focus_x, double focus_y,
    QwPdfViewTextSelection **out_selection, QwError *error) {
    double ax = anchor_x;
    double ay = anchor_y;
    double fx = focus_x;
    double fy = focus_y;
    if (!t12_space_valid(space)) {
        if (out_selection != NULL) {
            *out_selection = NULL;
        }
        return t12_map_error(error, "unknown coordinate space");
    }
    if (space != QW_PDF_VIEW_TEXT_SPACE_USER) {
        if (!t12_map_valid(mapping) || !isfinite(anchor_x) ||
            !isfinite(anchor_y) || !isfinite(focus_x) || !isfinite(focus_y)) {
            if (out_selection != NULL) {
                *out_selection = NULL;
            }
            return t12_map_error(error, "invalid mapping or point");
        }
        t12_map_valid_point(mapping, space, anchor_x, anchor_y,
                            QW_PDF_VIEW_TEXT_SPACE_USER, &ax, &ay);
        t12_map_valid_point(mapping, space, focus_x, focus_y,
                            QW_PDF_VIEW_TEXT_SPACE_USER, &fx, &fy);
    }
    return qw_pdf_view_text_select_points(snapshot, ax, ay, fx, fy,
                                          out_selection, error);
}
