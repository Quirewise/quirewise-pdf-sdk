/*
 * Unified page layout + built-in font resolver for the display-list text
 * layout. See include/quirewise/pdf_view/pdf_view_layout.h for the contract.
 */

#include "quirewise/pdf_view/pdf_view_layout.h"

#include <stdlib.h>
#include <string.h>

#include "pdf_view_internal.h"
#include "quirewise/pdf/pdf_font_render.h"
#include "quirewise/pdf/pdf_layout_extract.h"
#include "quirewise/pdf/pdf_model.h"

struct QwPdfViewLayout {
    QwPdfDocument *document;
    QwArena *arena;
    QwPdfLayoutSnapshot *snapshot;
    QwPdfFontRenderer *fonts;
};

QwStatus qw_pdf_view_page_layout(const QwPdfViewDoc *doc, size_t page_index,
                                 QwPdfViewLayout **out_layout,
                                 QwError *error) {
    QwPdfViewLayout *layout;
    const QwPdfPage *page;
    QwError local_error;
    QwStatus status;

    if (out_layout == NULL || doc == NULL || doc->document == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/layout/invalid_argument",
                         "page layout requires a document handle and output "
                         "slot");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_layout = NULL;
    if (doc->lock != QW_PDF_VIEW_UNLOCKED)
        return QW_STATUS_ERR_SECURITY;
    page = qw_pdf_page(doc->document, page_index);
    if (page == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/layout/invalid_argument",
                         "page index is out of range");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    layout = (QwPdfViewLayout *)calloc(1u, sizeof(*layout));
    if (layout == NULL)
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    layout->document = doc->document;
    layout->arena = qw_arena_create(QW_PDF_VIEW_ARENA_BLOCK);
    if (layout->arena == NULL) {
        free(layout);
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_error_clear(&local_error);
    status = qw_pdf_layout_extract_page(doc->document, page, layout->arena,
                                        NULL, &layout->snapshot, &local_error);
    if (status == QW_STATUS_ERR_EMPTY) {
        layout->snapshot = NULL;
        status = QW_STATUS_OK;
    } else if (status != QW_STATUS_OK) {
        qw_pdf_clear_font_cache(doc->document);
        qw_arena_destroy(layout->arena);
        free(layout);
        if (error != NULL)
            *error = local_error;
        return status;
    }
    if (layout->snapshot != NULL) {
        QwPdfFontRenderOptions options;
        qw_pdf_font_render_options_init(&options);
        options.flags = 0u;
        if ((doc->font_flags & QW_PDF_VIEW_FONT_ALLOW_USER_DIRS) != 0u)
            options.flags |= QW_PDF_FONT_RENDER_ALLOW_USER_DIRS;
        if ((doc->font_flags & QW_PDF_VIEW_FONT_ALLOW_SYSTEM) != 0u)
            options.flags |= QW_PDF_FONT_RENDER_ALLOW_SYSTEM;
        if ((doc->font_flags & QW_PDF_VIEW_FONT_DETERMINISTIC) != 0u)
            options.flags |= QW_PDF_FONT_RENDER_DETERMINISTIC;
        options.user_dir_count = doc->font_user_dir_count;
        options.user_dirs = (const char *const *)doc->font_user_dirs;
        options.system_dir_count = doc->font_system_dir_count;
        options.system_dirs = (const char *const *)doc->font_system_dirs;
        qw_error_clear(&local_error);
        if (qw_pdf_font_renderer_create_ex(
                doc->document, layout->snapshot, &options, layout->arena, NULL,
                &layout->fonts, &local_error) != QW_STATUS_OK) {
            qw_pdf_layout_snapshot_release(layout->snapshot);
            qw_pdf_clear_font_cache(doc->document);
            qw_arena_destroy(layout->arena);
            free(layout);
            if (error != NULL)
                *error = local_error;
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
    }
    *out_layout = layout;
    return QW_STATUS_OK;
}

void qw_pdf_view_layout_free(QwPdfViewLayout *layout) {
    if (layout == NULL)
        return;
    if (layout->fonts != NULL)
        qw_pdf_font_renderer_destroy(&layout->fonts);
    if (layout->snapshot != NULL)
        qw_pdf_layout_snapshot_release(layout->snapshot);
    if (layout->document != NULL)
        qw_pdf_clear_font_cache(layout->document);
    if (layout->arena != NULL)
        qw_arena_destroy(layout->arena);
    free(layout);
}

const QwPdfLayoutSnapshot *qw_pdf_view_layout_snapshot(
    const QwPdfViewLayout *layout) {
    return layout != NULL ? layout->snapshot : NULL;
}

int qw_pdf_view_layout_glyph(QwPdfViewLayout *layout, uint32_t glyph_id,
                             QwPdfFontDrawGlyph *out_glyph, QwError *error) {
    if (layout == NULL || layout->fonts == NULL || layout->snapshot == NULL) {
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/layout/invalid_argument",
                         "page has no text layout to resolve");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    return qw_pdf_font_renderer_glyph(layout->fonts, glyph_id, out_glyph,
                                      error);
}

static char *layout_diag_strdup(const char *text) {
    size_t length;
    char *copy;
    if (text == NULL)
        return NULL;
    length = strlen(text) + 1u;
    copy = (char *)malloc(length);
    if (copy != NULL)
        memcpy(copy, text, length);
    return copy;
}

QwStatus qw_pdf_view_page_font_diagnostics(
    const QwPdfViewDoc *doc, size_t page_index,
    QwPdfViewFontDiagnostic **out_items, size_t *out_count, QwError *error) {
    QwPdfViewLayout *layout = NULL;
    QwPdfFontRenderDiagnostic *render_items = NULL;
    size_t render_count = 0u;
    QwPdfViewFontDiagnostic *items = NULL;
    size_t i;
    QwStatus status;

    if (out_items == NULL || out_count == NULL || doc == NULL) {
        if (out_items != NULL)
            *out_items = NULL;
        if (out_count != NULL)
            *out_count = 0u;
        if (error != NULL)
            qw_error_set(error, QW_STATUS_ERR_INVALID_ARGUMENT,
                         "pdf/view/invalid_argument",
                         "font diagnostics need a handle and output slots");
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_items = NULL;
    *out_count = 0u;
    status = qw_pdf_view_page_layout(doc, page_index, &layout, error);
    if (status != QW_STATUS_OK)
        return status;
    if (layout->fonts == NULL) {
        qw_pdf_view_layout_free(layout);
        return QW_STATUS_OK;
    }
    status = qw_pdf_font_renderer_diagnostics(layout->fonts, &render_items,
                                              &render_count);
    if (status != QW_STATUS_OK) {
        qw_pdf_view_layout_free(layout);
        if (error != NULL)
            qw_error_set(error, status, "pdf/view/out_of_memory",
                         "cannot collect font diagnostics");
        return status;
    }
    if (render_count != 0u) {
        items = (QwPdfViewFontDiagnostic *)calloc(render_count,
                                                  sizeof(*items));
        if (items == NULL) {
            qw_pdf_font_renderer_diagnostics_free(render_items, render_count);
            qw_pdf_view_layout_free(layout);
            if (error != NULL)
                qw_error_set(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                             "pdf/view/out_of_memory",
                             "cannot allocate font diagnostics");
            return QW_STATUS_ERR_OUT_OF_MEMORY;
        }
        for (i = 0u; i < render_count; ++i) {
            items[i].severity = render_items[i].severity;
            items[i].stage = render_items[i].stage;
            items[i].codepoint = render_items[i].codepoint;
            items[i].code = layout_diag_strdup(render_items[i].code);
            items[i].message = layout_diag_strdup(render_items[i].message);
            items[i].path = layout_diag_strdup(render_items[i].path);
            if (items[i].code == NULL || items[i].message == NULL ||
                (render_items[i].path != NULL && items[i].path == NULL)) {
                qw_pdf_view_font_diagnostics_free(items, render_count);
                qw_pdf_font_renderer_diagnostics_free(render_items,
                                                      render_count);
                qw_pdf_view_layout_free(layout);
                if (error != NULL)
                    qw_error_set(error, QW_STATUS_ERR_OUT_OF_MEMORY,
                                 "pdf/view/out_of_memory",
                                 "cannot copy font diagnostics");
                return QW_STATUS_ERR_OUT_OF_MEMORY;
            }
        }
    }
    qw_pdf_font_renderer_diagnostics_free(render_items, render_count);
    qw_pdf_view_layout_free(layout);
    *out_items = items;
    *out_count = render_count;
    if (error != NULL)
        qw_error_clear(error);
    return QW_STATUS_OK;
}

void qw_pdf_view_font_diagnostics_free(QwPdfViewFontDiagnostic *items,
                                       size_t count) {
    size_t i;
    if (items == NULL)
        return;
    for (i = 0u; i < count; ++i) {
        free(items[i].code);
        free(items[i].message);
        free(items[i].path);
    }
    free(items);
}
