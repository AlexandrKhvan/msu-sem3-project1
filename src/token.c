#include "token.h"
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

token_t token_create(token_type_t type, char *value, size_t line, size_t column) {
    token_t tok = {
        .type = type,
        .text = value,
        .line = line,
        .column = column
    };
    return tok;
}

void token_free(token_t *tok) {
    if (!tok) {
        return;
    }
    if (tok->text) {
        free(tok->text);
        tok->text = nullptr;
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
        case TOKEN_PIPE_AMP:
            return "TOKEN_PIPE_AMP";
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
        case TOKEN_LESSGREATER:
            return "TOKEN_LESSGREATER";
        case TOKEN_AMP_GREATER:
            return "TOKEN_AMP_GREATER";
        case TOKEN_AMP_DGREATER:
            return "TOKEN_AMP_DGREATER";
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
    if (tok->type != TOKEN_EOF) {
        printf("('%s')", token_text(tok));
    }
    printf("\n");
}

const char *token_text(const token_t *tok) {
    if (tok->text) {
        return tok->text;
    }
    switch (tok->type) {
        case TOKEN_PIPE:
            return "|";
        case TOKEN_PIPE_AMP:
            return "|&";
        case TOKEN_AMPERSAND:
            return "&";
        case TOKEN_SEMICOLON:
            return ";";
        case TOKEN_AND_IF:
            return "&&";
        case TOKEN_OR_IF:
            return "||";
        case TOKEN_LPAREN:
            return "(";
        case TOKEN_RPAREN:
            return ")";
        case TOKEN_LESS:
            return "<";
        case TOKEN_GREATER:
            return ">";
        case TOKEN_DGREATER:
            return ">>";
        case TOKEN_LESSGREATER:
            return "<>";
        case TOKEN_AMP_GREATER:
            return "&>";
        case TOKEN_AMP_DGREATER:
            return "&>>";
        case TOKEN_NEWLINE:
            return "\n";
        case TOKEN_WORD:
            return "";
        case TOKEN_ERROR:
            return "out of memory";
        default:
            return token_type_to_string(tok->type);
    }
}
