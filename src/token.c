#include "token.h"
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

token_t token_create(token_type_t type, char *value, size_t line, size_t column) {
    token_t tok = {
        .type = type,
        .value = value,
        .line = line,
        .column = column
    };
    return tok;
}

void token_free(token_t *tok) {
    if (!tok) {
        return;
    }
    if (tok->value) {
        free(tok->value);
        tok->value = nullptr;
    }
}

const char *token_type_to_string(token_type_t type) {
    switch (type) {
        case TOKEN_EOF:
            return "TOKEN_EOF";
        case TOKEN_WORD:
            return "TOKEN_WORD";
        case TOKEN_PIPE:
            return "TOKEN_PIPE";
        case TOKEN_AMPERSAND:
            return "TOKEN_AMPERSAND";
        case TOKEN_SEMICOLON:
            return "TOKEN_SEMICOLON";
        case TOKEN_AND_IF:
            return "TOKEN_AND_IF";
        case TOKEN_OR_IF:
            return "TOKEN_OR_IF";
        case TOKEN_LPAREN:
            return "TOKEN_LPAREN";
        case TOKEN_RPAREN:
            return "TOKEN_RPAREN";
        case TOKEN_LESS:
            return "TOKEN_LESS";
        case TOKEN_GREATER:
            return "TOKEN_GREATER";
        case TOKEN_DGREATER:
            return "TOKEN_DGREATER";
        case TOKEN_NEWLINE:
            return "TOKEN_NEWLINE";
        case TOKEN_ERROR:
            return "TOKEN_ERROR";
        default:
            return "TOKEN_UNKNOWN";
    }
}

void token_print(const token_t *tok) {
    if (!tok) {
        return;
    }
    printf("%s", token_type_to_string(tok->type));
    if (tok->value) {
        printf("('%s')", tok->value);
    }
    printf("\n");
}
