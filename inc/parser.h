#ifndef PARSER_H
#define PARSER_H

#include "token.h"
#include "ast.h"
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    const token_t *tokens;
    size_t count;
    size_t pos;
    bool has_error;
    bool incomplete;
    char *error_msg;
    size_t error_line;
    size_t error_col;
} parser_t;

parser_t parser_init(const token_t *tokens, size_t count);
void parser_destroy(parser_t *parser);
ast_node_t *parser_parse(parser_t *parser);

#endif // PARSER_H
