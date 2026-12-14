#include "view_private.h"

char *qw_pdf_view_strdup(const char *text) {
    size_t length;
    char *copy;

    if (text == NULL) {
        return NULL;
    }
    length = strlen(text);
    copy = (char *)malloc(length + 1u);
    if (copy != NULL) {
        memcpy(copy, text, length + 1u);
    }
    return copy;
}

static void qw_pdf_view_free_runs(QwPdfViewRun *runs, size_t count) {
    size_t i;

    if (runs == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        free((void *)runs[i].text);
        free((void *)runs[i].font_name);
        free((void *)runs[i].image_media_type);
        free((void *)runs[i].image_data);
    }
    free(runs);
}

QwStatus qw_pdf_view_page_text(QwPdfViewDoc *doc, size_t index,
                               QwPdfViewPageText *out_text) {
    const QwPdfPage *page;
    QwPdfPageText page_text;
    QwArena *arena;
    QwStatus status;

    if (doc == NULL || out_text == NULL || doc->document == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    if (doc->lock != QW_PDF_VIEW_UNLOCKED) {
        return QW_STATUS_ERR_SECURITY;
    }
    page = qw_pdf_page(doc->document, index);
    if (page == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    memset(out_text, 0, sizeof(*out_text));
    out_text->struct_size = sizeof(*out_text);
    arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (arena == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    memset(&page_text, 0, sizeof(page_text));
    status = qw_pdf_extract_text(doc->document, page, arena, &page_text, NULL);
    if (status == QW_STATUS_OK && page_text.run_count > 0u) {
        size_t estimate = page_text.run_count * sizeof(QwPdfViewRun);
        size_t estimate_index;
        QwPdfViewRun *runs;

        for (estimate_index = 0u; estimate_index < page_text.run_count;
             ++estimate_index) {
            const QwPdfTextRun *source = &page_text.runs[estimate_index];
            if (source->text != NULL) estimate += strlen(source->text) + 1u;
            if (source->font_name != NULL) estimate += strlen(source->font_name) + 1u;
            if (source->image_media_type != NULL)
                estimate += strlen(source->image_media_type) + 1u;
            if (source->is_image && source->image_data != NULL)
                estimate += source->image_size;
        }
        if (!qw_pdf_view_budget_ok(doc, estimate)) {
            qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
            return QW_STATUS_ERR_RESOURCE_LIMIT;
        }
        runs =
            (QwPdfViewRun *)calloc(page_text.run_count, sizeof(QwPdfViewRun));
        size_t i;
        double line_y0 = 0.0;
        double line_y1 = 0.0;
        double text_key = 0.0;
        size_t line_id = 0u;
        size_t text_line_id = 0u;
        int have_line = 0;
        int have_text_line = 0;

        if (runs == NULL) {
            qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < page_text.run_count; ++i) {
            const QwPdfTextRun *source = &page_text.runs[i];
            QwPdfViewRun *run = &runs[i];

            run->bbox.x0 = source->bbox.x0;
            run->bbox.y0 = source->bbox.y0;
            run->bbox.x1 = source->bbox.x1;
            run->bbox.y1 = source->bbox.y1;
            run->font_size = source->font_size;
            run->color = source->color;
            run->origin_x = source->origin_x;
            run->origin_y = source->origin_y;
            run->tm_a = source->tm_a;
            run->tm_b = source->tm_b;
            run->tm_c = source->tm_c;
            run->tm_d = source->tm_d;
            run->is_image = source->is_image;
            run->image_width = source->image_width;
            run->image_height = source->image_height;
            if (source->is_image && source->image_data != NULL &&
                source->image_size > 0u) {
                uint8_t *copy = (uint8_t *)malloc(source->image_size);
                if (copy == NULL) {
                    qw_pdf_view_free_runs(runs, page_text.run_count);
                    qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                memcpy(copy, source->image_data, source->image_size);
                run->image_data = copy;
                run->image_size = source->image_size;
            }
            run->text = qw_pdf_view_strdup(source->text);
            run->font_name = qw_pdf_view_strdup(source->font_name);
            run->image_media_type =
                qw_pdf_view_strdup(source->image_media_type);
            if ((source->text != NULL && run->text == NULL) ||
                (source->font_name != NULL && run->font_name == NULL) ||
                (source->image_media_type != NULL &&
                 run->image_media_type == NULL)) {
                qw_pdf_view_free_runs(runs, page_text.run_count);
                qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }

            if (run->text != NULL && !run->is_image) {
                double width = run->bbox.x1 - run->bbox.x0;
                double height = run->bbox.y1 - run->bbox.y0;
                int vertical;
                if (fabs(run->tm_a) + fabs(run->tm_b) > 0.0) {
                    vertical = fabs(run->tm_b) > fabs(run->tm_a);
                } else {
                    vertical = height > width;
                }
                double key = vertical ? (run->bbox.x0 + run->bbox.x1) * 0.5
                                      : (run->bbox.y0 + run->bbox.y1) * 0.5;
                double tolerance = vertical ? width * 0.5 : height * 0.5;
                if (tolerance < 2.0) {
                    tolerance = 2.0;
                }
                if (!have_text_line || fabs(key - text_key) > tolerance) {
                    if (have_text_line) {
                        ++text_line_id;
                    }
                    text_key = key;
                    have_text_line = 1;
                }
                run->line_id = text_line_id;
                line_id = text_line_id;
                have_line = 1;
                line_y0 = run->bbox.y0;
                line_y1 = run->bbox.y1;
                continue;
            }
            if (!have_line) {
                have_line = 1;
                line_id = 0u;
                line_y0 = run->bbox.y0;
                line_y1 = run->bbox.y1;
            } else {
                double height = run->bbox.y1 - run->bbox.y0;
                double line_height = line_y1 - line_y0;
                double overlap_top =
                    run->bbox.y1 < line_y1 ? run->bbox.y1 : line_y1;
                double overlap_bottom =
                    run->bbox.y0 > line_y0 ? run->bbox.y0 : line_y0;
                double overlap = overlap_top - overlap_bottom;
                double shorter = height < line_height ? height : line_height;

                if (height <= 0.0) height = 1.0;
                if (line_height <= 0.0) line_height = 1.0;
                if (shorter <= 0.0) shorter = 1.0;
                if (overlap > 0.5 * shorter) {
                    if (run->bbox.y0 < line_y0) line_y0 = run->bbox.y0;
                    if (run->bbox.y1 > line_y1) line_y1 = run->bbox.y1;
                } else {
                    ++line_id;
                    line_y0 = run->bbox.y0;
                    line_y1 = run->bbox.y1;
                }
            }
            run->line_id = line_id;
        }
        /* Order text runs within each line by their projection along the
         * baseline direction. Extraction order follows the content stream;
         * image/placeholder runs keep their slots. */
        {
            QwPdfViewRun *sorted = (QwPdfViewRun *)malloc(
                page_text.run_count * sizeof(QwPdfViewRun));
            size_t *slots = (size_t *)malloc(page_text.run_count *
                                             sizeof(size_t));
            if (sorted != NULL && slots != NULL) {
                size_t count = 0u;
                size_t k;
                int swapped = 1;
                for (i = 0u; i < page_text.run_count; ++i) {
                    if (runs[i].text != NULL) {
                        slots[count] = i;
                        sorted[count] = runs[i];
                        ++count;
                    }
                }
                while (swapped) {
                    swapped = 0;
                    for (k = 0u; k + 1u < count; ++k) {
                        double dir_a = sqrt(sorted[k].tm_a * sorted[k].tm_a +
                                            sorted[k].tm_b * sorted[k].tm_b);
                        double dir_b = sqrt(sorted[k + 1u].tm_a *
                                                sorted[k + 1u].tm_a +
                                            sorted[k + 1u].tm_b *
                                                sorted[k + 1u].tm_b);
                        double proj_a;
                        double proj_b;
                        int later;
                        if (dir_a <= 0.0 || dir_b <= 0.0) {
                            continue;
                        }
                        proj_a = (sorted[k].origin_x * sorted[k].tm_a +
                                  sorted[k].origin_y * sorted[k].tm_b) / dir_a;
                        proj_b = (sorted[k + 1u].origin_x * sorted[k + 1u].tm_a +
                                  sorted[k + 1u].origin_y *
                                      sorted[k + 1u].tm_b) / dir_b;
                        later = sorted[k].line_id > sorted[k + 1u].line_id ||
                                (sorted[k].line_id == sorted[k + 1u].line_id &&
                                 proj_a > proj_b);
                        if (later) {
                            QwPdfViewRun tmp = sorted[k];
                            sorted[k] = sorted[k + 1u];
                            sorted[k + 1u] = tmp;
                            swapped = 1;
                        }
                    }
                }
                for (k = 0u; k < count; ++k) {
                    runs[slots[k]] = sorted[k];
                }
            }
            free(sorted);
            free(slots);
        }
        out_text->runs = runs;
        out_text->run_count = page_text.run_count;
        out_text->reserved = estimate;
        out_text->owner = doc;
        qw_pdf_view_budget_charge(doc, estimate);
    }
    qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(arena);
    return status;
}

void qw_pdf_view_page_text_free(QwPdfViewPageText *text) {
    if (text == NULL) {
        return;
    }
    qw_pdf_view_free_runs(text->runs, text->run_count);
    qw_pdf_view_budget_release(text->owner, text->reserved);
    memset(text, 0, sizeof(*text));
}

QwStatus qw_pdf_view_page_char_quads(const QwPdfViewDoc *doc,
                                     size_t page_index,
                                     QwPdfViewCharQuad **out_quads,
                                     size_t *out_count) {
    QwPdfViewPageText text;
    QwPdfViewCharQuad *quads = NULL;
    size_t count = 0u;
    size_t capacity = 0u;
    size_t i;
    QwStatus status;

    if (doc == NULL || out_quads == NULL || out_count == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_quads = NULL;
    *out_count = 0u;
    memset(&text, 0, sizeof(text));
    status = qw_pdf_view_page_text((QwPdfViewDoc *)doc, page_index, &text);
    if (status != QW_STATUS_OK) {
        return status;
    }
    for (i = 0u; i < text.run_count; ++i) {
        const QwPdfViewRun *run = &text.runs[i];
        const uint8_t *bytes = (const uint8_t *)run->text;
        size_t length = run->text != NULL ? strlen(run->text) : 0u;
        double pen_x;
        double pen_y;
        size_t pos = 0u;
        if (run->text == NULL || run->is_image || run->font_name == NULL ||
            run->font_size <= 0.0) {
            continue;
        }
        pen_x = run->origin_x != 0.0 || run->origin_y != 0.0
                    ? run->origin_x
                    : run->bbox.x0;
        pen_y = run->origin_y;
        while (pos < length) {
            size_t next = pos + 1u;
            double advance = 0.0;
            uint32_t code = 0u;
            if ((bytes[pos] & 0x80u) == 0u) {
                code = bytes[pos];
                next = pos + 1u;
            } else if ((bytes[pos] & 0xE0u) == 0xC0u && pos + 1u < length) {
                code = ((uint32_t)(bytes[pos] & 0x1Fu) << 6) |
                       (bytes[pos + 1u] & 0x3Fu);
                next = pos + 2u;
            } else if ((bytes[pos] & 0xF0u) == 0xE0u && pos + 2u < length) {
                code = ((uint32_t)(bytes[pos] & 0x0Fu) << 12) |
                       ((uint32_t)(bytes[pos + 1u] & 0x3Fu) << 6) |
                       (bytes[pos + 2u] & 0x3Fu);
                next = pos + 3u;
            } else {
                code = bytes[pos];
                next = pos + 1u;
            }
            if (qw_pdf_view_text_width(doc, page_index, run->font_name,
                                       run->font_size, bytes + pos,
                                       next - pos, &advance) != QW_STATUS_OK ||
                advance <= 0.0) {
                advance = run->bbox.x1 - run->bbox.x0;
            }
            if (capacity == count) {
                size_t grown = capacity == 0u ? 32u : capacity * 2u;
                QwPdfViewCharQuad *next_quads =
                    (QwPdfViewCharQuad *)realloc(quads,
                                                 grown * sizeof(*quads));
                if (next_quads == NULL) {
                    free(quads);
                    qw_pdf_view_page_text_free(&text);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                quads = next_quads;
                capacity = grown;
            }
            {
                double dir_x = run->tm_a;
                double dir_y = run->tm_b;
                double up_x = run->tm_c;
                double up_y = run->tm_d;
                double dir_len = sqrt(dir_x * dir_x + dir_y * dir_y);
                double up_len = sqrt(up_x * up_x + up_y * up_y);
                double height = run->font_size * 0.8;

                if (dir_len <= 0.0) {
                    dir_x = 1.0;
                    dir_y = 0.0;
                    dir_len = 1.0;
                }
                if (up_len <= 0.0) {
                    up_x = 0.0;
                    up_y = 1.0;
                    up_len = 1.0;
                }
                dir_x /= dir_len;
                dir_y /= dir_len;
                up_x /= up_len;
                up_y /= up_len;
                quads[count].corners[0].x = pen_x;
                quads[count].corners[0].y = pen_y;
                quads[count].corners[1].x = pen_x + dir_x * advance;
                quads[count].corners[1].y = pen_y + dir_y * advance;
                quads[count].corners[2].x =
                    quads[count].corners[1].x + up_x * height;
                quads[count].corners[2].y =
                    quads[count].corners[1].y + up_y * height;
                quads[count].corners[3].x =
                    quads[count].corners[0].x + up_x * height;
                quads[count].corners[3].y =
                    quads[count].corners[0].y + up_y * height;
            }
            {
                int c;
                quads[count].bbox.x0 = quads[count].corners[0].x;
                quads[count].bbox.x1 = quads[count].corners[0].x;
                quads[count].bbox.y0 = quads[count].corners[0].y;
                quads[count].bbox.y1 = quads[count].corners[0].y;
                for (c = 0; c < 4; ++c) {
                    if (quads[count].corners[c].x < quads[count].bbox.x0)
                        quads[count].bbox.x0 = quads[count].corners[c].x;
                    if (quads[count].corners[c].x > quads[count].bbox.x1)
                        quads[count].bbox.x1 = quads[count].corners[c].x;
                    if (quads[count].corners[c].y < quads[count].bbox.y0)
                        quads[count].bbox.y0 = quads[count].corners[c].y;
                    if (quads[count].corners[c].y > quads[count].bbox.y1)
                        quads[count].bbox.y1 = quads[count].corners[c].y;
                }
            }
            quads[count].line_id = run->line_id;
            quads[count].code = code;
            {
                double step_x = run->tm_a;
                double step_y = run->tm_b;
                double step_len = sqrt(step_x * step_x + step_y * step_y);
                if (step_len <= 0.0) {
                    step_x = 1.0;
                    step_y = 0.0;
                    step_len = 1.0;
                }
                pen_x += step_x / step_len * advance;
                pen_y += step_y / step_len * advance;
            }
            ++count;
            pos = next;
        }
    }
    if (count == 0u) {
        /* Fallback: visually placed text-layer runs carry no source codes. */
        for (i = 0u; i < text.run_count; ++i) {
            if (text.runs[i].text != NULL) {
                continue;
            }
            if (capacity == count) {
                size_t grown = capacity == 0u ? 8u : capacity * 2u;
                QwPdfViewCharQuad *next_quads =
                    (QwPdfViewCharQuad *)realloc(quads,
                                                 grown * sizeof(*quads));
                if (next_quads == NULL) {
                    free(quads);
                    qw_pdf_view_page_text_free(&text);
                    return QW_STATUS_ERR_OUT_OF_MEMORY;
                }
                quads = next_quads;
                capacity = grown;
            }
            quads[count].bbox = text.runs[i].bbox;
            quads[count].line_id = text.runs[i].line_id;
            quads[count].code = 0u;
            ++count;
        }
    }
    *out_quads = quads;
    *out_count = count;
    qw_pdf_view_page_text_free(&text);
    return QW_STATUS_OK;
}
