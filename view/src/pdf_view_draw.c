/*
 * PDF view drawing resources: shadings, tiling patterns and Gouraud meshes.
 *
 * Each resolver reads the scope's resource dictionary and reduces the object
 * to the subset the render display list can express.
 */

#include "pdf_view_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

static void qw_pdf_view_shading_colour(QwPdfDocument *document, QwPdfObj *array,
                                       const double fallback,
                                       double out_rgb[3]) {
    size_t count = 0u;
    size_t i;
    double components[4] = {fallback, fallback, fallback, 0.0};

    array = qw_pdf_resolve(document, array);
    if (array != NULL && array->kind == QW_PDF_ARRAY) {
        count = array->value.array.count;
        if (count > 4u) {
            count = 4u;
        }
        for (i = 0u; i < count; ++i) {
            components[i] = qw_pdf_obj_number(
                document, qw_pdf_array_get(document, array, i), fallback);
        }
    }
    if (count == 1u) {
        out_rgb[0] = components[0];
        out_rgb[1] = components[0];
        out_rgb[2] = components[0];
    } else if (count == 3u) {
        out_rgb[0] = components[0];
        out_rgb[1] = components[1];
        out_rgb[2] = components[2];
    } else if (count == 4u) {
        out_rgb[0] = (1.0 - components[0]) * (1.0 - components[3]);
        out_rgb[1] = (1.0 - components[1]) * (1.0 - components[3]);
        out_rgb[2] = (1.0 - components[2]) * (1.0 - components[3]);
    } else {
        out_rgb[0] = fallback;
        out_rgb[1] = fallback;
        out_rgb[2] = fallback;
    }
    for (i = 0u; i < 3u; ++i) {
        if (out_rgb[i] < 0.0) out_rgb[i] = 0.0;
        if (out_rgb[i] > 1.0) out_rgb[i] = 1.0;
    }
}

static int qw_pdf_view_shading_add_stop(QwPdfViewShading *shading, double t,
                                        const double rgb[3]) {
    if (shading->stop_count >= (int)QW_PDF_VIEW_MAX_STOPS) {
        return 0;
    }
    shading->stop_t[shading->stop_count] = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
    shading->stop_rgb[shading->stop_count][0] = rgb[0];
    shading->stop_rgb[shading->stop_count][1] = rgb[1];
    shading->stop_rgb[shading->stop_count][2] = rgb[2];
    ++shading->stop_count;
    return 1;
}

static int qw_pdf_view_shading_same(const double a[3], const double b[3]) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static int qw_pdf_view_shading_stitch(QwPdfDocument *document,
                                      QwPdfObj *function,
                                      QwPdfViewShading *shading) {
    QwPdfObj *functions;
    QwPdfObj *bounds;
    QwPdfObj *domain;
    double domain0 = 0.0;
    double domain1 = 1.0;
    size_t count;
    size_t i;
    double next_start[3];
    int have_next_start = 0;

    functions = qw_pdf_resolve(document,
                               qw_pdf_dict_get(document, function,
                                               "Functions"));
    bounds = qw_pdf_resolve(document,
                            qw_pdf_dict_get(document, function, "Bounds"));
    if (functions == NULL || functions->kind != QW_PDF_ARRAY ||
        functions->value.array.count == 0u) {
        return 0;
    }
    count = functions->value.array.count;
    if (bounds != NULL && bounds->kind == QW_PDF_ARRAY &&
        bounds->value.array.count + 1u != count) {
        return 0;
    }
    domain = qw_pdf_resolve(document,
                            qw_pdf_dict_get(document, function, "Domain"));
    if (domain != NULL && domain->kind == QW_PDF_ARRAY &&
        domain->value.array.count == 2u) {
        domain0 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, domain, 0u), 0.0);
        domain1 = qw_pdf_obj_number(
            document, qw_pdf_array_get(document, domain, 1u), 1.0);
    }
    if (!(domain1 > domain0)) {
        return 0;
    }
    for (i = 0u; i < count; ++i) {
        QwPdfObj *sub = qw_pdf_resolve(
            document, qw_pdf_array_get(document, functions, i));
        double start[3];
        double end[3];
        double boundary;
        double normalized;

        if (sub == NULL || sub->kind != QW_PDF_DICT ||
            (int)qw_pdf_obj_int(document,
                                qw_pdf_dict_get(document, sub,
                                                "FunctionType"), -1) != 2 ||
            qw_pdf_obj_number(document,
                              qw_pdf_dict_get(document, sub, "N"), 1.0) != 1.0) {
            return 0;
        }
        qw_pdf_view_shading_colour(
            document, qw_pdf_dict_get(document, sub, "C0"), 0.0, start);
        qw_pdf_view_shading_colour(
            document, qw_pdf_dict_get(document, sub, "C1"), 1.0, end);
        if (i == 0u && !qw_pdf_view_shading_add_stop(shading, 0.0, start)) {
            return 0;
        }
        boundary = bounds != NULL && i < bounds->value.array.count
                       ? qw_pdf_obj_number(
                             document,
                             qw_pdf_array_get(document, bounds, i), domain1)
                       : domain1;
        normalized = (boundary - domain0) / (domain1 - domain0);
        if (!qw_pdf_view_shading_add_stop(shading, normalized, end)) {
            return 0;
        }
        if (i + 1u < count) {
            QwPdfObj *next = qw_pdf_resolve(
                document, qw_pdf_array_get(document, functions, i + 1u));
            if (next != NULL && next->kind == QW_PDF_DICT) {
                qw_pdf_view_shading_colour(
                    document, qw_pdf_dict_get(document, next, "C0"), 0.0,
                    next_start);
                have_next_start = 1;
            }
        }
        if (have_next_start && !qw_pdf_view_shading_same(end, next_start)) {
            if (!qw_pdf_view_shading_add_stop(shading, normalized,
                                              next_start)) {
                return 0;
            }
        }
        have_next_start = 0;
    }
    return shading->stop_count >= 2;
}

static double qw_pdf_view_shading_sample_value(const uint8_t *data,
                                               size_t index, int bits) {
    if (bits == 8) {
        return (double)data[index] / 255.0;
    }
    if (bits == 16) {
        unsigned value = ((unsigned)data[index * 2u] << 8) |
                         (unsigned)data[index * 2u + 1u];
        return (double)value / 65535.0;
    }
    return 0.0;
}

static int qw_pdf_view_shading_sampled(QwPdfDocument *document,
                                       QwPdfObj *function,
                                       QwPdfViewShading *shading) {
    QwPdfObj *range;
    QwPdfObj *size;
    QwPdfObj *decode;
    QwPdfObj *domain;
    QwBuffer buffer;
    QwError error;
    int bits;
    size_t components;
    size_t count;
    size_t samples;
    size_t stride;
    size_t i;
    size_t bytes_per_sample;

    if (function->kind != QW_PDF_STREAM) {
        return 0;
    }
    range = qw_pdf_resolve(document,
                           qw_pdf_stream_dict_get(document, function,
                                                  "Range"));
    size = qw_pdf_resolve(document,
                          qw_pdf_stream_dict_get(document, function, "Size"));
    domain = qw_pdf_resolve(document,
                            qw_pdf_stream_dict_get(document, function,
                                                   "Domain"));
    if (range == NULL || range->kind != QW_PDF_ARRAY ||
        range->value.array.count == 0u || size == NULL ||
        size->kind != QW_PDF_ARRAY || size->value.array.count != 1u ||
        domain == NULL || domain->kind != QW_PDF_ARRAY ||
        domain->value.array.count != 2u) {
        return 0;
    }
    components = range->value.array.count / 2u;
    if (range->value.array.count % 2u != 0u ||
        (components != 1u && components != 3u && components != 4u)) {
        return 0;
    }
    bits = (int)qw_pdf_obj_int(
        document,
        qw_pdf_stream_dict_get(document, function, "BitsPerSample"), 8);
    if (bits != 8 && bits != 16) {
        return 0;
    }
    count = (size_t)qw_pdf_obj_int(
        document, qw_pdf_array_get(document, size, 0u), 0);
    if (count == 0u) {
        return 0;
    }
    bytes_per_sample = components * (size_t)bits / 8u;
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (qw_pdf_stream_decode(document, function, &buffer, &error) !=
        QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return 0;
    }
    samples = buffer.size / bytes_per_sample;
    if (samples == 0u) {
        qw_buffer_free(&buffer);
        return 0;
    }
    if (samples > count) {
        samples = count;
    }
    stride = (samples + (size_t)QW_PDF_VIEW_MAX_STOPS - 1u) /
             (size_t)QW_PDF_VIEW_MAX_STOPS;
    if (stride == 0u) {
        stride = 1u;
    }
    decode = qw_pdf_resolve(
        document,
        qw_pdf_stream_dict_get(document, function, "Decode"));
    for (i = 0u; i < samples; i += stride) {
        double t = samples > 1u ? (double)i / (double)(samples - 1u) : 0.0;
        double rgb[3];
        double comps[4];
        size_t c;

        for (c = 0u; c < components; ++c) {
            double raw = qw_pdf_view_shading_sample_value(
                buffer.data, i * components + c, bits);
            double low = 0.0;
            double high = 1.0;
            if (decode != NULL && decode->kind == QW_PDF_ARRAY &&
                decode->value.array.count >= 2u * components) {
                low = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, decode, 2u * c), 0.0);
                high = qw_pdf_obj_number(
                    document, qw_pdf_array_get(document, decode, 2u * c + 1u),
                    1.0);
            }
            comps[c] = low + raw * (high - low);
        }
        if (components == 1u) {
            rgb[0] = comps[0];
            rgb[1] = comps[0];
            rgb[2] = comps[0];
        } else if (components == 3u) {
            rgb[0] = comps[0];
            rgb[1] = comps[1];
            rgb[2] = comps[2];
        } else {
            rgb[0] = (1.0 - comps[0]) * (1.0 - comps[3]);
            rgb[1] = (1.0 - comps[1]) * (1.0 - comps[3]);
            rgb[2] = (1.0 - comps[2]) * (1.0 - comps[3]);
        }
        for (c = 0u; c < 3u; ++c) {
            if (rgb[c] < 0.0) rgb[c] = 0.0;
            if (rgb[c] > 1.0) rgb[c] = 1.0;
        }
        if (!qw_pdf_view_shading_add_stop(shading, t, rgb)) {
            qw_buffer_free(&buffer);
            return 0;
        }
    }
    qw_buffer_free(&buffer);
    return shading->stop_count >= 2;
}

static QwPdfObj *qw_pdf_view_scope_shading_dict(QwPdfDocument *document,
                                                QwPdfObj *resources,
                                                const char *name) {
    QwPdfObj *shadings;
    size_t i;

    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return NULL;
    }
    shadings = qw_pdf_resolve(document,
                              qw_pdf_dict_get(document, resources, "Shading"));
    if (shadings == NULL || shadings->kind != QW_PDF_DICT) {
        return NULL;
    }
    for (i = 0u; i < shadings->value.dict.count; ++i) {
        if (strcmp(shadings->value.dict.entries[i].key, name) == 0) {
            return qw_pdf_resolve(document,
                                  shadings->value.dict.entries[i].value);
        }
    }
    return NULL;
}

QwStatus qw_pdf_view_shading_in_scope(const QwPdfViewDoc *doc,
                                      const QwPdfViewScope *scope,
                                      const char *name,
                                      QwPdfViewShading *out_shading) {
    QwPdfObj *resources;
    QwPdfObj *shading;
    QwPdfObj *coords;
    QwPdfObj *extend;
    QwPdfObj *function;
    size_t i;

    if (doc == NULL || doc->document == NULL || scope == NULL ||
        name == NULL || out_shading == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = scope->resources;
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    shading = qw_pdf_view_scope_shading_dict(doc->document, resources, name);
    if (shading == NULL ||
        (shading->kind != QW_PDF_DICT && shading->kind != QW_PDF_STREAM)) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(out_shading, 0, sizeof(*out_shading));
    out_shading->type = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_dict_get(doc->document, shading, "ShadingType"),
        0);
    coords = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, shading, "Coords"));
    if (coords != NULL && coords->kind == QW_PDF_ARRAY) {
        size_t needed = out_shading->type == 3 ? 6u : 4u;
        if (coords->value.array.count >= needed) {
            for (i = 0u; i < needed; ++i) {
                out_shading->coords[i] = qw_pdf_obj_number(
                    doc->document, qw_pdf_array_get(doc->document, coords, i),
                    0.0);
            }
        }
    }
    extend = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, shading, "Extend"));
    if (extend != NULL && extend->kind == QW_PDF_ARRAY &&
        extend->value.array.count == 2u) {
        size_t e;
        for (e = 0u; e < 2u; ++e) {
            QwPdfObj *flag = qw_pdf_resolve(
                doc->document, qw_pdf_array_get(doc->document, extend, e));
            out_shading->extend[e] =
                flag != NULL && flag->kind == QW_PDF_BOOL &&
                flag->value.boolean != 0;
        }
    }
    function = qw_pdf_resolve(doc->document,
                              qw_pdf_dict_get(doc->document, shading,
                                              "Function"));
    if (function != NULL && (function->kind == QW_PDF_DICT ||
                             function->kind == QW_PDF_STREAM)) {
        QwPdfObj *function_dict =
            function->kind == QW_PDF_STREAM
                ? qw_pdf_stream_dict_get(doc->document, function,
                                         "FunctionType")
                : qw_pdf_dict_get(doc->document, function, "FunctionType");
        int function_type = (int)qw_pdf_obj_int(doc->document, function_dict, 0);
        if (function_type == 2) {
            out_shading->exponent = qw_pdf_obj_number(
                doc->document, qw_pdf_dict_get(doc->document, function, "N"),
                1.0);
            qw_pdf_view_shading_colour(
                doc->document,
                qw_pdf_dict_get(doc->document, function, "C0"), 0.0,
                out_shading->c0);
            qw_pdf_view_shading_colour(
                doc->document,
                qw_pdf_dict_get(doc->document, function, "C1"), 1.0,
                out_shading->c1);
            out_shading->has_ramp = 1;
            (void)qw_pdf_view_shading_add_stop(out_shading, 0.0,
                                               out_shading->c0);
            (void)qw_pdf_view_shading_add_stop(out_shading, 1.0,
                                               out_shading->c1);
        } else if (function_type == 0) {
            out_shading->has_ramp = qw_pdf_view_shading_sampled(
                doc->document, function, out_shading);
            if (out_shading->has_ramp) {
                memcpy(out_shading->c0, out_shading->stop_rgb[0],
                       sizeof(out_shading->c0));
                memcpy(out_shading->c1,
                       out_shading->stop_rgb[out_shading->stop_count - 1],
                       sizeof(out_shading->c1));
                out_shading->exponent = 1.0;
            }
        } else if (function_type == 3) {
            out_shading->has_ramp = qw_pdf_view_shading_stitch(
                doc->document, function, out_shading);
            if (out_shading->has_ramp) {
                memcpy(out_shading->c0, out_shading->stop_rgb[0],
                       sizeof(out_shading->c0));
                memcpy(out_shading->c1,
                       out_shading->stop_rgb[out_shading->stop_count - 1],
                       sizeof(out_shading->c1));
                out_shading->exponent = 1.0;
            }
        }
    }
    return QW_STATUS_OK;
}

static QwPdfObj *qw_pdf_view_scope_pattern_stream(QwPdfDocument *document,
                                                  QwPdfObj *resources,
                                                  const char *name) {
    QwPdfObj *patterns;
    size_t i;

    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return NULL;
    }
    patterns = qw_pdf_resolve(document,
                              qw_pdf_dict_get(document, resources, "Pattern"));
    if (patterns == NULL || patterns->kind != QW_PDF_DICT) {
        return NULL;
    }
    for (i = 0u; i < patterns->value.dict.count; ++i) {
        if (strcmp(patterns->value.dict.entries[i].key, name) == 0) {
            return qw_pdf_resolve(document,
                                  patterns->value.dict.entries[i].value);
        }
    }
    return NULL;
}

QwStatus qw_pdf_view_pattern_in_scope(const QwPdfViewDoc *doc,
                                      const QwPdfViewScope *scope,
                                      const char *name,
                                      QwPdfViewPattern *out_pattern) {
    QwPdfObj *pattern;
    QwPdfObj *bbox;
    QwPdfObj *matrix;
    QwBuffer buffer;
    QwError error;
    uint8_t *copy;
    size_t i;

    if (doc == NULL || doc->document == NULL || scope == NULL ||
        name == NULL || out_pattern == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    pattern = qw_pdf_view_scope_pattern_stream(doc->document,
                                               scope->resources, name);
    if (pattern == NULL || pattern->kind != QW_PDF_STREAM) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    memset(out_pattern, 0, sizeof(*out_pattern));
    out_pattern->type = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "PatternType"), 0);
    out_pattern->paint_type = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "PaintType"), 1);
    out_pattern->tiling_type = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "TilingType"), 1);
    out_pattern->xstep = qw_pdf_obj_number(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "XStep"), 0.0);
    out_pattern->ystep = qw_pdf_obj_number(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "YStep"), 0.0);
    bbox = qw_pdf_resolve(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "BBox"));
    if (bbox != NULL && bbox->kind == QW_PDF_ARRAY &&
        bbox->value.array.count == 4u) {
        for (i = 0u; i < 4u; ++i) {
            out_pattern->bbox[i] = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, bbox, i), 0.0);
        }
    }
    matrix = qw_pdf_resolve(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "Matrix"));
    if (matrix != NULL && matrix->kind == QW_PDF_ARRAY &&
        matrix->value.array.count == 6u) {
        out_pattern->has_matrix = 1;
        out_pattern->matrix.a = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 0u), 1.0);
        out_pattern->matrix.b = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 1u), 0.0);
        out_pattern->matrix.c = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 2u), 0.0);
        out_pattern->matrix.d = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 3u), 1.0);
        out_pattern->matrix.e = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 4u), 0.0);
        out_pattern->matrix.f = qw_pdf_obj_number(
            doc->document, qw_pdf_array_get(doc->document, matrix, 5u), 0.0);
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (qw_pdf_stream_decode(doc->document, pattern, &buffer, &error) !=
        QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_DECODE;
    }
    copy = (uint8_t *)qw_arena_alloc(doc->arena,
                                     buffer.size == 0u ? 1u : buffer.size, 1);
    if (copy == NULL) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (buffer.size > 0u) {
        memcpy(copy, buffer.data, buffer.size);
    }
    out_pattern->content = copy;
    out_pattern->content_size = buffer.size;
    qw_buffer_free(&buffer);
    return QW_STATUS_OK;
}

QwStatus qw_pdf_view_scope_pattern(const QwPdfViewDoc *doc, size_t index,
                                   const QwPdfViewScope *parent,
                                   const char *name,
                                   QwPdfViewScope **out_scope) {
    const QwPdfPage *page;
    QwPdfObj *resources;
    QwPdfObj *pattern;
    QwPdfObj *pattern_resources;

    if (doc == NULL || doc->document == NULL || out_scope == NULL ||
        name == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    resources = qw_pdf_view_scope_dict(doc->document, page, parent);
    if (resources == NULL || resources->kind != QW_PDF_DICT) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pattern = qw_pdf_view_scope_pattern_stream(doc->document, resources, name);
    if (pattern == NULL || pattern->kind != QW_PDF_STREAM) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    pattern_resources = qw_pdf_resolve(
        doc->document, qw_pdf_stream_dict_get(doc->document, pattern,
                                              "Resources"));
    if (pattern_resources == NULL ||
        pattern_resources->kind != QW_PDF_DICT) {
        pattern_resources = resources;
    }
    return qw_pdf_view_scope_alloc((QwPdfViewDoc *)doc, parent,
                                   pattern_resources, out_scope);
}

#define QW_PDF_VIEW_MESH_MAX_VERTICES 4096u

static int qw_pdf_view_bits(const uint8_t *data, size_t size, size_t *bit,
                            int count, uint32_t *out) {
    uint32_t value = 0u;
    int i;
    for (i = 0; i < count; ++i) {
        size_t index = *bit >> 3;
        if (index >= size) {
            return 0;
        }
        value = (value << 1) |
                ((uint32_t)(data[index] >> (7u - (*bit & 7u))) & 1u);
        ++*bit;
    }
    *out = value;
    return 1;
}

static double qw_pdf_view_mesh_decode(uint32_t raw, int bits, double low,
                                      double high) {
    double maximum = bits >= 32 ? 4294967295.0 : (double)((1ull << bits) - 1ull);
    return low + (double)raw / maximum * (high - low);
}

static void qw_pdf_view_mesh_colour(const double *components, size_t count,
                                    double rgb[3]) {
    if (count == 1u) {
        rgb[0] = components[0];
        rgb[1] = components[0];
        rgb[2] = components[0];
    } else if (count == 3u) {
        rgb[0] = components[0];
        rgb[1] = components[1];
        rgb[2] = components[2];
    } else {
        rgb[0] = (1.0 - components[0]) * (1.0 - components[3]);
        rgb[1] = (1.0 - components[1]) * (1.0 - components[3]);
        rgb[2] = (1.0 - components[2]) * (1.0 - components[3]);
    }
}

static int qw_pdf_view_mesh_read_vertex(const uint8_t *data, size_t size,
                                        size_t *bit, int bits_coordinate,
                                        int bits_component, size_t components,
                                        const double *ranges,
                                        QwPdfViewMeshVertex *out) {
    uint32_t raw;
    double component_values[4];
    size_t c;

    if (!qw_pdf_view_bits(data, size, bit, bits_coordinate, &raw)) {
        return 0;
    }
    out->x = qw_pdf_view_mesh_decode(raw, bits_coordinate, ranges[0],
                                     ranges[1]);
    if (!qw_pdf_view_bits(data, size, bit, bits_coordinate, &raw)) {
        return 0;
    }
    out->y = qw_pdf_view_mesh_decode(raw, bits_coordinate, ranges[2],
                                     ranges[3]);
    for (c = 0u; c < components; ++c) {
        if (!qw_pdf_view_bits(data, size, bit, bits_component, &raw)) {
            return 0;
        }
        component_values[c] = qw_pdf_view_mesh_decode(
            raw, bits_component, ranges[4u + 2u * c],
            ranges[4u + 2u * c + 1u]);
    }
    qw_pdf_view_mesh_colour(component_values, components, out->rgb);
    return 1;
}

static void qw_pdf_view_mesh_bezier(double out[2], const double p0[2],
                                    const double p1[2], const double p2[2],
                                    const double p3[2], double t) {
    double u = 1.0 - t;
    double b0 = u * u * u;
    double b1 = 3.0 * u * u * t;
    double b2 = 3.0 * u * t * t;
    double b3 = t * t * t;
    out[0] = b0 * p0[0] + b1 * p1[0] + b2 * p2[0] + b3 * p3[0];
    out[1] = b0 * p0[1] + b1 * p1[1] + b2 * p2[1] + b3 * p3[1];
}

QwStatus qw_pdf_view_mesh_in_scope(const QwPdfViewDoc *doc,
                                   const QwPdfViewScope *scope,
                                   const char *name,
                                   QwPdfViewMesh *out_mesh) {
    QwPdfObj *shading;
    QwPdfObj *decode;
    QwBuffer buffer;
    QwError error;
    size_t bit = 0u;
    int shading_type;
    int bits_coordinate;
    int bits_component;
    int bits_flag = 0;
    size_t components;
    size_t vertex_count = 0u;
    size_t triangle_count = 0u;
    QwPdfViewMeshVertex *vertices;
    QwPdfViewMeshTriangle *triangles;
    double ranges[16];
    size_t range_count;

    if (doc == NULL || doc->document == NULL || scope == NULL ||
        name == NULL || out_mesh == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    if (scope->doc != doc) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    shading = qw_pdf_view_scope_shading_dict(doc->document, scope->resources,
                                             name);
    if (shading == NULL) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    shading_type = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_dict_get(doc->document, shading, "ShadingType"),
        0);
    if (shading_type != 4 && shading_type != 5 && shading_type != 6 &&
        shading_type != 7) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    {
        QwPdfObj *color_space = qw_pdf_resolve(
            doc->document, qw_pdf_dict_get(doc->document, shading,
                                           "ColorSpace"));
        const char *cs_name = qw_pdf_obj_name(doc->document, color_space);
        if (cs_name == NULL) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        if (strcmp(cs_name, "DeviceRGB") == 0 ||
            strcmp(cs_name, "CalRGB") == 0) {
            components = 3u;
        } else if (strcmp(cs_name, "DeviceGray") == 0 ||
                   strcmp(cs_name, "CalGray") == 0) {
            components = 1u;
        } else if (strcmp(cs_name, "DeviceCMYK") == 0) {
            components = 4u;
        } else {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    bits_coordinate = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_dict_get(doc->document, shading,
                                       "BitsPerCoordinate"), 0);
    bits_component = (int)qw_pdf_obj_int(
        doc->document, qw_pdf_dict_get(doc->document, shading,
                                       "BitsPerComponent"), 0);
    if (bits_coordinate <= 0 || bits_coordinate > 32 ||
        bits_component <= 0 || bits_component > 32) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    if (shading_type == 4 || shading_type == 6 || shading_type == 7) {
        bits_flag = (int)qw_pdf_obj_int(
            doc->document, qw_pdf_dict_get(doc->document, shading,
                                           "BitsPerFlag"), 0);
        if (bits_flag <= 0 || bits_flag > 8) {
            return QW_STATUS_ERR_UNSUPPORTED;
        }
    }
    decode = qw_pdf_resolve(doc->document,
                            qw_pdf_dict_get(doc->document, shading,
                                            "Decode"));
    range_count = 0u;
    if (decode != NULL && decode->kind == QW_PDF_ARRAY) {
        range_count = decode->value.array.count;
        if (range_count > 16u) range_count = 16u;
        for (size_t r = 0u; r < range_count; ++r) {
            ranges[r] = qw_pdf_obj_number(
                doc->document, qw_pdf_array_get(doc->document, decode, r), 0.0);
        }
    }
    if (range_count < 4u + 2u * components) {
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    qw_error_clear(&error);
    qw_buffer_init(&buffer);
    if (qw_pdf_stream_decode(doc->document, shading, &buffer, &error) !=
        QW_STATUS_OK) {
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_DECODE;
    }
    vertices = (QwPdfViewMeshVertex *)calloc(QW_PDF_VIEW_MESH_MAX_VERTICES,
                                             sizeof(QwPdfViewMeshVertex));
    triangles = (QwPdfViewMeshTriangle *)calloc(QW_PDF_VIEW_MESH_MAX_VERTICES,
                                                sizeof(QwPdfViewMeshTriangle));
    if (vertices == NULL || triangles == NULL) {
        free(vertices);
        free(triangles);
        qw_buffer_free(&buffer);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    if (shading_type == 4) {
        size_t pending[3];
        size_t pending_count = 0u;

        while (bit + (size_t)bits_flag < buffer.size * 8u) {
            uint32_t flag;
            QwPdfViewMeshVertex vertex;
            size_t index;

            if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit, bits_flag,
                                  &flag)) {
                break;
            }
            if (flag > 2u || vertex_count >= QW_PDF_VIEW_MESH_MAX_VERTICES) {
                break;
            }
            if (!qw_pdf_view_mesh_read_vertex(
                    buffer.data, buffer.size, &bit, bits_coordinate,
                    bits_component, components, ranges, &vertex)) {
                break;
            }
            index = vertex_count;
            vertices[vertex_count++] = vertex;
            if (pending_count < 3u) {
                pending[pending_count++] = index;
            }
            if (pending_count == 3u) {
                triangles[triangle_count].v0 = (uint32_t)pending[0];
                triangles[triangle_count].v1 = (uint32_t)pending[1];
                triangles[triangle_count].v2 = (uint32_t)pending[2];
                ++triangle_count;
                if (flag == 0u) {
                    pending_count = 0u;
                } else {
                    pending[0] = pending[1];
                    pending[1] = pending[2];
                    pending_count = 2u;
                }
            }
        }
    } else if (shading_type == 6) {
        /* Coons patch: 12 boundary control points clockwise, then four corner
         * colours; each patch is byte aligned after its colour values. */
        const int resolution = 6;
        while (bit + (size_t)bits_flag < buffer.size * 8u &&
               vertex_count + (size_t)((resolution + 1) * (resolution + 1)) <=
                   QW_PDF_VIEW_MESH_MAX_VERTICES) {
            uint32_t flag;
            double grid[4][4][2];
            double colours[4][3];
            size_t row;
            size_t column;
            size_t base;
            int corner;

            if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit, bits_flag,
                                  &flag)) {
                break;
            }
            if (flag != 0u) {
                break;
            }
            for (row = 0u; row < 12u; ++row) {
                uint32_t raw_x;
                uint32_t raw_y;
                double x;
                double y;
                size_t index_row;
                size_t index_column;
                if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                      bits_coordinate, &raw_x)) {
                    break;
                }
                if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                      bits_coordinate, &raw_y)) {
                    break;
                }
                x = qw_pdf_view_mesh_decode(raw_x, bits_coordinate, ranges[0],
                                            ranges[1]);
                y = qw_pdf_view_mesh_decode(raw_y, bits_coordinate, ranges[2],
                                            ranges[3]);
                if (row < 4u) {
                    index_row = 0u;
                    index_column = row;
                } else if (row < 7u) {
                    index_row = row - 3u;
                    index_column = 3u;
                } else if (row < 10u) {
                    index_row = 3u;
                    index_column = 9u - row;
                } else {
                    index_row = 12u - row;
                    index_column = 0u;
                }
                grid[index_row][index_column][0] = x;
                grid[index_row][index_column][1] = y;
            }
            if (row < 12u) {
                break;
            }
            /* Interior control points from the Coons boundary. */
            for (row = 1u; row < 3u; ++row) {
                for (column = 1u; column < 3u; ++column) {
                    double u = (double)column / 3.0;
                    double v = (double)row / 3.0;
                    double top[2];
                    double bottom[2];
                    double left[2];
                    double right[2];
                    double corner_tl[2] = {grid[0][0][0], grid[0][0][1]};
                    double corner_tr[2] = {grid[0][3][0], grid[0][3][1]};
                    double corner_bl[2] = {grid[3][0][0], grid[3][0][1]};
                    double corner_br[2] = {grid[3][3][0], grid[3][3][1]};
                    qw_pdf_view_mesh_bezier(top, corner_tl, grid[0][1],
                                            grid[0][2], corner_tr, u);
                    qw_pdf_view_mesh_bezier(bottom, corner_bl, grid[3][1],
                                            grid[3][2], corner_br, u);
                    qw_pdf_view_mesh_bezier(left, corner_tl, grid[1][0],
                                            grid[2][0], corner_bl, v);
                    qw_pdf_view_mesh_bezier(right, corner_tr, grid[1][3],
                                            grid[2][3], corner_br, v);
                    grid[row][column][0] =
                        (1.0 - v) * top[0] + v * bottom[0] +
                        (1.0 - u) * left[0] + u * right[0] -
                        ((1.0 - u) * (1.0 - v) * corner_tl[0] +
                         u * (1.0 - v) * corner_tr[0] +
                         (1.0 - u) * v * corner_bl[0] + u * v * corner_br[0]);
                    grid[row][column][1] =
                        (1.0 - v) * top[1] + v * bottom[1] +
                        (1.0 - u) * left[1] + u * right[1] -
                        ((1.0 - u) * (1.0 - v) * corner_tl[1] +
                         u * (1.0 - v) * corner_tr[1] +
                         (1.0 - u) * v * corner_bl[1] + u * v * corner_br[1]);
                }
            }
            /* Four corner colours: TL, TR, BR, BL. */
            for (corner = 0; corner < 4; ++corner) {
                double components_value[4];
                size_t c;
                for (c = 0u; c < components; ++c) {
                    uint32_t raw;
                    if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                          bits_component, &raw)) {
                        break;
                    }
                    components_value[c] = qw_pdf_view_mesh_decode(
                        raw, bits_component, ranges[4u + 2u * c],
                        ranges[4u + 2u * c + 1u]);
                }
                if (c < components) {
                    break;
                }
                qw_pdf_view_mesh_colour(components_value, components,
                                        colours[corner]);
            }
            if (corner < 4) {
                break;
            }
            bit = (bit + 7u) & ~(size_t)7u;
            base = vertex_count;
            for (row = 0u; row <= (size_t)resolution; ++row) {
                double v = (double)row / (double)resolution;
                for (column = 0u; column <= (size_t)resolution; ++column) {
                    double u = (double)column / (double)resolution;
                    double top[2];
                    double bottom[2];
                    double left[2];
                    double right[2];
                    double corner_tl[2] = {grid[0][0][0], grid[0][0][1]};
                    double corner_tr[2] = {grid[0][3][0], grid[0][3][1]};
                    double corner_bl[2] = {grid[3][0][0], grid[3][0][1]};
                    double corner_br[2] = {grid[3][3][0], grid[3][3][1]};
                    QwPdfViewMeshVertex *vertex =
                        &vertices[vertex_count];
                    size_t c;
                    qw_pdf_view_mesh_bezier(top, corner_tl, grid[0][1],
                                            grid[0][2], corner_tr, u);
                    qw_pdf_view_mesh_bezier(bottom, corner_bl, grid[3][1],
                                            grid[3][2], corner_br, u);
                    qw_pdf_view_mesh_bezier(left, corner_tl, grid[1][0],
                                            grid[2][0], corner_bl, v);
                    qw_pdf_view_mesh_bezier(right, corner_tr, grid[1][3],
                                            grid[2][3], corner_br, v);
                    vertex->x =
                        (1.0 - v) * top[0] + v * bottom[0] +
                        (1.0 - u) * left[0] + u * right[0] -
                        ((1.0 - u) * (1.0 - v) * corner_tl[0] +
                         u * (1.0 - v) * corner_tr[0] +
                         (1.0 - u) * v * corner_bl[0] + u * v * corner_br[0]);
                    vertex->y =
                        (1.0 - v) * top[1] + v * bottom[1] +
                        (1.0 - u) * left[1] + u * right[1] -
                        ((1.0 - u) * (1.0 - v) * corner_tl[1] +
                         u * (1.0 - v) * corner_tr[1] +
                         (1.0 - u) * v * corner_bl[1] + u * v * corner_br[1]);
                    for (c = 0u; c < 3u; ++c) {
                        double tl = colours[0][c];
                        double tr = colours[1][c];
                        double br = colours[2][c];
                        double bl = colours[3][c];
                        vertex->rgb[c] = (1.0 - u) * (1.0 - v) * tl +
                                         u * (1.0 - v) * tr +
                                         (1.0 - u) * v * bl + u * v * br;
                    }
                    ++vertex_count;
                }
            }
            for (row = 0u; row < (size_t)resolution; ++row) {
                for (column = 0u; column < (size_t)resolution; ++column) {
                    uint32_t v0 = (uint32_t)(base + row * (resolution + 1) +
                                             column);
                    uint32_t v1 = v0 + 1u;
                    uint32_t v2 = (uint32_t)(base + (row + 1) *
                                                 (resolution + 1) +
                                             column);
                    uint32_t v3 = v2 + 1u;
                    triangles[triangle_count].v0 = v0;
                    triangles[triangle_count].v1 = v1;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                    triangles[triangle_count].v0 = v1;
                    triangles[triangle_count].v1 = v3;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                }
            }
        }
    } else if (shading_type == 7) {
        /* Tensor-product patch: 16 control points in the ISO order, four
         * corner colours, patch byte alignment. */
        static const int order_i[16] = {0, 0, 0, 0, 1, 2, 3, 3,
                                        3, 3, 2, 1, 1, 1, 2, 2};
        static const int order_j[16] = {0, 1, 2, 3, 3, 3, 3, 2,
                                        1, 0, 0, 0, 1, 2, 2, 1};
        const int resolution = 6;

        while (bit + (size_t)bits_flag < buffer.size * 8u &&
               vertex_count + (size_t)((resolution + 1) * (resolution + 1)) <=
                   QW_PDF_VIEW_MESH_MAX_VERTICES) {
            uint32_t flag;
            double grid[4][4][2];
            double colours[4][3];
            size_t point;
            size_t row;
            size_t column;
            size_t base;
            int corner;

            if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit, bits_flag,
                                  &flag)) {
                break;
            }
            if (flag != 0u) {
                break;
            }
            for (point = 0u; point < 16u; ++point) {
                uint32_t raw_x;
                uint32_t raw_y;
                if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                      bits_coordinate, &raw_x) ||
                    !qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                      bits_coordinate, &raw_y)) {
                    break;
                }
                grid[order_i[point]][order_j[point]][0] =
                    qw_pdf_view_mesh_decode(raw_x, bits_coordinate, ranges[0],
                                            ranges[1]);
                grid[order_i[point]][order_j[point]][1] =
                    qw_pdf_view_mesh_decode(raw_y, bits_coordinate, ranges[2],
                                            ranges[3]);
            }
            if (point < 16u) {
                break;
            }
            for (corner = 0; corner < 4; ++corner) {
                double components_value[4];
                size_t c;
                for (c = 0u; c < components; ++c) {
                    uint32_t raw;
                    if (!qw_pdf_view_bits(buffer.data, buffer.size, &bit,
                                          bits_component, &raw)) {
                        break;
                    }
                    components_value[c] = qw_pdf_view_mesh_decode(
                        raw, bits_component, ranges[4u + 2u * c],
                        ranges[4u + 2u * c + 1u]);
                }
                if (c < components) {
                    break;
                }
                qw_pdf_view_mesh_colour(components_value, components,
                                        colours[corner]);
            }
            if (corner < 4) {
                break;
            }
            bit = (bit + 7u) & ~(size_t)7u;
            base = vertex_count;
            for (row = 0u; row <= (size_t)resolution; ++row) {
                double v = (double)row / (double)resolution;
                double bv[4];
                size_t c;
                bv[0] = (1.0 - v) * (1.0 - v) * (1.0 - v);
                bv[1] = 3.0 * (1.0 - v) * (1.0 - v) * v;
                bv[2] = 3.0 * (1.0 - v) * v * v;
                bv[3] = v * v * v;
                for (column = 0u; column <= (size_t)resolution; ++column) {
                    double u = (double)column / (double)resolution;
                    double bu[4];
                    QwPdfViewMeshVertex *vertex = &vertices[vertex_count];
                    bu[0] = (1.0 - u) * (1.0 - u) * (1.0 - u);
                    bu[1] = 3.0 * (1.0 - u) * (1.0 - u) * u;
                    bu[2] = 3.0 * (1.0 - u) * u * u;
                    bu[3] = u * u * u;
                    vertex->x = 0.0;
                    vertex->y = 0.0;
                    for (c = 0u; c < 4u; ++c) {
                        size_t d;
                        for (d = 0u; d < 4u; ++d) {
                            double weight = bu[c] * bv[d];
                            vertex->x += weight * grid[c][d][0];
                            vertex->y += weight * grid[c][d][1];
                        }
                    }
                    for (c = 0u; c < 3u; ++c) {
                        double tl = colours[0][c];
                        double tr = colours[1][c];
                        double br = colours[2][c];
                        double bl = colours[3][c];
                        vertex->rgb[c] = (1.0 - u) * (1.0 - v) * tl +
                                         u * (1.0 - v) * tr +
                                         (1.0 - u) * v * bl + u * v * br;
                    }
                    ++vertex_count;
                }
            }
            for (row = 0u; row < (size_t)resolution; ++row) {
                for (column = 0u; column < (size_t)resolution; ++column) {
                    uint32_t v0 = (uint32_t)(base + row * (resolution + 1) +
                                             column);
                    uint32_t v1 = v0 + 1u;
                    uint32_t v2 = (uint32_t)(base + (row + 1) *
                                                 (resolution + 1) +
                                             column);
                    uint32_t v3 = v2 + 1u;
                    triangles[triangle_count].v0 = v0;
                    triangles[triangle_count].v1 = v1;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                    triangles[triangle_count].v0 = v1;
                    triangles[triangle_count].v1 = v3;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                }
            }
        }
    } else {
        long long vertices_per_row = qw_pdf_obj_int(
            doc->document, qw_pdf_dict_get(doc->document, shading,
                                           "VerticesPerRow"), 0);
        size_t row;
        size_t rows;

        if (vertices_per_row < 2 ||
            vertices_per_row > (long long)QW_PDF_VIEW_MESH_MAX_VERTICES) {
            free(vertices);
            free(triangles);
            qw_buffer_free(&buffer);
            return QW_STATUS_ERR_UNSUPPORTED;
        }
        while (vertex_count < QW_PDF_VIEW_MESH_MAX_VERTICES) {
            QwPdfViewMeshVertex vertex;
            size_t needed = (size_t)bits_coordinate * 2u +
                            (size_t)bits_component * components;
            if (bit + needed > buffer.size * 8u) {
                break;
            }
            if (!qw_pdf_view_mesh_read_vertex(
                    buffer.data, buffer.size, &bit, bits_coordinate,
                    bits_component, components, ranges, &vertex)) {
                break;
            }
            vertices[vertex_count++] = vertex;
        }
        vertex_count -= vertex_count % (size_t)vertices_per_row;
        rows = vertex_count / (size_t)vertices_per_row;
        if (rows >= 2u) {
            for (row = 0u; row + 1u < rows; ++row) {
                size_t column;
                for (column = 0u; column + 1u < (size_t)vertices_per_row;
                     ++column) {
                    uint32_t v0 = (uint32_t)(row * (size_t)vertices_per_row +
                                             column);
                    uint32_t v1 = v0 + 1u;
                    uint32_t v2 = (uint32_t)((row + 1u) *
                                                 (size_t)vertices_per_row +
                                             column);
                    uint32_t v3 = v2 + 1u;
                    if (triangle_count + 2u > QW_PDF_VIEW_MESH_MAX_VERTICES) {
                        break;
                    }
                    triangles[triangle_count].v0 = v0;
                    triangles[triangle_count].v1 = v1;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                    triangles[triangle_count].v0 = v1;
                    triangles[triangle_count].v1 = v3;
                    triangles[triangle_count].v2 = v2;
                    ++triangle_count;
                }
            }
        }
    }
    qw_buffer_free(&buffer);
    if (triangle_count == 0u) {
        free(vertices);
        free(triangles);
        return QW_STATUS_ERR_UNSUPPORTED;
    }
    out_mesh->type = shading_type;
    out_mesh->vertices = vertices;
    out_mesh->vertex_count = vertex_count;
    out_mesh->triangles = triangles;
    out_mesh->triangle_count = triangle_count;
    return QW_STATUS_OK;
}

void qw_pdf_view_mesh_free(QwPdfViewMesh *mesh) {
    if (mesh == NULL) {
        return;
    }
    free(mesh->vertices);
    free(mesh->triangles);
    memset(mesh, 0, sizeof(*mesh));
}
