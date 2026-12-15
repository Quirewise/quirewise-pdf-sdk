/*
 * Content-stream tokenizer for the render interpreter. Split out of
 * pdf_render.c so the interpreter and its cancellation hooks stay within
 * the mechanical-audit size budget.
 */

#include "pdf_render_lexer.h"

#include <stdlib.h>
#include <string.h>

static int qw_pdf_is_space(uint8_t c) {
    return c == 0u || c == 9u || c == 10u || c == 12u || c == 13u || c == 32u;
}

static int qw_pdf_is_delimiter(uint8_t c) {
    return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' ||
           c == ']' || c == '{' || c == '}' || c == '/' || c == '%';
}

static void qw_pdf_lexer_skip(QwPdfLexer *lexer) {
    for (;;) {
        while (lexer->pos < lexer->size &&
               qw_pdf_is_space(lexer->data[lexer->pos])) {
            ++lexer->pos;
        }
        if (lexer->pos < lexer->size && lexer->data[lexer->pos] == '%') {
            while (lexer->pos < lexer->size && lexer->data[lexer->pos] != '\n' &&
                   lexer->data[lexer->pos] != '\r') {
                ++lexer->pos;
            }
            continue;
        }
        break;
    }
}

static int qw_pdf_hex_digit(uint8_t c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* The first pass measures the decoded string. Only text-show operators
 * need the bytes, and their operands can be longer than a short line. */
static void qw_pdf_string_put(QwPdfToken *token, uint8_t byte) {
    if (token->bytes != NULL) token->bytes[token->length] = byte;
    ++token->length;
}

void qw_pdf_lexer_string(QwPdfLexer *lexer, QwPdfToken *token) {
    int depth = 0;

    while (lexer->pos < lexer->size) {
        uint8_t c = lexer->data[lexer->pos++];
        if (c == '\\') {
            uint8_t escape;
            if (lexer->pos >= lexer->size) {
                return;
            }
            escape = lexer->data[lexer->pos++];
            if (escape == 'n') {
                qw_pdf_string_put(token, '\n');
            } else if (escape == 'r') {
                qw_pdf_string_put(token, '\r');
            } else if (escape == 't') {
                qw_pdf_string_put(token, '\t');
            } else if (escape == 'b') {
                qw_pdf_string_put(token, '\b');
            } else if (escape == 'f') {
                qw_pdf_string_put(token, '\f');
            } else if (escape >= '0' && escape <= '7') {
                int value = escape - '0';
                int digits = 1;
                while (digits < 3 && lexer->pos < lexer->size &&
                       lexer->data[lexer->pos] >= '0' &&
                       lexer->data[lexer->pos] <= '7') {
                    value = value * 8 + (lexer->data[lexer->pos] - '0');
                    ++lexer->pos;
                    ++digits;
                }
                qw_pdf_string_put(token, (uint8_t)(value & 0xFF));
            } else if (escape == '\r') {
                if (lexer->pos < lexer->size &&
                    lexer->data[lexer->pos] == '\n') {
                    ++lexer->pos;
                }
            } else if (escape == '\n') {
                /* line continuation */
            } else {
                qw_pdf_string_put(token, escape);
            }
            continue;
        }
        if (c == '(') {
            ++depth;
            qw_pdf_string_put(token, c);
        } else if (c == ')') {
            if (depth <= 0) {
                return;
            }
            --depth;
            qw_pdf_string_put(token, c);
        } else {
            qw_pdf_string_put(token, c);
        }
    }
}

void qw_pdf_lexer_hex(QwPdfLexer *lexer, QwPdfToken *token) {
    int high = -1;

    while (lexer->pos < lexer->size && lexer->data[lexer->pos] != '>') {
        int digit = qw_pdf_hex_digit(lexer->data[lexer->pos++]);
        if (digit < 0) {
            continue;
        }
        if (high < 0) {
            high = digit;
        } else {
            qw_pdf_string_put(token, (uint8_t)((high << 4) | digit));
            high = -1;
        }
    }
    if (high >= 0) {
        qw_pdf_string_put(token, (uint8_t)(high << 4));
    }
    if (lexer->pos < lexer->size) {
        ++lexer->pos;
    }
}

int qw_pdf_lexer_next(QwPdfLexer *lexer, QwPdfToken *token) {
    uint8_t c;
    size_t start;

    memset(token, 0, sizeof(*token));
    qw_pdf_lexer_skip(lexer);
    if (lexer->pos >= lexer->size) {
        token->kind = QW_PDF_TOK_EOF;
        return 0;
    }
    c = lexer->data[lexer->pos];
    if (c == '(') {
        token->encoded = *lexer;
        ++lexer->pos;
        qw_pdf_lexer_string(lexer, token);
        token->encoded.size = lexer->pos;
        token->kind = QW_PDF_TOK_STRING;
        return 1;
    }
    if (c == '<') {
        if (lexer->pos + 1u < lexer->size &&
            lexer->data[lexer->pos + 1u] == '<') {
            lexer->pos += 2u;
        } else {
            token->encoded = *lexer;
            ++lexer->pos;
            qw_pdf_lexer_hex(lexer, token);
            token->encoded.size = lexer->pos;
            token->kind = QW_PDF_TOK_STRING;
            return 1;
        }
        token->kind = QW_PDF_TOK_OTHER;
        return 1;
    }
    if (c == '>' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}') {
        token->text[0] = (char)c;
        ++lexer->pos;
        token->kind = QW_PDF_TOK_OTHER;
        return 1;
    }
    if (c == '/') {
        ++lexer->pos;
        start = lexer->pos;
        while (lexer->pos < lexer->size &&
               !qw_pdf_is_space(lexer->data[lexer->pos]) &&
               !qw_pdf_is_delimiter(lexer->data[lexer->pos])) {
            ++lexer->pos;
        }
        {
            size_t length = lexer->pos - start;
            if (length > sizeof(token->text) - 1u) {
                length = sizeof(token->text) - 1u;
            }
            memcpy(token->text, lexer->data + start, length);
            token->text[length] = '\0';
        }
        token->kind = QW_PDF_TOK_NAME;
        return 1;
    }
    if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
        char buffer[64];
        size_t length = 0u;
        int has_digit = 0;
        int seen_dot = 0;

        while (lexer->pos < lexer->size && length < sizeof(buffer) - 1u) {
            uint8_t d = lexer->data[lexer->pos];
            if (d >= '0' && d <= '9') {
                has_digit = 1;
            } else if (d == '.') {
                if (seen_dot) {
                    break;
                }
                seen_dot = 1;
            } else if ((d == '+' || d == '-') && length == 0u) {
                /* sign handled below */
            } else if (!qw_pdf_is_space(d) && !qw_pdf_is_delimiter(d)) {
                break;
            } else {
                break;
            }
            buffer[length++] = (char)d;
            ++lexer->pos;
        }
        buffer[length] = '\0';
        if (!has_digit) {
            token->kind = QW_PDF_TOK_OTHER;
            return 1;
        }
        token->kind = QW_PDF_TOK_NUMBER;
        token->number = strtod(buffer, NULL);
        return 1;
    }
    start = lexer->pos;
    while (lexer->pos < lexer->size &&
           !qw_pdf_is_space(lexer->data[lexer->pos]) &&
           !qw_pdf_is_delimiter(lexer->data[lexer->pos])) {
        ++lexer->pos;
    }
    if (lexer->pos == start) {
        ++lexer->pos;
        token->kind = QW_PDF_TOK_OTHER;
        return 1;
    }
    {
        size_t length = lexer->pos - start;
        if (length > sizeof(token->text) - 1u) {
            length = sizeof(token->text) - 1u;
        }
        memcpy(token->text, lexer->data + start, length);
        token->text[length] = '\0';
    }
    token->kind = QW_PDF_TOK_OP;
    return 1;
}
