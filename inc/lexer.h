#ifndef LEXER_H
#define LEXER_H

#include "token.h"
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    const char *src;
    size_t pos;
    size_t len;
    size_t line;
    size_t column;
    bool has_error;
    char *error_msg;
} lexer_t;

typedef struct {
    token_t *items;
    size_t count;
    size_t capacity;
} token_array_t;

lexer_t lexer_init(const char *input);
void lexer_destroy(lexer_t *lexer);
token_t lexer_next_token(lexer_t *lexer);
token_array_t token_array_init(void);
// Appends tok to arr. Takes full ownership of tok: on success, tok is moved into arr;
// on allocation failure, tok is freed via token_free() and false is returned.
bool token_array_push(token_array_t *arr, token_t tok);
void token_array_free(token_array_t *arr);
token_array_t lexer_tokenize_all(const char *input, bool *out_has_error);

#endif // LEXER_H
