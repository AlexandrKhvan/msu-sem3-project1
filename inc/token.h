#ifndef TOKEN_H
#define TOKEN_H

#include <stddef.h>
#include <stdbool.h>

typedef enum {
    TOKEN_EOF = 0,
    TOKEN_WORD,        // words: commands, arguments, filenames
    TOKEN_PIPE,        // |
    TOKEN_AMPERSAND,   // &
    TOKEN_SEMICOLON,   // ;
    TOKEN_AND_IF,      // &&
    TOKEN_OR_IF,       // ||
    TOKEN_LPAREN,      // (
    TOKEN_RPAREN,      // )
    TOKEN_LESS,        // <
    TOKEN_GREATER,     // >
    TOKEN_DGREATER,    // >>
    TOKEN_NEWLINE,     // \n
    TOKEN_ERROR        // lexical error
} token_type_t;

typedef struct {
    token_type_t type;
    char *value;
    size_t line;
    size_t column;
} token_t;

token_t token_create(token_type_t type, char *value, size_t line, size_t column);
void token_free(token_t *tok);
const char *token_type_to_string(token_type_t type);
void token_print(const token_t *tok);

#endif // TOKEN_H
