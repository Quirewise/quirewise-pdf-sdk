#ifndef QUIREWISE_PDF_RENDER_LEXER_H
#define QUIREWISE_PDF_RENDER_LEXER_H

/* Internal content-stream tokenizer shared by the render interpreter. */

#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

#if defined(__GNUC__) && !defined(_WIN32)
#define QW_PDF_RENDER_LOCAL __attribute__((visibility("hidden")))
#else
#define QW_PDF_RENDER_LOCAL
#endif

typedef enum QwPdfTokKind {
    QW_PDF_TOK_EOF = 0,
    QW_PDF_TOK_NUMBER = 1,
    QW_PDF_TOK_OP = 2,
    QW_PDF_TOK_OTHER = 3,
    QW_PDF_TOK_NAME = 4,
    QW_PDF_TOK_STRING = 5
} QwPdfTokKind;

typedef struct QwPdfLexer {
    const uint8_t *data;
    size_t size;
    size_t pos;
} QwPdfLexer;

typedef struct QwPdfToken {
    QwPdfTokKind kind;
    double number;
    char text[64];
    QwPdfLexer encoded;
    uint8_t *bytes;
    size_t length;
} QwPdfToken;

/* Reads the next token. Returns 1 when a token was produced, 0 at EOF. */
QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL int qw_pdf_lexer_next(QwPdfLexer *lexer, QwPdfToken *token);

/* Decode the payload of a string token whose encoded slice starts at the
 * opening delimiter (also used to replay TJ arrays). */
QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL void qw_pdf_lexer_string(QwPdfLexer *lexer, QwPdfToken *token);
QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL QW_PDF_RENDER_LOCAL void qw_pdf_lexer_hex(QwPdfLexer *lexer, QwPdfToken *token);

#endif /* QUIREWISE_PDF_RENDER_LEXER_H */
