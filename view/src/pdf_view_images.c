/*
 * PDF view images: image XObject decoding, /SMask soft masks and inline images.
 *
 * Payloads are returned either still codec-encoded or as decoded samples after
 * colour conversion in pdf_view_color.c; the view snapshot owns every buffer
 * and releases it through qw_pdf_view_image_free().
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static const char *qw_pdf_view_image_media_type(const char *filter) {
    if (filter == NULL) {
        return "application/octet-stream";
    }
    if (strcmp(filter, "DCTDecode") == 0) {
        return "image/jpeg";
    }
    if (strcmp(filter, "JPXDecode") == 0) {
        return "image/jp2";
    }
    if (strcmp(filter, "CCITTFaxDecode") == 0) {
        return "image/ccitt";
    }
    if (strcmp(filter, "JBIG2Decode") == 0) {
        return "image/jbig2";
    }
    return NULL;
}

static int qw_pdf_view_is_image_codec(const char *filter) {
    if (filter == NULL) return 0;
    return strcmp(filter, "DCTDecode") == 0 ||
           strcmp(filter, "JPXDecode") == 0 ||
           strcmp(filter, "CCITTFaxDecode") == 0 ||
           strcmp(filter, "JBIG2Decode") == 0;
}

static size_t qw_pdf_view_filter_count(QwPdfDocument *document,
                                       QwPdfObj *filter_object) {
    size_t count = 0u;

    filter_object = qw_pdf_resolve(document, filter_object);
    if (filter_object == NULL) {
        return 0u;
    }
    if (filter_object->kind == QW_PDF_ARRAY) {
        count = filter_object->value.array.count;
    } else if (filter_object->kind == QW_PDF_NAME) {
        count = 1u;
    }
    return count;
}

static QwPdfObj *qw_pdf_view_filter_at(QwPdfDocument *document,
                                       QwPdfObj *filter_object, size_t index) {
    filter_object = qw_pdf_resolve(document, filter_object);
    if (filter_object == NULL) {
        return NULL;
    }
    if (filter_object->kind == QW_PDF_ARRAY) {
        return qw_pdf_array_get(document, filter_object, index);
    }
    return index == 0u ? filter_object : NULL;
}

static void qw_pdf_view_images_free_items(QwPdfViewImage *items,
                                          size_t count) {
    size_t i;

    if (items == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        qw_pdf_view_image_free(&items[i]);
    }
    free(items);
}

static int qw_pdf_view_image_from_stream(QwPdfDocument *document,
                                         const char *name, QwPdfObj *stream,
                                         QwPdfPurpose purpose, int legacy_oc,
                                         QwPdfViewImage *out) {
    QwPdfObj *subtype;
    QwPdfObj *filter_object;
    QwPdfObj *width_object;
    QwPdfObj *height_object;
    QwPdfObj *bits_object;
    QwPdfObj *color_object;
    const char *subtype_name;
    const char *color_name;
    const char *codec = NULL;
    size_t filter_count;
    size_t codec_index = 0u;
    size_t general_filters = 0u;
    QwBuffer buffer;
    QwError error;
    const uint8_t *payload = NULL;
    size_t payload_size = 0u;
    uint8_t *copy;
    QwStatus status;

    if (document == NULL || stream == NULL || stream->kind != QW_PDF_STREAM ||
        out == NULL) {
        return 0;
    }
    subtype = qw_pdf_stream_dict_get(document, stream, "Subtype");
    subtype_name = qw_pdf_obj_name(document, subtype);
    if (subtype_name == NULL || strcmp(subtype_name, "Image") != 0) {
        return 0;
    }
    filter_object = qw_pdf_stream_dict_get(document, stream, "Filter");
    filter_count = qw_pdf_view_filter_count(document, filter_object);
    for (size_t f = 0u; f < filter_count; ++f) {
        const char *filter_name = qw_pdf_obj_name(
            document, qw_pdf_view_filter_at(document, filter_object, f));
        if (qw_pdf_view_is_image_codec(filter_name)) {
            codec = qw_pdf_view_image_media_type(filter_name);
            codec_index = f;
            break;
        }
    }
    general_filters = codec != NULL ? codec_index : filter_count;

    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (codec != NULL && general_filters == 0u) {
        payload = qw_pdf_stream_raw(document, stream, &payload_size);
        if (payload == NULL) {
            payload_size = 0u;
        }
        status = QW_STATUS_OK;
    } else if (codec != NULL) {
        status = qw_pdf_stream_decode_partial(document, stream, general_filters,
                                              &buffer, &error);
        payload = buffer.data;
        payload_size = buffer.size;
    } else {
        status = qw_pdf_stream_decode(document, stream, &buffer, &error);
        payload = buffer.data;
        payload_size = buffer.size;
    }
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return -1;
    }
    if (payload_size == 0u || payload == NULL) {
        qw_buffer_free(&buffer);
        return 0;
    }
    copy = (uint8_t *)malloc(payload_size);
    if (copy == NULL) {
        qw_buffer_free(&buffer);
        return -1;
    }
    memcpy(copy, payload, payload_size);
    qw_buffer_free(&buffer);

    memset(out, 0, sizeof(*out));
    out->name = qw_pdf_view_strdup(name);
    out->media_type =
        qw_pdf_view_strdup(codec != NULL ? codec : "application/octet-stream");
    out->is_encoded = codec != NULL ? 1 : 0;
    width_object = qw_pdf_stream_dict_get(document, stream, "Width");
    height_object = qw_pdf_stream_dict_get(document, stream, "Height");
    bits_object = qw_pdf_stream_dict_get(document, stream, "BitsPerComponent");
    color_object = qw_pdf_stream_dict_get(document, stream, "ColorSpace");
    out->width = (uint32_t)qw_pdf_obj_int(document, width_object, 0);
    out->height = (uint32_t)qw_pdf_obj_int(document, height_object, 0);
    out->bits_per_component = (int)qw_pdf_obj_int(document, bits_object, 8);
    color_object = qw_pdf_resolve(document, color_object);
    int expanded_indexed = 0;
    if (color_object != NULL && color_object->kind == QW_PDF_ARRAY) {
        QwPdfObj *space_array = color_object;
        QwPdfObj *head = qw_pdf_resolve(
            document, qw_pdf_array_get(document, space_array, 0u));
        color_name = qw_pdf_obj_name(document, head);
        if (color_name != NULL && strcmp(color_name, "Indexed") == 0) {
            QwPdfObj *base = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 1u));
            QwPdfObj *lookup = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 3u));
            const char *base_name = NULL;
            int base_components = 1;
            if (base != NULL && base->kind == QW_PDF_ARRAY) {
                base_name = qw_pdf_obj_name(
                    document, qw_pdf_array_get(document, base, 0u));
            } else if (base != NULL) {
                base_name = qw_pdf_obj_name(document, base);
            }
            if (base_name != NULL &&
                (strcmp(base_name, "DeviceRGB") == 0 ||
                 strcmp(base_name, "CalRGB") == 0)) {
                base_components = 3;
            } else if (base_name != NULL &&
                       strcmp(base_name, "DeviceCMYK") == 0) {
                base_components = 4;
            } else if (base_name != NULL && strcmp(base_name, "ICCBased") == 0) {
                QwPdfObj *profile = qw_pdf_resolve(
                    document, qw_pdf_array_get(document, base, 1u));
                long long n = qw_pdf_obj_int(
                    document, qw_pdf_stream_dict_get(document, profile, "N"), 0);
                if (n == 3 || n == 4) base_components = (int)n;
            }
            {
                uint8_t *palette = NULL;
                size_t palette_size = 0u;
                QwBuffer palette_buffer;
                int palette_from_stream = 0;
                qw_buffer_init(&palette_buffer);
                if (lookup != NULL && lookup->kind == QW_PDF_STRING) {
                    palette = lookup->value.string.data;
                    palette_size = lookup->value.string.size;
                } else if (lookup != NULL && lookup->kind == QW_PDF_STREAM) {
                    QwError palette_error;
                    qw_error_clear(&palette_error);
                    if (qw_pdf_stream_decode(document, lookup,
                                             &palette_buffer,
                                             &palette_error) == QW_STATUS_OK) {
                        palette = palette_buffer.data;
                        palette_size = palette_buffer.size;
                        palette_from_stream = 1;
                    }
                }
                if (palette != NULL && !out->is_encoded && out->width > 0u &&
                    out->height > 0u && out->width <= SIZE_MAX / out->height / 3u &&
                    (out->bits_per_component == 8 || out->bits_per_component == 4 ||
                     out->bits_per_component == 2 || out->bits_per_component == 1)) {
                    size_t count = (size_t)out->width * out->height;
                    uint8_t *rgb = (uint8_t *)calloc(count, 3u);
                    int bits = out->bits_per_component;
                    size_t per_byte = 8u / (size_t)bits;
                    size_t stride = (out->width - 1u) / per_byte + 1u;
                    unsigned max_sample = (1u << bits) - 1u;
                    QwPdfObj *decode = qw_pdf_resolve(
                        document, qw_pdf_stream_dict_get(document, stream, "Decode"));
                    double low = 0.0, high = (double)max_sample;
                    long long hival = qw_pdf_obj_int(
                        document, qw_pdf_array_get(document, space_array, 2u), 255);
                    size_t i;
                    if (hival < 0 || hival > 255) hival = 255;
                    if (decode != NULL && decode->kind == QW_PDF_ARRAY &&
                        decode->value.array.count == 2u) {
                        low = qw_pdf_obj_number(
                            document, qw_pdf_array_get(document, decode, 0u), low);
                        high = qw_pdf_obj_number(
                            document, qw_pdf_array_get(document, decode, 1u), high);
                    }
                    if (rgb == NULL) {
                        if (palette_from_stream) qw_buffer_free(
                            &palette_buffer);
                        free(copy);
                        return -1;
                    }
                    for (i = 0u; i < count; ++i) {
                        size_t x = i % out->width;
                        size_t pos = (i / out->width) * stride + x / per_byte;
                        size_t shift = 8u - (size_t)bits * (x % per_byte + 1u);
                        size_t index;
                        double value;
                        if (pos >= payload_size) break;
                        /* Decode the sample index once, before palette lookup.
                         * The expanded RGB channels have no /Decode array. */
                        value = low + (high - low) *
                                ((copy[pos] >> shift) & max_sample) / max_sample;
                        index = !(value > 0.0) ? 0u : value >= (double)hival
                                    ? (size_t)hival : (size_t)(value + 0.5);
                        if ((index + 1u) * (size_t)base_components <=
                            palette_size) {
                            const uint8_t *entry =
                                palette + index * base_components;
                            if (base_components == 1) {
                                rgb[i * 3u] = entry[0];
                                rgb[i * 3u + 1u] = entry[0];
                                rgb[i * 3u + 2u] = entry[0];
                            } else if (base_components == 3) {
                                rgb[i * 3u] = entry[0];
                                rgb[i * 3u + 1u] = entry[1];
                                rgb[i * 3u + 2u] = entry[2];
                            } else {
                                double k = (double)entry[3] / 255.0;
                                rgb[i * 3u] = (uint8_t)(
                                    (1.0 - (double)entry[0] / 255.0) *
                                    (1.0 - k) * 255.0);
                                rgb[i * 3u + 1u] = (uint8_t)(
                                    (1.0 - (double)entry[1] / 255.0) *
                                    (1.0 - k) * 255.0);
                                rgb[i * 3u + 2u] = (uint8_t)(
                                    (1.0 - (double)entry[2] / 255.0) *
                                    (1.0 - k) * 255.0);
                            }
                        }
                    }
                    free(copy);
                    copy = rgb;
                    payload_size = count * 3u;
                    out->color_components = 3;
                    out->bits_per_component = 8;
                    expanded_indexed = 1;
                    free((void *)out->media_type);
                    out->media_type = qw_pdf_view_strdup(
                        "application/octet-stream");
                    out->is_encoded = 0;
                }
                if (palette_from_stream) {
                    qw_buffer_free(&palette_buffer);
                }
            }
        } else if (color_name != NULL && strcmp(color_name, "CalGray") == 0) {
            QwPdfObj *params = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 1u));
            if (params != NULL && params->kind == QW_PDF_DICT &&
                qw_pdf_dict_get(document, params, "Gamma") != NULL &&
                out->width > 0u && out->height > 0u &&
                out->bits_per_component == 8 && !out->is_encoded) {
                size_t pixels = (size_t)out->width * out->height;
                uint8_t *rgb = (uint8_t *)malloc(pixels * 3u);
                if (rgb == NULL) {
                    free(copy);
                    return -1;
                }
                qw_pdf_calgray_convert(copy, rgb, pixels, document, params);
                free(copy);
                copy = rgb;
                payload_size = pixels * 3u;
                out->color_components = 3;
                free((void *)out->media_type);
                out->media_type = qw_pdf_view_strdup(
                    "application/octet-stream");
                out->is_encoded = 0;
            }
        } else if (color_name != NULL && strcmp(color_name, "CalRGB") == 0) {
            QwPdfObj *params = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 1u));
            if (params != NULL && params->kind == QW_PDF_DICT &&
                out->width > 0u && out->height > 0u &&
                out->bits_per_component == 8 && !out->is_encoded) {
                size_t count = (size_t)out->width * out->height;
                qw_pdf_calrgb_convert((uint8_t *)copy, count, document, params);
                out->color_components = 3;
            }
        } else if (color_name != NULL && strcmp(color_name, "Lab") == 0) {
            QwPdfObj *whitepoint = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 1u));
            QwPdfObj *range = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 2u));
            double white[3] = {0.9642, 1.0, 0.8249};
            double lab_range[4] = {-128.0, 127.0, -128.0, 127.0};
            if (whitepoint != NULL && whitepoint->kind == QW_PDF_ARRAY &&
                whitepoint->value.array.count == 3u) {
                white[0] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, whitepoint, 0u),
                    white[0]);
                white[1] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, whitepoint, 1u),
                    white[1]);
                white[2] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, whitepoint, 2u),
                    white[2]);
            }
            if (range != NULL && range->kind == QW_PDF_ARRAY &&
                range->value.array.count == 4u) {
                size_t r;
                for (r = 0u; r < 4u; ++r) {
                    lab_range[r] = qw_pdf_obj_number(
                        document, qw_pdf_array_get(document, range, r),
                        lab_range[r]);
                }
            }
            if (out->width > 0u && out->height > 0u &&
                out->bits_per_component == 8) {
                size_t count = (size_t)out->width * out->height;
                uint8_t *rgb = (uint8_t *)malloc(count * 3u);
                size_t i;
                if (rgb == NULL) {
                    free(copy);
                    return -1;
                }
                for (i = 0u; i < count; ++i) {
                    double l = (double)copy[i * 3u] / 255.0 * 100.0;
                    double av = lab_range[0] +
                                (lab_range[1] - lab_range[0]) *
                                    ((double)copy[i * 3u + 1u] / 255.0);
                    double bv = lab_range[2] +
                                (lab_range[3] - lab_range[2]) *
                                    ((double)copy[i * 3u + 2u] / 255.0);
                    qw_pdf_lab_to_rgb(l, av, bv, white, rgb + i * 3u);
                }
                free(copy);
                copy = rgb;
                payload_size = count * 3u;
                out->color_components = 3;
                free((void *)out->media_type);
                out->media_type = qw_pdf_view_strdup(
                    "application/octet-stream");
                out->is_encoded = 0;
            }
        } else if (color_name != NULL &&
                   strcmp(color_name, "ICCBased") == 0) {
            QwPdfObj *profile = qw_pdf_resolve(
                document, qw_pdf_array_get(document, space_array, 1u));
            int components = (int)qw_pdf_obj_int(
                document, qw_pdf_stream_dict_get(document, profile, "N"), 0);
            size_t pixels = (size_t)out->width * out->height;
            int samples_fit =
                components > 0 && pixels > 0u &&
                (size_t)components <= SIZE_MAX / pixels &&
                pixels * (size_t)components <= payload_size;
            if (components == 1 || components == 3 || components == 4) {
                out->color_components = components;
            }
            if (samples_fit && components == 1 &&
                out->bits_per_component == 8 &&
                !out->is_encoded && profile != NULL &&
                profile->kind == QW_PDF_STREAM && copy != NULL) {
                QwBuffer gray_buffer;
                QwError gray_error;
                qw_error_clear(&gray_error);
                qw_buffer_init(&gray_buffer);
                if (qw_pdf_stream_decode(document, profile, &gray_buffer,
                                         &gray_error) == QW_STATUS_OK &&
                    qw_pdf_icc_convert_gray(
                        copy, (size_t)out->width * out->height,
                        gray_buffer.data, gray_buffer.size)) {
                    size_t gray_pixels = (size_t)out->width * out->height;
                    uint8_t *rgb = (uint8_t *)malloc(gray_pixels * 3u);
                    size_t i;
                    if (rgb == NULL) {
                        qw_buffer_free(&gray_buffer);
                        return -1;
                    }
                    for (i = 0u; i < gray_pixels; ++i) {
                        uint8_t value = copy[i];
                        rgb[i * 3u] = value;
                        rgb[i * 3u + 1u] = value;
                        rgb[i * 3u + 2u] = value;
                    }
                    free(copy);
                    copy = rgb;
                    payload_size = gray_pixels * 3u;
                    out->color_components = 3;
                    free((void *)out->media_type);
                    out->media_type = qw_pdf_view_strdup(
                        "application/octet-stream");
                    out->is_encoded = 0;
                }
                qw_buffer_free(&gray_buffer);
            }
            if (samples_fit && components == 4 &&
                out->bits_per_component == 8 &&
                !out->is_encoded && profile != NULL &&
                profile->kind == QW_PDF_STREAM && copy != NULL) {
                QwBuffer cmyk_buffer;
                QwError cmyk_error;
                qw_error_clear(&cmyk_error);
                qw_buffer_init(&cmyk_buffer);
                if (qw_pdf_stream_decode(document, profile, &cmyk_buffer,
                                         &cmyk_error) == QW_STATUS_OK &&
                    qw_pdf_icc_convert_cmyk(
                        copy, (size_t)out->width * out->height,
                        cmyk_buffer.data, cmyk_buffer.size)) {
                    payload_size = (size_t)out->width * out->height * 3u;
                    out->color_components = 3;
                    free((void *)out->media_type);
                    out->media_type = qw_pdf_view_strdup(
                        "application/octet-stream");
                    out->is_encoded = 0;
                }
                qw_buffer_free(&cmyk_buffer);
            }
            if (samples_fit && components == 3 &&
                out->bits_per_component == 8 &&
                !out->is_encoded && profile != NULL &&
                profile->kind == QW_PDF_STREAM && copy != NULL) {
                QwBuffer icc_buffer;
                QwError icc_error;
                qw_error_clear(&icc_error);
                qw_buffer_init(&icc_buffer);
                if (qw_pdf_stream_decode(document, profile, &icc_buffer,
                                         &icc_error) == QW_STATUS_OK) {
                    if (!qw_pdf_icc_convert_rgb_mab(
                            copy, (size_t)out->width * out->height,
                            icc_buffer.data, icc_buffer.size)) {
                        qw_pdf_icc_convert_rgb(copy, (size_t)out->width *
                                                         out->height,
                                               icc_buffer.data,
                                               icc_buffer.size);
                    }
                }
                qw_buffer_free(&icc_buffer);
            }
        } else {
            color_object = head;
            color_name = qw_pdf_obj_name(document, color_object);
            if (color_name != NULL) {
                if (strcmp(color_name, "DeviceGray") == 0 ||
                    strcmp(color_name, "CalGray") == 0) {
                    out->color_components = 1;
                } else if (strcmp(color_name, "DeviceRGB") == 0 ||
                           strcmp(color_name, "CalRGB") == 0) {
                    out->color_components = 3;
                } else if (strcmp(color_name, "DeviceCMYK") == 0) {
                    out->color_components = 4;
                }
            }
        }
    } else {
        color_name = qw_pdf_obj_name(document, color_object);
        if (color_name != NULL) {
            if (strcmp(color_name, "DeviceGray") == 0 ||
                strcmp(color_name, "CalGray") == 0) {
                out->color_components = 1;
            } else if (strcmp(color_name, "DeviceRGB") == 0 ||
                       strcmp(color_name, "CalRGB") == 0) {
                out->color_components = 3;
            } else if (strcmp(color_name, "DeviceCMYK") == 0) {
                out->color_components = 4;
            }
        }
    }
    out->data = copy;

    {
        QwPdfObj *mask = qw_pdf_resolve(
            document, qw_pdf_stream_dict_get(document, stream, "SMask"));
        if (mask != NULL && mask->kind == QW_PDF_STREAM) {
            QwBuffer mask_buffer;
            QwError mask_error;
            uint32_t mask_width = (uint32_t)qw_pdf_obj_int(
                document, qw_pdf_stream_dict_get(document, mask, "Width"), 0);
            uint32_t mask_height = (uint32_t)qw_pdf_obj_int(
                document, qw_pdf_stream_dict_get(document, mask, "Height"), 0);
            int mask_bits = (int)qw_pdf_obj_int(
                document, qw_pdf_stream_dict_get(document, mask,
                                                 "BitsPerComponent"), 8);
            qw_error_clear(&mask_error);
            qw_buffer_init(&mask_buffer);
            if (qw_pdf_stream_decode(document, mask, &mask_buffer,
                                     &mask_error) == QW_STATUS_OK &&
                mask_bits == 8 && mask_width > 0u && mask_height > 0u &&
                mask_buffer.size >= (size_t)mask_width * (size_t)mask_height) {
                uint8_t *mask_copy = (uint8_t *)malloc(
                    (size_t)mask_width * (size_t)mask_height);
                if (mask_copy != NULL) {
                    memcpy(mask_copy, mask_buffer.data,
                           (size_t)mask_width * (size_t)mask_height);
                    out->mask = mask_copy;
                    out->mask_size = (size_t)mask_width * (size_t)mask_height;
                    out->mask_width = mask_width;
                    out->mask_height = mask_height;
                }
            }
            qw_buffer_free(&mask_buffer);
        }
    }
    if (!out->is_encoded && out->width > 0u && out->height > 0u &&
        out->color_components > 0) {
        size_t pixels = (size_t)out->width * out->height;
        if (pixels == 0u ||
            (size_t)out->color_components > SIZE_MAX / pixels ||
            pixels * (size_t)out->color_components > payload_size) {
            qw_pdf_view_image_free(out);
            return 0;
        }
    }
    out->size = payload_size;
    if (!expanded_indexed) {
        QwPdfObj *decode = qw_pdf_resolve(
            document, qw_pdf_stream_dict_get(document, stream, "Decode"));
        if (decode != NULL && decode->kind == QW_PDF_ARRAY &&
            (decode->value.array.count == 2u ||
             decode->value.array.count >= 6u)) {
            size_t count = decode->value.array.count == 2u ? 2u : 6u;
            size_t d;
            for (d = 0u; d < count; ++d) {
                out->decode[d] = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, decode, d), 0.0);
            }
            out->has_decode = 1;
        }
    }
    if (legacy_oc) {
        qw_pdf_view_oc_off(
            document,
            qw_pdf_resolve(document,
                           qw_pdf_stream_dict_get(document, stream, "OC")),
            &out->visible);
    } else {
        qw_pdf_view_oc_off_for_purpose(
            document,
            qw_pdf_resolve(document,
                           qw_pdf_stream_dict_get(document, stream, "OC")),
            purpose, &out->visible);
    }
    if (out->name == NULL || out->media_type == NULL) {
        qw_pdf_view_image_free(out);
        return -1;
    }
    return 1;
}

void qw_pdf_view_image_free(QwPdfViewImage *image) {
    if (image == NULL) {
        return;
    }
    free((void *)image->name);
    free((void *)image->media_type);
    free((void *)image->data);
    free((void *)image->mask);
    memset(image, 0, sizeof(*image));
}

static QwStatus qw_pdf_view_page_images_purpose(QwPdfViewDoc *doc, size_t index,
                                                QwPdfPurpose purpose,
                                                int legacy_oc,
                                                QwPdfViewPageImages *out_images) {
    const QwPdfPage *page;
    QwPdfObj *resources;
    QwPdfObj *xobjects;
    QwPdfViewImage *items = NULL;
    size_t capacity = 0u;
    size_t count = 0u;
    size_t charged = 0u;
    size_t i;

    if (doc == NULL || out_images == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_images, 0, sizeof(*out_images));
    out_images->struct_size = sizeof(*out_images);
    resources = qw_pdf_resolve(doc->document, page->resources);
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    xobjects = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, resources,
                                              "XObject"));
    if (xobjects == NULL || xobjects->kind != QW_PDF_DICT) {
        return QW_STATUS_OK;
    }
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        QwPdfDictEntry *entry = &xobjects->value.dict.entries[i];
        QwPdfObj *stream = qw_pdf_resolve(doc->document, entry->value);
        QwPdfViewImage image;
        size_t item_cost;
        int extracted;

        memset(&image, 0, sizeof(image));
        extracted = qw_pdf_view_image_from_stream(doc->document, entry->key,
                                                  stream, purpose, legacy_oc,
                                                  &image);
        if (extracted < 0) {
            qw_pdf_view_image_free(&image);
            qw_pdf_view_images_free_items(items, count);
            return QW_STATUS_ERR_DECODE;
        }
        if (extracted == 0) {
            continue;
        }
        item_cost = image.size + sizeof(QwPdfViewImage);
        if (image.name != NULL) item_cost += strlen(image.name) + 1u;
        if (image.media_type != NULL) item_cost += strlen(image.media_type) + 1u;
        if (!qw_pdf_view_budget_ok(doc, charged + item_cost)) {
            qw_pdf_view_image_free(&image);
            qw_pdf_view_images_free_items(items, count);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        if (count == capacity) {
            size_t next = capacity == 0u ? 4u : capacity * 2u;
            QwPdfViewImage *grown =
                (QwPdfViewImage *)realloc(items, next * sizeof(*items));
            if (grown == NULL) {
                qw_pdf_view_image_free(&image);
                qw_pdf_view_images_free_items(items, count);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
            items = grown;
            capacity = next;
        }
        items[count++] = image;
        charged += item_cost;
    }
    out_images->items = items;
    out_images->count = count;
    out_images->reserved = charged;
    out_images->owner = doc;
    qw_pdf_view_budget_charge(doc, charged);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_page_images(QwPdfViewDoc *doc, size_t index,
                                 QwPdfViewPageImages *out_images) {
    return qw_pdf_view_page_images_purpose(doc, index, QW_PDF_PURPOSE_VIEW,
                                           1, out_images);
}

QwStatus qw_pdf_view_page_images_for_purpose(QwPdfViewDoc *doc, size_t index,
                                             QwPdfPurpose purpose,
                                             QwPdfViewPageImages *out_images) {
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_view_page_images_purpose(doc, index, purpose, 0,
                                           out_images);
}

void qw_pdf_view_page_images_free(QwPdfViewPageImages *images) {
    if (images == NULL) {
        return;
    }
    qw_pdf_view_images_free_items(images->items, images->count);
    qw_pdf_view_budget_release(images->owner, images->reserved);
    memset(images, 0, sizeof(*images));
}

static QwStatus qw_pdf_view_image_in_scope_purpose(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *image_name, QwPdfPurpose purpose, int legacy_oc,
    QwPdfViewImage *out_image) {
    QwPdfObj *resources;
    QwPdfObj *xobjects;
    size_t i;

    if (doc == NULL || doc->document == NULL || image_name == NULL ||
        out_image == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope != NULL && scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = scope != NULL ? scope->resources : NULL;
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    xobjects = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, resources,
                                              "XObject"));
    if (xobjects == NULL || xobjects->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        if (strcmp(xobjects->value.dict.entries[i].key, image_name) != 0) {
            continue;
        }
        {
            QwPdfObj *stream = qw_pdf_resolve(
                doc->document, xobjects->value.dict.entries[i].value);
            int extracted;
            memset(out_image, 0, sizeof(*out_image));
            extracted = qw_pdf_view_image_from_stream(doc->document,
                                                      image_name, stream,
                                                      purpose, legacy_oc,
                                                      out_image);
            if (extracted < 0) {
                qw_pdf_view_image_free(out_image);
                return QW_STATUS_ERR_DECODE;
            }
            return extracted == 0 ? QW_STATUS_ERR_UNSUPPORTED : QW_STATUS_OK;
        }
    }
    return QW_STATUS_ERR_UNSUPPORTED;
}

QwStatus qw_pdf_view_image_in_scope(const QwPdfViewDoc *doc,
                                    const QwPdfViewScope *scope,
                                    const char *image_name,
                                    QwPdfViewImage *out_image) {
    return qw_pdf_view_image_in_scope_purpose(
        doc, scope, image_name, QW_PDF_PURPOSE_VIEW, 1, out_image);
}

QwStatus qw_pdf_view_image_in_scope_for_purpose(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *image_name, QwPdfPurpose purpose,
    QwPdfViewImage *out_image) {
    if (purpose != QW_PDF_PURPOSE_VIEW && purpose != QW_PDF_PURPOSE_PRINT) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_view_image_in_scope_purpose(doc, scope, image_name, purpose,
                                              0, out_image);
}

QwStatus qw_pdf_view_image_resource_id_in_scope(
    const QwPdfViewDoc *doc, const QwPdfViewScope *scope,
    const char *image_name, QwPdfViewImageResourceId *out_id) {
    QwPdfObj *resources;
    QwPdfObj *xobjects;
    size_t i;

    if (out_id != NULL) {
        memset(out_id, 0, sizeof(*out_id));
    }
    if (doc == NULL || doc->document == NULL || image_name == NULL ||
        out_id == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope != NULL && scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = scope != NULL ? scope->resources : NULL;
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    xobjects = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, resources,
                                              "XObject"));
    if (xobjects == NULL || xobjects->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < xobjects->value.dict.count; ++i) {
        QwPdfObj *stream;
        const char *subtype;
        if (strcmp(xobjects->value.dict.entries[i].key, image_name) != 0) {
            continue;
        }
        stream = qw_pdf_resolve(doc->document,
                                xobjects->value.dict.entries[i].value);
        if (stream == NULL || stream->kind != QW_PDF_STREAM) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        subtype = qw_pdf_obj_name(
            doc->document,
            qw_pdf_stream_dict_get(doc->document, stream, "Subtype"));
        if (subtype == NULL || strcmp(subtype, "Image") != 0) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        /*
         * Direct image streams are valid but have no document-stable object
         * identity here; leave the zero pair instead of inventing one from
         * the resource name or decoded bytes.
         */
        if (stream->object_number > 0 && stream->generation >= 0) {
            out_id->object_number = (uint64_t)stream->object_number;
            out_id->generation = (uint64_t)stream->generation;
        }
        return QW_STATUS_OK;
    }
    return QW_STATUS_ERR_UNSUPPORTED;
}

static int qw_pdf_view_inline_delimiter(uint8_t c) {
    return c == 0u || c == 9u || c == 10u || c == 12u || c == 13u || c == 32u ||
           c == '(' || c == ')' || c == '<' || c == '>' || c == '[' ||
           c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

static size_t qw_pdf_view_inline_skip_ws(const uint8_t *data, size_t size,
                                         size_t pos) {
    while (pos < size &&
           (data[pos] == 9u || data[pos] == 10u || data[pos] == 12u ||
            data[pos] == 13u || data[pos] == 32u)) {
        ++pos;
    }
    return pos;
}

static int qw_pdf_view_inline_word(const uint8_t *data, size_t size,
                                   size_t *pos, char *out, size_t out_size) {
    size_t start = *pos;
    size_t length = 0u;
    while (*pos < size && !qw_pdf_view_inline_delimiter(data[*pos])) {
        if (length + 1u < out_size) {
            out[length++] = (char)data[*pos];
        }
        ++*pos;
    }
    out[length] = '\0';
    return length > 0u || *pos > start;
}

static int qw_pdf_view_inline_number(const char *text, double *out_value) {
    char *end = NULL;
    double value;
    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    value = strtod(text, &end);
    if (end == text || (end != NULL && *end != '\0')) {
        return 0;
    }
    *out_value = value;
    return 1;
}

static int qw_pdf_view_inline_components(const char *cs) {
    if (cs == NULL) return 0;
    if (strcmp(cs, "G") == 0 || strcmp(cs, "DeviceGray") == 0 ||
        strcmp(cs, "CalGray") == 0) {
        return 1;
    }
    if (strcmp(cs, "RGB") == 0 || strcmp(cs, "DeviceRGB") == 0 ||
        strcmp(cs, "CalRGB") == 0) {
        return 3;
    }
    if (strcmp(cs, "CMYK") == 0 || strcmp(cs, "DeviceCMYK") == 0) {
        return 4;
    }
    return 0;
}

QwStatus qw_pdf_view_page_inline_images(const QwPdfViewDoc *doc, size_t index,
                                        QwPdfViewPageInlineImages *out_images) {
    const QwPdfPage *page;
    const uint8_t *data;
    size_t size;
    size_t pos = 0u;
    QwPdfViewInlineImage *items = NULL;
    size_t count = 0u;
    size_t capacity = 0u;

    if (doc == NULL || out_images == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_images, 0, sizeof(*out_images));
    out_images->struct_size = sizeof(*out_images);
    data = page->content.data;
    size = page->content.size;
    while (pos + 1u < size) {
        size_t bi = pos;
        if (!(data[bi] == 'B' && data[bi + 1u] == 'I') ||
            (bi > 0u && !qw_pdf_view_inline_delimiter(data[bi - 1u])) ||
            (bi + 2u < size && !qw_pdf_view_inline_delimiter(data[bi + 2u]))) {
            ++pos;
            continue;
        }
        {
            size_t cursor = bi + 2u;
            double width = 0.0;
            double height = 0.0;
            double bpc = 8.0;
            char cs[32] = {0};
            char filter[32] = {0};
            int ok = 1;
            size_t data_start = 0u;
            size_t payload_start = 0u;
            size_t payload_size = 0u;
            size_t end = 0u;

            while (cursor < size) {
                char key[64];
                cursor = qw_pdf_view_inline_skip_ws(data, size, cursor);
                if (cursor + 1u < size && data[cursor] == 'I' &&
                    data[cursor + 1u] == 'D' &&
                    (cursor + 2u >= size ||
                     qw_pdf_view_inline_delimiter(data[cursor + 2u]))) {
                    data_start = cursor + 2u;
                    if (data_start < size &&
                        (data[data_start] == 32u || data[data_start] == 10u ||
                         data[data_start] == 13u)) {
                        ++data_start;
                    }
                    break;
                }
                if (data[cursor] != '/') {
                    ++cursor;
                    continue;
                }
                ++cursor;
                if (!qw_pdf_view_inline_word(data, size, &cursor, key,
                                             sizeof(key))) {
                    ok = 0;
                    break;
                }
                cursor = qw_pdf_view_inline_skip_ws(data, size, cursor);
                if (cursor >= size) {
                    ok = 0;
                    break;
                }
                if (data[cursor] == '/') {
                    char value[32];
                    ++cursor;
                    if (!qw_pdf_view_inline_word(data, size, &cursor, value,
                                                 sizeof(value))) {
                        ok = 0;
                        break;
                    }
                    if (strcmp(key, "CS") == 0) {
                        memcpy(cs, value, sizeof(cs) - 1u);
                    } else if (strcmp(key, "F") == 0) {
                        memcpy(filter, value, sizeof(filter) - 1u);
                    }
                    continue;
                }
                if (data[cursor] == '[') {
                    size_t depth = 0u;
                    while (cursor < size &&
                           !(data[cursor] == ']' && depth == 1u)) {
                        if (data[cursor] == '[') ++depth;
                        if (data[cursor] == ']') --depth;
                        ++cursor;
                    }
                    ++cursor;
                    if (strcmp(key, "F") == 0) {
                        filter[0] = '\0';
                    }
                    continue;
                }
                {
                    char value[32];
                    if (!qw_pdf_view_inline_word(data, size, &cursor, value,
                                                 sizeof(value))) {
                        ok = 0;
                        break;
                    }
                    if (strcmp(key, "W") == 0) {
                        ok = qw_pdf_view_inline_number(value, &width);
                    } else if (strcmp(key, "H") == 0) {
                        ok = qw_pdf_view_inline_number(value, &height);
                    } else if (strcmp(key, "BPC") == 0) {
                        ok = qw_pdf_view_inline_number(value, &bpc);
                    }
                }
                if (!ok) break;
            }
            if (data_start == 0u) {
                ++pos;
                continue;
            }
            {
                int components = qw_pdf_view_inline_components(cs);
                int expected = (int)((double)components * width * height *
                                     bpc / 8.0);
                if (filter[0] != '\0' && strcmp(filter, "DCTDecode") != 0) {
                    /* Unsupported filter: skip to the next EI and move on. */
                    size_t scan = data_start;
                    while (scan + 1u < size &&
                           !(data[scan] == 'E' && data[scan + 1u] == 'I' &&
                             qw_pdf_view_inline_delimiter(data[scan - 1u]))) {
                        ++scan;
                    }
                    pos = scan + 2u;
                    continue;
                }
                if (filter[0] == '\0' && expected > 0 &&
                    data_start + (size_t)expected <= size) {
                    payload_start = data_start;
                    payload_size = (size_t)expected;
                    {
                        size_t scan = data_start + payload_size;
                        while (scan < size && qw_pdf_view_inline_delimiter(
                                                   data[scan]) &&
                               !(data[scan] == 'E' &&
                                 scan + 1u < size && data[scan + 1u] == 'I')) {
                            ++scan;
                        }
                        if (scan + 1u < size && data[scan] == 'E' &&
                            data[scan + 1u] == 'I') {
                            end = scan + 2u;
                        }
                    }
                } else if (filter[0] == '\0') {
                    ++pos;
                    continue;
                } else {
                    size_t scan = data_start;
                    while (scan + 1u < size &&
                           !(data[scan] == 'E' && data[scan + 1u] == 'I' &&
                             qw_pdf_view_inline_delimiter(data[scan - 1u]))) {
                        ++scan;
                    }
                    payload_start = data_start;
                    payload_size = scan > data_start ? scan - data_start : 0u;
                    end = scan + 2u;
                }
                if (end == 0u || payload_size == 0u) {
                    ++pos;
                    continue;
                }
                if (count == capacity) {
                    size_t next = capacity == 0u ? 4u : capacity * 2u;
                    QwPdfViewInlineImage *grown =
                        (QwPdfViewInlineImage *)realloc(items,
                                                        next * sizeof(*items));
                    if (grown == NULL) {
                        qw_pdf_view_page_inline_images_free(out_images);
                        free(items);
                        return QW_STATUS_ERR_OUT_OF_MEMORY;
                    }
                    items = grown;
                    capacity = next;
                }
                {
                    QwPdfViewInlineImage *item = &items[count];
                    uint8_t *copy = (uint8_t *)malloc(payload_size);
                    if (copy == NULL) {
                        qw_pdf_view_page_inline_images_free(out_images);
                        free(items);
                        return QW_STATUS_ERR_OUT_OF_MEMORY;
                    }
                    memcpy(copy, data + payload_start, payload_size);
                    memset(item, 0, sizeof(*item));
                    item->offset = bi;
                    item->end_offset = end;
                    item->image.data = copy;
                    item->image.size = payload_size;
                    item->image.media_type =
                        qw_pdf_view_strdup(filter[0] == '\0'
                                               ? "application/octet-stream"
                                               : "image/jpeg");
                    item->image.is_encoded = filter[0] == '\0' ? 0 : 1;
                    item->image.width = (uint32_t)width;
                    item->image.height = (uint32_t)height;
                    item->image.bits_per_component = (int)bpc;
                    item->image.color_components =
                        qw_pdf_view_inline_components(cs);
                    ++count;
                }
                pos = end;
            }
        }
    }
    out_images->items = items;
    out_images->count = count;
    return QW_STATUS_OK;
}

void qw_pdf_view_page_inline_images_free(
    QwPdfViewPageInlineImages *images) {
    size_t i;
    if (images == NULL) {
        return;
    }
    for (i = 0u; i < images->count; ++i) {
        free((void *)images->items[i].image.data);
        free((void *)images->items[i].image.media_type);
    }
    free(images->items);
    memset(images, 0, sizeof(*images));
}

QwStatus qw_pdf_view_soft_mask_in_scope(const QwPdfViewDoc *doc,
                                         const QwPdfViewScope *scope,
                                         const char *extgstate_name,
                                         QwPdfViewSoftMask *out_mask) {
    QwPdfObj *states;
    QwPdfObj *state = NULL;
    QwPdfObj *mask;
    QwPdfObj *stream;
    QwPdfObj *form_resources;
    QwBuffer buffer;
    QwError error;
    QwStatus status;
    size_t i;
    const char *subtype;
    states = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, scope->resources,
                                            "ExtGState"));
    if (states == NULL || states->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    for (i = 0u; i < states->value.dict.count; ++i) {
        if (strcmp(states->value.dict.entries[i].key, extgstate_name) == 0) {
            state = qw_pdf_resolve(doc->document,
                                   states->value.dict.entries[i].value);
            break;
        }
    }
    if (state == NULL || state->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    mask = qw_pdf_resolve(doc->document,
                          qw_pdf_dict_get(doc->document, state, "SMask"));
    if (mask == NULL || mask->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    stream = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, mask, "G"));
    if (stream == NULL || stream->kind != QW_PDF_STREAM) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    status = qw_pdf_stream_decode(doc->document, stream, &buffer, &error);
    if (status != QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return status;
    }
    form_resources = qw_pdf_resolve(
        doc->document,
        qw_pdf_dict_get(doc->document, stream, "Resources"));
    {
        QwPdfViewScope *child = NULL;
        if (qw_pdf_view_scope_alloc((QwPdfViewDoc *)doc, scope->parent,
                                    form_resources != NULL
                                                           ? form_resources
                                                           : scope->resources,
                                    &child) != QW_STATUS_OK) {
            qw_buffer_free(&buffer);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        scope = child;
    }
    {
        uint8_t *copy = (uint8_t *)qw_arena_alloc(
            doc->arena, buffer.size == 0u ? 1u : buffer.size, 1);
        if (copy == NULL) {
            qw_buffer_free(&buffer);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        if (buffer.size != 0u) {
            memcpy(copy, buffer.data, buffer.size);
        }
        memset(out_mask, 0, sizeof(*out_mask));
        out_mask->struct_size = sizeof(*out_mask);
        out_mask->content = copy;
        out_mask->size = buffer.size;
        out_mask->luminosity = 1;
        subtype = qw_pdf_obj_name(doc->document,
                                  qw_pdf_dict_get(doc->document, mask, "S"));
        if (subtype != NULL && strcmp(subtype, "Alpha") == 0) {
            out_mask->luminosity = 0;
        }
        {
            QwPdfObj *matrix = qw_pdf_resolve(
                doc->document,
                qw_pdf_dict_get(doc->document, stream, "Matrix"));
            if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
                matrix->value.array.count >= 6u) {
                size_t m;
                for (m = 0u; m < 6u; ++m) {
                    out_mask->matrix[m] = qw_pdf_obj_number(
                        doc->document,
                        qw_pdf_array_get(doc->document, matrix, m), m == 0u || m == 3u ? 1.0 : 0.0);
                }
                out_mask->has_matrix = 1;
            }
        }
        out_mask->scope = (QwPdfViewScope *)scope;
    }
    qw_buffer_free(&buffer);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_soft_mask(const QwPdfViewDoc *doc, size_t page_index,
                               const char *extgstate_name,
                               QwPdfViewSoftMask *out_mask) {
    QwPdfViewScope *scope = NULL;
    QwStatus status;
    if (doc == NULL || doc->document == NULL || extgstate_name == NULL ||
        out_mask == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    status = qw_pdf_view_scope_page(doc, page_index, &scope);
    if (status != QW_STATUS_OK) {
        return status;
    }
    status = qw_pdf_view_soft_mask_in_scope(doc, scope, extgstate_name,
                                            out_mask);
    qw_pdf_view_scope_free(scope);
    return status;
}
