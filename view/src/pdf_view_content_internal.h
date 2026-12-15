#ifndef QUIREWISE_PDF_VIEW_CONTENT_INTERNAL_H
#define QUIREWISE_PDF_VIEW_CONTENT_INTERNAL_H

/*
 * Private types and helpers shared by the page content-flag scanner units.
 * Not installed and not part of the public view ABI.
 */

#include "pdf_view_internal.h"

#include <stddef.h>
#include <stdint.h>

#define QW_CONTENT_MAX_OPERANDS 32u
#define QW_CONTENT_MAX_STACK 32u
#define QW_CONTENT_MAX_DEPTH 16
#define QW_CONTENT_MAX_ACTIVE 32
#define QW_CONTENT_MAX_OPS 2000000u
#define QW_CONTENT_MAX_DECODED (16u * 1024u * 1024u)
#define QW_CONTENT_NAME_CAP 128u

typedef struct QwContentMatrix {
    double a;
    double b;
    double c;
    double d;
    double e;
    double f;
} QwContentMatrix;

typedef struct QwContentState {
    QwContentMatrix ctm;
    QwContentMatrix tm;
    QwContentMatrix tlm;
    double font_size;
    double hscale;
    double leading;
    double rise;
    int render_mode;
    double fill_alpha;
    double stroke_alpha;
    int text_active;
    int hidden; /* optional-content groups currently hidden */
    int clip_valid;
    double clip_x0;
    double clip_y0;
    double clip_x1;
    double clip_y1;
} QwContentState;

typedef struct QwContentPath {
    int has_point;
    int pending_clip;
    double x0;
    double y0;
    double x1;
    double y1;
} QwContentPath;

typedef struct QwContentOperand {
    int kind; /* 0 number, 1 name, 2 string, 3 array, 4 dict */
    double number;
    char name[QW_CONTENT_NAME_CAP];
    size_t name_length;
    size_t string_bytes;
    int has_string;
} QwContentOperand;

enum {
    QW_OPERAND_NUMBER = 0,
    QW_OPERAND_NAME = 1,
    QW_OPERAND_STRING = 2,
    QW_OPERAND_ARRAY = 3,
    QW_OPERAND_DICT = 4
};

typedef struct QwContentLexer {
    const uint8_t *data;
    size_t size;
    size_t pos;
    int error;
} QwContentLexer;

typedef struct QwContentScan {
    QwPdfDocument *document;
    const QwPdfPage *page;
    QwPdfObj *page_resources;
    double page_x0;
    double page_y0;
    double page_x1;
    double page_y1;
    int page_box_valid;
    int found_text;
    int found_visible;
    int found_searchable;
    int found_transparency;
    int incomplete_text;
    int incomplete_visible;
    int incomplete_searchable;
    int incomplete_transparency;
    unsigned int unknown_reason;
    size_t ops;
    size_t decoded_bytes;
    int aborted;
    QwPdfObj *active[QW_CONTENT_MAX_ACTIVE];
    int active_count;
} QwContentScan;

/* Matrix helpers (pdf_view_content_parse.c). */
QwContentMatrix qw_content_identity(void);
QwContentMatrix qw_content_multiply(const QwContentMatrix *first,
                                    const QwContentMatrix *second);
void qw_content_translate_pre(QwContentMatrix *matrix, double tx, double ty);
void qw_content_apply(const QwContentMatrix *matrix, double x, double y,
                      double *out_x, double *out_y);
int qw_content_finite(double value);

/* Content lexer (pdf_view_content_parse.c). */
void qw_content_skip_ws(QwContentLexer *lexer);
size_t qw_content_read_word(QwContentLexer *lexer, char *out, size_t capacity);
int qw_content_read_name(QwContentLexer *lexer, char *out, size_t capacity,
                         size_t *out_length);
int qw_content_read_literal(QwContentLexer *lexer, size_t *out_bytes);
int qw_content_read_hex(QwContentLexer *lexer, size_t *out_bytes);
int qw_content_skip_array(QwContentLexer *lexer, size_t *out_bytes,
                          int *out_has_string);
int qw_content_skip_dict(QwContentLexer *lexer);
int qw_content_page_streams_supported(QwPdfDocument *document,
                                      const QwPdfPage *page);
int qw_content_skip_inline_image(QwContentLexer *lexer, QwContentScan *scan);

/* Resource, optional-content and transparency helpers (pdf_view_content_parse.c). */
QwPdfObj *qw_content_resource_dict(QwPdfDocument *document,
                                   QwPdfObj *resources,
                                   const char *category);
QwPdfObj *qw_content_resource_named(QwPdfDocument *document,
                                    QwPdfObj *resources,
                                    const char *category, const char *name);
int qw_content_oc_visible(QwPdfDocument *document, QwPdfObj *oc);
int qw_content_oc_named_visible(QwPdfDocument *document, QwPdfObj *resources,
                                const char *name);
int qw_content_extgstate_transparent(QwPdfDocument *document, QwPdfObj *state,
                                     double *out_fill_alpha,
                                     double *out_stroke_alpha, int *unknown);
int qw_content_image_transparent(QwPdfDocument *document, QwPdfObj *stream);
int qw_content_group_transparent(QwPdfDocument *document, QwPdfObj *group);

#endif /* QUIREWISE_PDF_VIEW_CONTENT_INTERNAL_H */
