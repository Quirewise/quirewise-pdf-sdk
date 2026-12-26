/*
 * PDF view colour: minimal ICC matrix/TRC, mft2/mAB/mBA lookup tables, Lab and
 * CalRGB/CalGray conversion for image samples.
 *
 * Table and tag helpers stay private to this unit; the conversion entry points
 * are declared in pdf_view_internal.h for the image decoder.
 */

#include "pdf_view_internal.h"

#ifdef QUIREWISE_PDF_USE_COLOR

#include "quirewise/color/color.h"

/*
 * M4 optional adapter: PDF dictionary parsing remains in this SDK unit while
 * all ICC/Lab/Cal colour arithmetic is performed by Quirewise::Color.
 */

void qw_pdf_icc_convert_rgb(uint8_t *samples, size_t count,
                             const uint8_t *profile, size_t size) {
    qwc_icc_convert_rgb(samples, count, profile, size);
}

void qw_pdf_lab_to_rgb(double L, double a, double b,
                       const double white[3], uint8_t out[3]) {
    qwc_lab_to_rgb(L, a, b, white, out);
}

int qw_pdf_icc_convert_cmyk(uint8_t *cmyk, size_t count,
                            const uint8_t *profile, size_t size) {
    return qwc_icc_convert_cmyk(cmyk, count, profile, size);
}

int qw_pdf_icc_convert_gray(uint8_t *gray, size_t count,
                            const uint8_t *profile, size_t size) {
    return qwc_icc_convert_gray(gray, count, profile, size);
}

int qw_pdf_icc_convert_rgb_mab(uint8_t *rgb, size_t count,
                               const uint8_t *profile, size_t size) {
    return qwc_icc_convert_rgb_mab(rgb, count, profile, size);
}

void qw_pdf_calrgb_convert(uint8_t *samples, size_t count,
                           QwPdfDocument *document, QwPdfObj *dict) {
    double white[3] = {0.9505, 1.0, 1.089};
    double matrix[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    double gamma[3] = {1.0, 1.0, 1.0};
    QwPdfObj *white_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "WhitePoint"));
    QwPdfObj *matrix_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Matrix"));
    QwPdfObj *gamma_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Gamma"));
    if (white_obj != NULL && white_obj->kind == QW_PDF_ARRAY &&
        white_obj->value.array.count == 3u) {
        size_t c;
        for (c = 0u; c < 3u; ++c) {
            white[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, white_obj, c), white[c]);
        }
    }
    if (matrix_obj != NULL && matrix_obj->kind == QW_PDF_ARRAY &&
        matrix_obj->value.array.count == 9u) {
        size_t c;
        for (c = 0u; c < 9u; ++c) {
            matrix[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, matrix_obj, c), 0.0);
        }
    }
    if (gamma_obj != NULL) {
        if (gamma_obj->kind == QW_PDF_ARRAY &&
            gamma_obj->value.array.count == 3u) {
            size_t c;
            for (c = 0u; c < 3u; ++c) {
                gamma[c] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, gamma_obj, c), 1.0);
                if (gamma[c] <= 0.0) gamma[c] = 1.0;
            }
        } else {
            double single = qw_pdf_obj_number(document, gamma_obj, 1.0);
            if (single <= 0.0) single = 1.0;
            gamma[0] = gamma[1] = gamma[2] = single;
        }
    }
    qwc_calrgb_convert(samples, count, white, matrix, gamma);
}

void qw_pdf_calgray_convert(const uint8_t *gray, uint8_t *rgb, size_t count,
                             QwPdfDocument *document, QwPdfObj *dict) {
    double white[3] = {0.9505, 1.0, 1.089};
    double gamma = 1.0;
    QwPdfObj *white_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "WhitePoint"));
    QwPdfObj *gamma_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Gamma"));

    if (white_obj != NULL && white_obj->kind == QW_PDF_ARRAY &&
        white_obj->value.array.count == 3u) {
        size_t c;
        for (c = 0u; c < 3u; ++c) {
            white[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, white_obj, c), white[c]);
        }
    }
    if (gamma_obj != NULL) {
        gamma = qw_pdf_obj_number(document, gamma_obj, 1.0);
        if (gamma <= 0.0) gamma = 1.0;
    }
    qwc_calgray_convert(gray, rgb, count, white, gamma);
}

#else

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

/* Extracts one Image XObject into a malloc-owned entry.
 * Returns 1 on success, 0 when the stream is not an image, -1 on failure. */

/* ---- Minimal ICC matrix/TRC support (RGB input -> sRGB output) ---- */

static uint32_t qw_pdf_icc_u32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static double qw_pdf_icc_s15(const uint8_t *p) {
    int32_t value = (int32_t)qw_pdf_icc_u32(p);
    return (double)value / 65536.0;
}

static double qw_pdf_icc_clamp(double v) {
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

static int qw_pdf_icc_find_tag(const uint8_t *data, size_t size,
                               const char *signature, const uint8_t **out,
                               size_t *out_size) {
    uint32_t count;
    uint32_t i;
    if (size < 132u) return 0;
    count = qw_pdf_icc_u32(data + 128);
    if (count > 1024u) return 0;
    for (i = 0u; i < count; ++i) {
        size_t at = 132u + (size_t)i * 12u;
        uint32_t offset;
        uint32_t length;
        if (at + 12u > size) return 0;
        if (memcmp(data + at, signature, 4u) != 0) continue;
        offset = qw_pdf_icc_u32(data + at + 4u);
        length = qw_pdf_icc_u32(data + at + 8u);
        if ((size_t)offset + (size_t)length > size) return 0;
        *out = data + offset;
        *out_size = length;
        return 1;
    }
    return 0;
}

static double qw_pdf_icc_curve(const uint8_t *tag, size_t size, double input) {
    uint32_t count;
    if (tag == NULL || size < 12u) return qw_pdf_icc_clamp(input);
    if (memcmp(tag, "curv", 4u) != 0) return qw_pdf_icc_clamp(input);
    count = qw_pdf_icc_u32(tag + 8u);
    if (count == 0u) {
        return qw_pdf_icc_clamp(input);
    }
    if (count == 1u) {
        double gamma;
        if (size < 14u) return qw_pdf_icc_clamp(input);
        gamma = (double)((tag[12] << 8) | tag[13]) / 256.0;
        if (gamma <= 0.0) return qw_pdf_icc_clamp(input);
        return qw_pdf_icc_clamp(pow(qw_pdf_icc_clamp(input), gamma));
    }
    if (size >= 12u + (size_t)count * 2u) {
        double scaled = qw_pdf_icc_clamp(input) * (double)(count - 1u);
        size_t index = (size_t)scaled;
        double frac = scaled - (double)index;
        double a = (double)((tag[12u + index * 2u] << 8) |
                            tag[12u + index * 2u + 1u]) / 65535.0;
        if (index + 1u >= count) return qw_pdf_icc_clamp(a);
        {
            double b = (double)((tag[12u + (index + 1u) * 2u] << 8) |
                                tag[12u + (index + 1u) * 2u + 1u]) / 65535.0;
            return qw_pdf_icc_clamp(a + (b - a) * frac);
        }
    }
    return qw_pdf_icc_clamp(input);
}

static double qw_pdf_icc_srgb_encode(double value) {
    value = qw_pdf_icc_clamp(value);
    if (value <= 0.0031308) return 12.92 * value;
    return 1.055 * pow(value, 1.0 / 2.4) - 0.055;
}


void qw_pdf_icc_convert_rgb(uint8_t *samples, size_t count,
                                   const uint8_t *profile, size_t size) {
    const uint8_t *rx;
    const uint8_t *gx;
    const uint8_t *bx;
    const uint8_t *rt;
    const uint8_t *gt;
    const uint8_t *bt;
    size_t rs;
    size_t gs;
    size_t bs;
    size_t rts;
    size_t gts;
    size_t bts;
    double m[9];
    size_t i;
    /* D50-adapted sRGB destination matrix. */
    static const double to_srgb[9] = {
        3.1338561, -1.6168667, -0.4906146,
        -0.9787684, 1.9161415, 0.0334540,
        0.0719453, -0.2289914, 1.4052427
    };
    if (count == 0u || profile == NULL) return;
    if (!qw_pdf_icc_find_tag(profile, size, "rXYZ", &rx, &rs) ||
        !qw_pdf_icc_find_tag(profile, size, "gXYZ", &gx, &gs) ||
        !qw_pdf_icc_find_tag(profile, size, "bXYZ", &bx, &bs) ||
        !qw_pdf_icc_find_tag(profile, size, "rTRC", &rt, &rts) ||
        !qw_pdf_icc_find_tag(profile, size, "gTRC", &gt, &gts) ||
        !qw_pdf_icc_find_tag(profile, size, "bTRC", &bt, &bts)) {
        return;
    }
    if (rs < 20u || gs < 20u || bs < 20u) return;
    m[0] = qw_pdf_icc_s15(rx + 8u);
    m[1] = qw_pdf_icc_s15(gx + 8u);
    m[2] = qw_pdf_icc_s15(bx + 8u);
    m[3] = qw_pdf_icc_s15(rx + 12u);
    m[4] = qw_pdf_icc_s15(gx + 12u);
    m[5] = qw_pdf_icc_s15(bx + 12u);
    m[6] = qw_pdf_icc_s15(rx + 16u);
    m[7] = qw_pdf_icc_s15(gx + 16u);
    m[8] = qw_pdf_icc_s15(bx + 16u);
    for (i = 0u; i < count; ++i) {
        uint8_t *pixel = samples + i * 3u;
        double r = qw_pdf_icc_curve(rt, rts, (double)pixel[0] / 255.0);
        double g = qw_pdf_icc_curve(gt, gts, (double)pixel[1] / 255.0);
        double b = qw_pdf_icc_curve(bt, bts, (double)pixel[2] / 255.0);
        double x = m[0] * r + m[1] * g + m[2] * b;
        double y = m[3] * r + m[4] * g + m[5] * b;
        double z = m[6] * r + m[7] * g + m[8] * b;
        double sr = to_srgb[0] * x + to_srgb[1] * y + to_srgb[2] * z;
        double sg = to_srgb[3] * x + to_srgb[4] * y + to_srgb[5] * z;
        double sb = to_srgb[6] * x + to_srgb[7] * y + to_srgb[8] * z;
        pixel[0] = (uint8_t)(qw_pdf_icc_srgb_encode(sr) * 255.0 + 0.5);
        pixel[1] = (uint8_t)(qw_pdf_icc_srgb_encode(sg) * 255.0 + 0.5);
        pixel[2] = (uint8_t)(qw_pdf_icc_srgb_encode(sb) * 255.0 + 0.5);
    }
}



static double qw_pdf_lab_inv(double t) {
    double t3 = t * t * t;
    return t3 > 0.008856 ? t3 : (t - 16.0 / 116.0) / 7.787;
}

static uint8_t qw_pdf_lab_srgb(double linear) {
    double encoded;
    if (linear <= 0.0) return 0u;
    if (linear >= 1.0) return 255u;
    encoded = linear <= 0.0031308 ? 12.92 * linear
                                  : 1.055 * pow(linear, 1.0 / 2.4) - 0.055;
    return (uint8_t)(encoded * 255.0 + 0.5);
}

void qw_pdf_lab_to_rgb(double L, double a, double b,
                              const double white[3], uint8_t out[3]) {
    double fy = (L + 16.0) / 116.0;
    double fx = fy + a / 500.0;
    double fz = fy - b / 200.0;
    double x = qw_pdf_lab_inv(fx) * 0.9642;
    double y = (fy * fy * fy > 0.008856
                    ? fy * fy * fy
                    : (fy - 16.0 / 116.0) / 7.787);
    double z = qw_pdf_lab_inv(fz) * 0.8249;
    static const double to_srgb[9] = {
        3.1338561, -1.6168667, -0.4906146,
        -0.9787684, 1.9161415, 0.0334540,
        0.0719453, -0.2289914, 1.4052427
    };
    (void)white; /* ICC-labelled path; this fallback keeps its fixed D65 constants */
    out[0] = qw_pdf_lab_srgb(to_srgb[0] * x + to_srgb[1] * y + to_srgb[2] * z);
    out[1] = qw_pdf_lab_srgb(to_srgb[3] * x + to_srgb[4] * y + to_srgb[5] * z);
    out[2] = qw_pdf_lab_srgb(to_srgb[6] * x + to_srgb[7] * y + to_srgb[8] * z);
}

static uint32_t qw_pdf_icc_cmyk_u32(const uint8_t *data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static int qw_pdf_icc_tag(const uint8_t *profile, size_t size,
                          const char *signature, size_t *out_offset,
                          size_t *out_length) {
    uint32_t count;
    uint32_t i;
    if (profile == NULL || size < 132u) {
        return 0;
    }
    count = qw_pdf_icc_cmyk_u32(profile + 128u);
    if (count > (size - 132u) / 12u) {
        return 0;
    }
    for (i = 0u; i < count; ++i) {
        const uint8_t *entry = profile + 132u + (size_t)i * 12u;
        if (memcmp(entry, signature, 4) == 0) {
            uint32_t offset = qw_pdf_icc_cmyk_u32(entry + 4u);
            uint32_t length = qw_pdf_icc_cmyk_u32(entry + 8u);
            if (offset > size || length > size - offset) {
                return 0;
            }
            *out_offset = offset;
            *out_length = length;
            return 1;
        }
    }
    return 0;
}

static double qw_pdf_icc_table(const uint8_t *table, size_t entries,
                               size_t index, double value) {
    double position;
    size_t base;
    double fraction;
    double low;
    double high;
    if (entries == 0u) {
        return value;
    }
    if (entries == 1u) {
        return (double)(((uint32_t)table[0] << 8) | table[1]) / 65535.0;
    }
    position = value * (double)(entries - 1u);
    if (position < 0.0) position = 0.0;
    if (position > (double)(entries - 1u)) position = (double)(entries - 1u);
    base = (size_t)position;
    if (base >= entries - 1u) {
        base = entries - 2u;
    }
    fraction = position - (double)base;
    low = (double)(((uint32_t)table[(index * entries + base) * 2u] << 8) |
                   table[(index * entries + base) * 2u + 1u]) /
          65535.0;
    high = (double)(((uint32_t)table[(index * entries + base + 1u) * 2u] << 8) |
                    table[(index * entries + base + 1u) * 2u + 1u]) /
           65535.0;
    return low + (high - low) * fraction;
}

static void qw_pdf_icc_xyz_to_rgb(double x, double y, double z, uint8_t out[3]) {
    static const double to_srgb[9] = {
        3.1338561, -1.6168667, -0.4906146,
        -0.9787684, 1.9161415, 0.0334540,
        0.0719453, -0.2289914, 1.4052427
    };
    out[0] = qw_pdf_lab_srgb(to_srgb[0] * x + to_srgb[1] * y + to_srgb[2] * z);
    out[1] = qw_pdf_lab_srgb(to_srgb[3] * x + to_srgb[4] * y + to_srgb[5] * z);
    out[2] = qw_pdf_lab_srgb(to_srgb[6] * x + to_srgb[7] * y + to_srgb[8] * z);
}

/* CMYK -> PCS XYZ through an A2B0 mft2 lookup, then to sRGB. Returns 0 when
 * the profile has no usable A2B0 table. */
static int qw_pdf_icc_pcs_is_lab(const uint8_t *profile, size_t size) {
    return size >= 24u && memcmp(profile + 20u, "Lab ", 4) == 0;
}

static int qw_pdf_icc_convert_cmyk_mft1(uint8_t *cmyk, size_t count,
                                        const uint8_t *profile,
                                        size_t size);

static int qw_pdf_icc_convert_cmyk_mab(uint8_t *cmyk, size_t count,
                                       const uint8_t *profile,
                                       size_t size);
static int qw_pdf_icc_convert_cmyk_mba(uint8_t *cmyk, size_t count,
                                       const uint8_t *profile,
                                       size_t size);
int qw_pdf_icc_convert_cmyk(uint8_t *cmyk, size_t count,
                                   const uint8_t *profile, size_t size) {
    size_t offset = 0u;
    size_t length = 0u;
    const uint8_t *lut;
    size_t in_channels;
    size_t out_channels;
    size_t grid;
    size_t in_entries;
    size_t out_entries;
    const uint8_t *in_tables;
    const uint8_t *clut;
    const uint8_t *out_tables;
    size_t clut_values;
    size_t pixel;

    if (qw_pdf_icc_convert_cmyk_mba(cmyk, count, profile, size)) {
        return 1;
    }
    if (qw_pdf_icc_convert_cmyk_mab(cmyk, count, profile, size)) {
        return 1;
    }
    if (qw_pdf_icc_convert_cmyk_mft1(cmyk, count, profile, size)) {
        return 1;
    }
    if (!qw_pdf_icc_tag(profile, size, "A2B0", &offset, &length)) {
        return 0;
    }
    lut = profile + offset;
    if (length < 52u || memcmp(lut, "mft2", 4) != 0) {
        return 0;
    }
    in_channels = lut[8];
    out_channels = lut[9];
    grid = lut[10];
    in_entries = ((size_t)lut[48] << 8) | lut[49];
    out_entries = ((size_t)lut[50] << 8) | lut[51];
    if (in_channels != 4u || out_channels != 3u || grid < 2u ||
        in_entries < 2u || out_entries < 2u) {
        return 0;
    }
    clut_values = grid * grid * grid * grid * 3u;
    in_tables = lut + 52u;
    clut = in_tables + in_channels * in_entries * 2u;
    out_tables = clut + clut_values * 2u;
    if ((size_t)(out_tables - lut) + out_channels * out_entries * 2u >
        length) {
        return 0;
    }
    for (pixel = 0u; pixel < count; ++pixel) {
        double input[4];
        double base[4];
        double fraction[4];
        size_t low_index[4];
        size_t high_index[4];
        double xyz[3] = {0.0, 0.0, 0.0};
        size_t corner;
        size_t ic;
        size_t oc;
        for (ic = 0u; ic < 4u; ++ic) {
            input[ic] = qw_pdf_icc_table(in_tables, in_entries, ic,
                                         (double)cmyk[pixel * 4u + ic] /
                                             255.0);
            input[ic] *= (double)(grid - 1u);
            base[ic] = floor(input[ic]);
            if (base[ic] > (double)(grid - 2u)) {
                base[ic] = (double)(grid - 2u);
            }
            if (base[ic] < 0.0) base[ic] = 0.0;
            fraction[ic] = input[ic] - base[ic];
            low_index[ic] = (size_t)base[ic];
            high_index[ic] = low_index[ic] + 1u;
        }
        for (corner = 0u; corner < 16u; ++corner) {
            size_t index = 0u;
            double weight = 1.0;
            for (ic = 0u; ic < 4u; ++ic) {
                int use_high = (corner >> ic) & 1;
                size_t coord = use_high ? high_index[ic] : low_index[ic];
                index = index * grid + coord;
                weight *= use_high ? fraction[ic] : (1.0 - fraction[ic]);
            }
            for (oc = 0u; oc < 3u; ++oc) {
                size_t pos = index * 3u + oc;
                uint32_t value =
                    ((uint32_t)clut[pos * 2u] << 8) | clut[pos * 2u + 1u];
                xyz[oc] += weight * (double)value / 65535.0;
            }
        }
        for (oc = 0u; oc < 3u; ++oc) {
            double mapped = qw_pdf_icc_table(out_tables, out_entries, oc,
                                             xyz[oc]);
            xyz[oc] = mapped;
        }
        if (qw_pdf_icc_pcs_is_lab(profile, size)) {
            static const double white[3] = {0.9642, 1.0, 0.8249};
            double L = xyz[0] * 100.0;
            double a = xyz[1] * 255.0 - 128.0;
            double b = xyz[2] * 255.0 - 128.0;
            qw_pdf_lab_to_rgb(L, a, b, white, cmyk + pixel * 3u);
        } else {
            qw_pdf_icc_xyz_to_rgb(xyz[0], xyz[1], xyz[2],
                                  cmyk + pixel * 3u);
        }
    }
    return 1;
}

/* Gray ICC profile: kTRC is either identity (count 0), a gamma (count 1) or a
 * sampled curve. The curve output is PCS luminance, so sRGB encoding is
 * applied once more. Returns 0 when no usable kTRC is present. */
int qw_pdf_icc_convert_gray(uint8_t *gray, size_t count,
                                   const uint8_t *profile, size_t size) {
    size_t offset = 0u;
    size_t length = 0u;
    const uint8_t *curve;
    uint32_t entries;
    double gamma = 1.0;
    size_t i;

    if (!qw_pdf_icc_tag(profile, size, "kTRC", &offset, &length)) {
        return 0;
    }
    curve = profile + offset;
    if (length < 12u || memcmp(curve, "curv", 4) != 0) {
        return 0;
    }
    entries = qw_pdf_icc_cmyk_u32(curve + 8u);
    if (entries == 1u && length >= 14u) {
        gamma = (double)(((uint32_t)curve[12] << 8) | curve[13]) / 256.0;
        if (gamma <= 0.0) gamma = 1.0;
    } else if (entries > 1u && length >= 12u + (size_t)entries * 2u) {
        /* Sampled curve: used below. */
    } else if (entries != 0u) {
        return 0;
    }
    for (i = 0u; i < count; ++i) {
        double t = (double)gray[i] / 255.0;
        double linear;
        if (entries == 0u) {
            linear = t;
        } else if (entries == 1u) {
            linear = pow(t, gamma);
        } else {
            double position = t * (double)(entries - 1u);
            size_t base = (size_t)position;
            double fraction;
            double low;
            double high;
            if (base >= entries - 1u) base = entries - 2u;
            fraction = position - (double)base;
            low = (double)(((uint32_t)curve[12u + base * 2u] << 8) |
                           curve[12u + base * 2u + 1u]) /
                  65535.0;
            high = (double)(((uint32_t)curve[12u + (base + 1u) * 2u] << 8) |
                            curve[12u + (base + 1u) * 2u + 1u]) /
                   65535.0;
            linear = low + (high - low) * fraction;
        }
        gray[i] = qw_pdf_lab_srgb(linear);
    }
    return 1;
}

/* CalRGB: linearise each component with /Gamma, apply /Matrix, normalise the
 * /WhitePoint onto D50 and encode to sRGB. */
void qw_pdf_calrgb_convert(uint8_t *samples, size_t count,
                                  QwPdfDocument *document, QwPdfObj *dict) {
    double white[3] = {0.9505, 1.0, 1.089};
    double matrix[9] = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    double gamma[3] = {1.0, 1.0, 1.0};
    QwPdfObj *white_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "WhitePoint"));
    QwPdfObj *matrix_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Matrix"));
    QwPdfObj *gamma_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Gamma"));
    size_t i;

    if (white_obj != NULL && white_obj->kind == QW_PDF_ARRAY &&
        white_obj->value.array.count == 3u) {
        size_t c;
        for (c = 0u; c < 3u; ++c) {
            white[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, white_obj, c), white[c]);
        }
    }
    if (matrix_obj != NULL && matrix_obj->kind == QW_PDF_ARRAY &&
        matrix_obj->value.array.count == 9u) {
        size_t c;
        for (c = 0u; c < 9u; ++c) {
            matrix[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, matrix_obj, c), 0.0);
        }
    }
    if (gamma_obj != NULL) {
        if (gamma_obj->kind == QW_PDF_ARRAY &&
            gamma_obj->value.array.count == 3u) {
            size_t c;
            for (c = 0u; c < 3u; ++c) {
                gamma[c] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, gamma_obj, c), 1.0);
                if (gamma[c] <= 0.0) gamma[c] = 1.0;
            }
        } else {
            double single = qw_pdf_obj_number(document, gamma_obj, 1.0);
            if (single <= 0.0) single = 1.0;
            gamma[0] = gamma[1] = gamma[2] = single;
        }
    }
    for (i = 0u; i < count; ++i) {
        double linear[3];
        double xyz[3];
        size_t c;
        for (c = 0u; c < 3u; ++c) {
            linear[c] = pow((double)samples[i * 3u + c] / 255.0, gamma[c]);
        }
        for (c = 0u; c < 3u; ++c) {
            xyz[c] = matrix[c * 3u] * linear[0] +
                     matrix[c * 3u + 1u] * linear[1] +
                     matrix[c * 3u + 2u] * linear[2];
        }
        xyz[0] *= 0.9642 / (white[0] > 0.0 ? white[0] : 0.9642);
        xyz[1] *= 1.0 / (white[1] > 0.0 ? white[1] : 1.0);
        xyz[2] *= 0.8249 / (white[2] > 0.0 ? white[2] : 0.8249);
        qw_pdf_icc_xyz_to_rgb(xyz[0], xyz[1], xyz[2], samples + i * 3u);
    }
}

/* CalGray: linearise with /Gamma, treat Y as luminance and derive X/Z from
 * the /WhitePoint chromaticity, then normalise onto D50 and encode to sRGB. */
void qw_pdf_calgray_convert(const uint8_t *gray, uint8_t *rgb,
                                   size_t count,
                                   QwPdfDocument *document, QwPdfObj *dict) {
    double white[3] = {0.9505, 1.0, 1.089};
    double gamma = 1.0;
    QwPdfObj *white_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "WhitePoint"));
    QwPdfObj *gamma_obj = qw_pdf_resolve(
        document, qw_pdf_dict_get(document, dict, "Gamma"));
    size_t i;

    if (white_obj != NULL && white_obj->kind == QW_PDF_ARRAY &&
        white_obj->value.array.count == 3u) {
        size_t c;
        for (c = 0u; c < 3u; ++c) {
            white[c] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, white_obj, c), white[c]);
        }
    }
    if (gamma_obj != NULL) {
        gamma = qw_pdf_obj_number(document, gamma_obj, 1.0);
        if (gamma <= 0.0) gamma = 1.0;
    }
    for (i = 0u; i < count; ++i) {
        double y = pow((double)gray[i] / 255.0, gamma);
        double wy = white[1] > 0.0 ? white[1] : 1.0;
        double xyz[3];
        xyz[0] = 0.9642 * y / wy;
        xyz[1] = y / wy;
        xyz[2] = 0.8249 * y / wy;
        qw_pdf_icc_xyz_to_rgb(xyz[0], xyz[1], xyz[2], rgb + i * 3u);
    }
}

/* CMYK -> PCS through an A2B0 mft1 (8-bit CLUT, no tables). */
static int qw_pdf_icc_convert_cmyk_mft1(uint8_t *cmyk, size_t count,
                                        const uint8_t *profile,
                                        size_t size) {
    size_t offset = 0u;
    size_t length = 0u;
    const uint8_t *lut;
    size_t in_channels;
    size_t out_channels;
    size_t grid;
    const uint8_t *clut;
    size_t clut_values;
    size_t pixel;

    if (!qw_pdf_icc_tag(profile, size, "A2B0", &offset, &length)) {
        return 0;
    }
    lut = profile + offset;
    if (length < 48u || memcmp(lut, "mft1", 4) != 0) {
        return 0;
    }
    in_channels = lut[8];
    out_channels = lut[9];
    grid = lut[10];
    if (in_channels != 4u || out_channels != 3u || grid < 2u) {
        return 0;
    }
    clut_values = grid * grid * grid * grid * 3u;
    clut = lut + 48u;
    if ((size_t)(clut - lut) + clut_values > length) {
        return 0;
    }
    for (pixel = 0u; pixel < count; ++pixel) {
        size_t low_index[4];
        size_t high_index[4];
        double fraction[4];
        double xyz[3] = {0.0, 0.0, 0.0};
        size_t corner;
        size_t ic;
        size_t oc;
        for (ic = 0u; ic < 4u; ++ic) {
            double scaled = (double)cmyk[pixel * 4u + ic] / 255.0 *
                            (double)(grid - 1u);
            double base = floor(scaled);
            if (base > (double)(grid - 2u)) base = (double)(grid - 2u);
            if (base < 0.0) base = 0.0;
            low_index[ic] = (size_t)base;
            high_index[ic] = low_index[ic] + 1u;
            fraction[ic] = scaled - base;
        }
        for (corner = 0u; corner < 16u; ++corner) {
            size_t index = 0u;
            double weight = 1.0;
            for (ic = 0u; ic < 4u; ++ic) {
                int use_high = (corner >> ic) & 1;
                size_t coord = use_high ? high_index[ic] : low_index[ic];
                index = index * grid + coord;
                weight *= use_high ? fraction[ic] : (1.0 - fraction[ic]);
            }
            for (oc = 0u; oc < 3u; ++oc) {
                xyz[oc] += weight *
                           ((double)clut[index * 3u + oc] / 255.0);
            }
        }
        if (qw_pdf_icc_pcs_is_lab(profile, size)) {
            static const double white[3] = {0.9642, 1.0, 0.8249};
            qw_pdf_lab_to_rgb(xyz[0] * 100.0, xyz[1] * 255.0 - 128.0,
                              xyz[2] * 255.0 - 128.0, white,
                              cmyk + pixel * 3u);
        } else {
            qw_pdf_icc_xyz_to_rgb(xyz[0], xyz[1], xyz[2],
                                  cmyk + pixel * 3u);
        }
    }
    return 1;
}

static double qw_pdf_icc_curve16(const uint8_t *curve, size_t available,
                               double value) {
    uint32_t entries;
    if (curve == NULL || available < 12u) {
        return value;
    }
    if (memcmp(curve, "curv", 4) != 0) {
        return value;
    }
    entries = qw_pdf_icc_cmyk_u32(curve + 8u);
    if (entries == 0u) {
        return value;
    }
    if (entries == 1u && available >= 14u) {
        double gamma = (double)(((uint32_t)curve[12] << 8) | curve[13]) / 256.0;
        return gamma > 0.0 ? pow(value, gamma) : value;
    }
    if ((size_t)entries * 2u + 12u > available) {
        return value;
    }
    {
        double position = value * (double)(entries - 1u);
        size_t base = (size_t)position;
        double fraction;
        double low;
        double high;
        if (base >= entries - 1u) base = entries - 2u;
        fraction = position - (double)base;
        low = (double)(((uint32_t)curve[12u + base * 2u] << 8) |
                       curve[12u + base * 2u + 1u]) /
              65535.0;
        high = (double)(((uint32_t)curve[12u + (base + 1u) * 2u] << 8) |
                        curve[12u + (base + 1u) * 2u + 1u]) /
               65535.0;
        return low + (high - low) * fraction;
    }
}

/* RGB -> PCS through a 3-input mAB tag. Supports the A curves, the 3D CLUT,
 * the M curves, the optional 3x3 matrix and the B curves, i.e. the full
 * lut16Type pipeline for three-component device spaces. */
int qw_pdf_icc_convert_rgb_mab(uint8_t *rgb, size_t count,
                                      const uint8_t *profile, size_t size) {
    size_t offset;
    size_t length;
    const uint8_t *lut;
    size_t in_channels;
    size_t out_channels;
    uint32_t b_offset;
    uint32_t matrix_offset;
    uint32_t m_offset;
    uint32_t clut_offset;
    uint32_t a_offset;
    const uint8_t *clut;
    uint8_t grid[3];
    const uint8_t *values;
    const uint8_t *a_curve[3] = {NULL, NULL, NULL};
    const uint8_t *m_curve[3] = {NULL, NULL, NULL};
    const uint8_t *b_curve[3] = {NULL, NULL, NULL};
    size_t a_available[3] = {0u, 0u, 0u};
    size_t m_available[3] = {0u, 0u, 0u};
    size_t b_available[3] = {0u, 0u, 0u};
    double matrix[9];
    size_t c;
    size_t pixel;

    if (rgb == NULL || count == 0u || profile == NULL) return 0;
    if (!qw_pdf_icc_tag(profile, size, "A2B0", &offset, &length)) return 0;
    lut = profile + offset;
    if (length < 32u || memcmp(lut, "mAB ", 4) != 0) return 0;
    in_channels = lut[8];
    out_channels = lut[9];
    if (in_channels != 3u || out_channels != 3u) return 0;
    b_offset = qw_pdf_icc_cmyk_u32(lut + 12u);
    matrix_offset = qw_pdf_icc_cmyk_u32(lut + 16u);
    m_offset = qw_pdf_icc_cmyk_u32(lut + 20u);
    clut_offset = qw_pdf_icc_cmyk_u32(lut + 24u);
    a_offset = qw_pdf_icc_cmyk_u32(lut + 28u);
    if (clut_offset == 0u) return 0;
    if (matrix_offset != 0u && qw_pdf_icc_pcs_is_lab(profile, size)) {
        return 0;
    }
    for (c = 0u; c < 3u; ++c) {
        if (b_offset != 0u) {
            uint32_t curve_offset =
                qw_pdf_icc_cmyk_u32(lut + b_offset + c * 4u);
            if (curve_offset != 0u) {
                if ((size_t)curve_offset + 12u > length) return 0;
                b_curve[c] = lut + curve_offset;
                b_available[c] = length - curve_offset;
            }
        }
        if (m_offset != 0u) {
            uint32_t curve_offset =
                qw_pdf_icc_cmyk_u32(lut + m_offset + c * 4u);
            if (curve_offset != 0u) {
                if ((size_t)curve_offset + 12u > length) return 0;
                m_curve[c] = lut + curve_offset;
                m_available[c] = length - curve_offset;
            }
        }
        if (a_offset != 0u) {
            uint32_t curve_offset =
                qw_pdf_icc_cmyk_u32(lut + a_offset + c * 4u);
            if (curve_offset != 0u) {
                if ((size_t)curve_offset + 12u > length) return 0;
                a_curve[c] = lut + curve_offset;
                a_available[c] = length - curve_offset;
            }
        }
    }
    for (c = 0u; c < 9u; ++c) matrix[c] = 0.0;
    matrix[0] = 1.0;
    matrix[4] = 1.0;
    matrix[8] = 1.0;
    if (matrix_offset != 0u) {
        size_t k;
        if ((size_t)matrix_offset + 36u > length) return 0;
        for (k = 0u; k < 9u; ++k) {
            matrix[k] = qw_pdf_icc_s15(lut + matrix_offset + k * 4u);
        }
    }
    clut = lut + clut_offset;
    grid[0] = clut[0];
    grid[1] = clut[1];
    grid[2] = clut[2];
    if (grid[0] < 2u || grid[1] < 2u || grid[2] < 2u) return 0;
    if (clut[3] != 2u) return 0;
    values = clut + 4u;
    if ((size_t)(values - lut) + (size_t)grid[0] * grid[1] * grid[2] * 3u * 2u >
        length) {
        return 0;
    }
    for (pixel = 0u; pixel < count; ++pixel) {
        double scaled[3];
        size_t low[3];
        size_t high[3];
        double fraction[3];
        double pcs[3] = {0.0, 0.0, 0.0};
        double xyz[3];
        size_t corner;
        for (c = 0u; c < 3u; ++c) {
            double sample = (double)rgb[pixel * 3u + c] / 255.0;
            double base;
            if (a_curve[c] != NULL) {
                sample = qw_pdf_icc_curve16(a_curve[c], a_available[c],
                                            sample);
            }
            scaled[c] = sample * (double)(grid[c] - 1u);
            base = floor(scaled[c]);
            if (base > (double)(grid[c] - 2u)) base = (double)(grid[c] - 2u);
            if (base < 0.0) base = 0.0;
            low[c] = (size_t)base;
            high[c] = low[c] + 1u;
            fraction[c] = scaled[c] - base;
        }
        for (corner = 0u; corner < 8u; ++corner) {
            size_t index = 0u;
            double weight = 1.0;
            for (c = 0u; c < 3u; ++c) {
                int use_high = (corner >> c) & 1;
                size_t coord = use_high ? high[c] : low[c];
                index = index * (size_t)grid[c] + coord;
                weight *= use_high ? fraction[c] : (1.0 - fraction[c]);
            }
            for (c = 0u; c < 3u; ++c) {
                size_t pos = index * 3u + c;
                uint32_t value =
                    ((uint32_t)values[pos * 2u] << 8) | values[pos * 2u + 1u];
                pcs[c] += weight * (double)value / 65535.0;
            }
        }
        for (c = 0u; c < 3u; ++c) {
            if (m_curve[c] != NULL) {
                pcs[c] = qw_pdf_icc_curve16(m_curve[c], m_available[c],
                                            pcs[c]);
            }
        }
        xyz[0] = matrix[0] * pcs[0] + matrix[1] * pcs[1] + matrix[2] * pcs[2];
        xyz[1] = matrix[3] * pcs[0] + matrix[4] * pcs[1] + matrix[5] * pcs[2];
        xyz[2] = matrix[6] * pcs[0] + matrix[7] * pcs[1] + matrix[8] * pcs[2];
        for (c = 0u; c < 3u; ++c) {
            if (b_curve[c] != NULL) {
                xyz[c] = qw_pdf_icc_curve16(b_curve[c], b_available[c],
                                            xyz[c]);
            }
        }
        if (qw_pdf_icc_pcs_is_lab(profile, size)) {
            static const double white[3] = {0.9642, 1.0, 0.8249};
            qw_pdf_lab_to_rgb(xyz[0] * 100.0, xyz[1] * 255.0 - 128.0,
                              xyz[2] * 255.0 - 128.0, white,
                              rgb + pixel * 3u);
        } else {
            qw_pdf_icc_xyz_to_rgb(xyz[0], xyz[1], xyz[2],
                                  rgb + pixel * 3u);
        }
    }
    return 1;
}

/* CMYK -> PCS through an A2B0 mAB (lut16Type) tag. Only the B curves plus the
 * CLUT are honoured; profiles that need A/M curves or a matrix are left to the
 * fallback path. */
static int qw_pdf_icc_convert_cmyk_mab(uint8_t *cmyk, size_t count,
                                       const uint8_t *profile, size_t size) {
    size_t offset = 0u;
    size_t length = 0u;
    const uint8_t *lut;
    size_t in_channels;
    size_t out_channels;
    uint32_t b_offset;
    uint32_t matrix_offset;
    uint32_t m_offset;
    uint32_t clut_offset;
    uint32_t a_offset;
    const uint8_t *clut;
    uint8_t grid[4];
    uint8_t precision;
    const uint8_t *values;
    size_t clut_values;
    size_t pixel;
    const uint8_t *b_curve[3] = {NULL, NULL, NULL};
    size_t b_available[3] = {0u, 0u, 0u};
    const uint8_t *a_curve[4] = {NULL, NULL, NULL, NULL};
    size_t a_available[4] = {0u, 0u, 0u, 0u};
    const uint8_t *m_curve[3] = {NULL, NULL, NULL};
    size_t m_available[3] = {0u, 0u, 0u};

    if (!qw_pdf_icc_tag(profile, size, "A2B0", &offset, &length)) {
        return 0;
    }
    lut = profile + offset;
    if (length < 32u || memcmp(lut, "mAB ", 4) != 0) {
        return 0;
    }
    in_channels = lut[8];
    out_channels = lut[9];
    b_offset = qw_pdf_icc_cmyk_u32(lut + 12u);
    matrix_offset = qw_pdf_icc_cmyk_u32(lut + 16u);
    m_offset = qw_pdf_icc_cmyk_u32(lut + 20u);
    clut_offset = qw_pdf_icc_cmyk_u32(lut + 24u);
    a_offset = qw_pdf_icc_cmyk_u32(lut + 28u);
    if (in_channels != 4u || out_channels != 3u || clut_offset == 0u ||
        matrix_offset != 0u) {
        return 0;
    }
    if (m_offset != 0u) {
        size_t c;
        if ((size_t)m_offset + out_channels * 4u > length) {
            return 0;
        }
        for (c = 0u; c < out_channels; ++c) {
            uint32_t curve_offset =
                qw_pdf_icc_cmyk_u32(lut + m_offset + c * 4u);
            if (curve_offset == 0u) {
                continue;
            }
            if ((size_t)curve_offset + 12u > length) {
                return 0;
            }
            m_curve[c] = lut + curve_offset;
            m_available[c] = length - curve_offset;
        }
    }
    if (a_offset != 0u) {
        size_t c;
        if ((size_t)a_offset + 4u * 4u > length) {
            return 0;
        }
        for (c = 0u; c < 4u; ++c) {
            uint32_t curve_offset = qw_pdf_icc_cmyk_u32(lut + a_offset + c * 4u);
            if (curve_offset == 0u) {
                continue;
            }
            if ((size_t)curve_offset + 12u > length) {
                return 0;
            }
            a_curve[c] = lut + curve_offset;
            a_available[c] = length - curve_offset;
        }
    }
    if ((size_t)b_offset + 12u * out_channels > length ||
        (size_t)clut_offset + 5u > length) {
        return 0;
    }
    if (b_offset != 0u) {
        for (size_t c = 0u; c < out_channels; ++c) {
            uint32_t curve_offset =
                qw_pdf_icc_cmyk_u32(lut + b_offset + c * 4u);
            if (curve_offset == 0u) {
                continue;
            }
            if ((size_t)curve_offset + 12u > length) {
                return 0;
            }
            b_curve[c] = lut + curve_offset;
            b_available[c] = length - curve_offset;
        }
    }
    clut = lut + clut_offset;
    memcpy(grid, clut, 4u);
    if (grid[0] < 2u || grid[1] < 2u || grid[2] < 2u || grid[3] < 2u) {
        return 0;
    }
    precision = clut[4];
    if (precision != 2u) {
        return 0;
    }
    values = clut + 5u;
    clut_values = (size_t)grid[0] * grid[1] * grid[2] * grid[3] * 3u;
    if ((size_t)(values - lut) + clut_values * 2u > length) {
        return 0;
    }
    for (pixel = 0u; pixel < count; ++pixel) {
        size_t low_index[4];
        size_t high_index[4];
        double fraction[4];
        double pcs[3] = {0.0, 0.0, 0.0};
        size_t corner;
        size_t c;
        size_t oc;
        for (c = 0u; c < 4u; ++c) {
            double sample = (double)cmyk[pixel * 4u + c] / 255.0;
            double scaled;
            double base;
            if (a_curve[c] != NULL) {
                sample = qw_pdf_icc_curve16(a_curve[c], a_available[c],
                                           sample);
            }
            scaled = sample * (double)(grid[c] - 1u);
            base = floor(scaled);
            if (base > (double)(grid[c] - 2u)) base = (double)(grid[c] - 2u);
            if (base < 0.0) base = 0.0;
            low_index[c] = (size_t)base;
            high_index[c] = low_index[c] + 1u;
            fraction[c] = scaled - base;
        }
        for (corner = 0u; corner < 16u; ++corner) {
            size_t index = 0u;
            double weight = 1.0;
            for (c = 0u; c < 4u; ++c) {
                int use_high = (corner >> c) & 1;
                size_t coord = use_high ? high_index[c] : low_index[c];
                index = index * (size_t)grid[c] + coord;
                weight *= use_high ? fraction[c] : (1.0 - fraction[c]);
            }
            for (oc = 0u; oc < 3u; ++oc) {
                size_t pos = (index * 3u + oc) * 2u;
                uint32_t raw = ((uint32_t)values[pos] << 8) | values[pos + 1u];
                pcs[oc] += weight * (double)raw / 65535.0;
            }
        }
        for (oc = 0u; oc < 3u; ++oc) {
            if (m_curve[oc] != NULL) {
                pcs[oc] = qw_pdf_icc_curve16(m_curve[oc], m_available[oc],
                                             pcs[oc]);
            }
            pcs[oc] = qw_pdf_icc_curve16(b_curve[oc], b_available[oc], pcs[oc]);
            if (pcs[oc] < 0.0) pcs[oc] = 0.0;
            if (pcs[oc] > 1.0) pcs[oc] = 1.0;
        }
        if (qw_pdf_icc_pcs_is_lab(profile, size)) {
            static const double white[3] = {0.9642, 1.0, 0.8249};
            qw_pdf_lab_to_rgb(pcs[0] * 100.0, pcs[1] * 255.0 - 128.0,
                              pcs[2] * 255.0 - 128.0, white,
                              cmyk + pixel * 3u);
        } else {
            qw_pdf_icc_xyz_to_rgb(pcs[0], pcs[1], pcs[2],
                                  cmyk + pixel * 3u);
        }
    }
    return 1;
}

/* CMYK -> PCS through an A2B0 mBA (lut8Type) tag: optional 256-entry B
 * tables plus an 8-bit CLUT. A/M curves and the matrix are not applied. */
static int qw_pdf_icc_convert_cmyk_mba(uint8_t *cmyk, size_t count,
                                       const uint8_t *profile, size_t size) {
    size_t offset = 0u;
    size_t length = 0u;
    const uint8_t *lut;
    size_t in_channels;
    size_t out_channels;
    uint32_t b_offset;
    uint32_t matrix_offset;
    uint32_t m_offset;
    uint32_t clut_offset;
    uint32_t a_offset;
    const uint8_t *b_table[3] = {NULL, NULL, NULL};
    const uint8_t *m_table[3] = {NULL, NULL, NULL};
    const uint8_t *a_table[4] = {NULL, NULL, NULL, NULL};
    const uint8_t *clut;
    uint8_t grid[4];
    const uint8_t *values;
    size_t clut_values;
    size_t pixel;

    if (!qw_pdf_icc_tag(profile, size, "A2B0", &offset, &length)) {
        return 0;
    }
    lut = profile + offset;
    if (length < 32u || memcmp(lut, "mBA ", 4) != 0) {
        return 0;
    }
    in_channels = lut[8];
    out_channels = lut[9];
    b_offset = qw_pdf_icc_cmyk_u32(lut + 12u);
    matrix_offset = qw_pdf_icc_cmyk_u32(lut + 16u);
    m_offset = qw_pdf_icc_cmyk_u32(lut + 20u);
    clut_offset = qw_pdf_icc_cmyk_u32(lut + 24u);
    a_offset = qw_pdf_icc_cmyk_u32(lut + 28u);
    if (in_channels != 4u || out_channels != 3u || clut_offset == 0u ||
        matrix_offset != 0u) {
        return 0;
    }
    if (a_offset != 0u) {
        size_t c;
        if ((size_t)a_offset + 4u * 4u > length) {
            return 0;
        }
        for (c = 0u; c < 4u; ++c) {
            uint32_t table_offset =
                qw_pdf_icc_cmyk_u32(lut + a_offset + c * 4u);
            if (table_offset == 0u) {
                continue;
            }
            if ((size_t)table_offset + 256u > length) {
                return 0;
            }
            a_table[c] = lut + table_offset;
        }
    }
    if (m_offset != 0u) {
        size_t c;
        if ((size_t)m_offset + out_channels * 4u > length) {
            return 0;
        }
        for (c = 0u; c < out_channels; ++c) {
            uint32_t table_offset =
                qw_pdf_icc_cmyk_u32(lut + m_offset + c * 4u);
            if (table_offset == 0u) {
                continue;
            }
            if ((size_t)table_offset + 256u > length) {
                return 0;
            }
            m_table[c] = lut + table_offset;
        }
    }
    if ((size_t)clut_offset + 17u > length) {
        return 0;
    }
    if (b_offset != 0u) {
        size_t c;
        if ((size_t)b_offset + out_channels * 4u > length) {
            return 0;
        }
        for (c = 0u; c < out_channels; ++c) {
            uint32_t table_offset =
                qw_pdf_icc_cmyk_u32(lut + b_offset + c * 4u);
            if (table_offset == 0u) {
                continue;
            }
            if ((size_t)table_offset + 256u > length) {
                return 0;
            }
            b_table[c] = lut + table_offset;
        }
    }
    clut = lut + clut_offset;
    memcpy(grid, clut, 4u);
    if (grid[0] < 2u || grid[1] < 2u || grid[2] < 2u || grid[3] < 2u) {
        return 0;
    }
    if (clut[4] != 0u) {
        return 0;
    }
    values = clut + 5u;
    clut_values = (size_t)grid[0] * grid[1] * grid[2] * grid[3] * 3u;
    if ((size_t)(values - lut) + clut_values > length) {
        return 0;
    }
    for (pixel = 0u; pixel < count; ++pixel) {
        size_t low_index[4];
        size_t high_index[4];
        double fraction[4];
        double pcs[3] = {0.0, 0.0, 0.0};
        size_t corner;
        size_t c;
        size_t oc;
        for (c = 0u; c < 4u; ++c) {
            double sample = (double)cmyk[pixel * 4u + c] / 255.0;
            if (a_table[c] != NULL) {
                sample = (double)a_table[c][cmyk[pixel * 4u + c]] / 255.0;
            }
            {
                double scaled = sample * (double)(grid[c] - 1u);
                double base = floor(scaled);
                if (base > (double)(grid[c] - 2u)) {
                    base = (double)(grid[c] - 2u);
                }
                if (base < 0.0) base = 0.0;
                low_index[c] = (size_t)base;
                high_index[c] = low_index[c] + 1u;
                fraction[c] = scaled - base;
            }
        }
        for (corner = 0u; corner < 16u; ++corner) {
            size_t index = 0u;
            double weight = 1.0;
            for (c = 0u; c < 4u; ++c) {
                int use_high = (corner >> c) & 1;
                size_t coord = use_high ? high_index[c] : low_index[c];
                index = index * (size_t)grid[c] + coord;
                weight *= use_high ? fraction[c] : (1.0 - fraction[c]);
            }
            for (oc = 0u; oc < 3u; ++oc) {
                pcs[oc] += weight *
                           ((double)values[index * 3u + oc] / 255.0);
            }
        }
        for (oc = 0u; oc < 3u; ++oc) {
            if (m_table[oc] != NULL) {
                size_t index = (size_t)(pcs[oc] * 255.0);
                if (index > 255u) index = 255u;
                pcs[oc] = (double)m_table[oc][index] / 255.0;
            }
            if (b_table[oc] != NULL) {
                size_t index = (size_t)(pcs[oc] * 255.0);
                if (index > 255u) index = 255u;
                pcs[oc] = (double)b_table[oc][index] / 255.0;
            }
        }
        if (qw_pdf_icc_pcs_is_lab(profile, size)) {
            static const double white[3] = {0.9642, 1.0, 0.8249};
            qw_pdf_lab_to_rgb(pcs[0] * 100.0, pcs[1] * 255.0 - 128.0,
                              pcs[2] * 255.0 - 128.0, white,
                              cmyk + pixel * 3u);
        } else {
            qw_pdf_icc_xyz_to_rgb(pcs[0], pcs[1], pcs[2],
                                  cmyk + pixel * 3u);
        }
    }
    return 1;
}

#endif /* QUIREWISE_PDF_USE_COLOR */
