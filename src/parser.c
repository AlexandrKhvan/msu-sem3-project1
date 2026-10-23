#include "parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

static void parser_set_error(parser_t *p, size_t line, size_t col, const char *fmt, ...) {
    if (strcmp(fmt, "out of memory") == 0) {
        p->oom = true;
    }
    if (p->has_error) {
        return;
    }
    p->has_error = true;
    p->error_line = line;
    p->error_col = col;

    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    p->error_msg = strdup(buf);
    if (!p->error_msg) {
        p->oom = true;
    }
}

parser_t parser_init(const token_t *tokens, size_t count) {
    parser_t p = {
        .tokens = tokens,
        .count = count,
        .pos = 0,
        .has_error = false,
        .oom = false,
        .error_msg = nullptr,
        .error_line = 0,
        .error_col = 0
    };
    return p;
}

void parser_destroy(parser_t *parser) {
    if (!parser) {
        return;
    }
    if (parser->error_msg) {
        free(parser->error_msg);
        parser->error_msg = nullptr;
    }
}

static bool is_at_end(const parser_t *p) {
    return p->pos >= p->count;
}

static token_t peek(const parser_t *p) {
    if (is_at_end(p)) {
        token_t eof = { .type = TOKEN_EOF, .value = nullptr, .line = 0, .column = 0 };
        return eof;
    }
    return p->tokens[p->pos];
}

static token_t advance(parser_t *p) {
    if (!is_at_end(p)) {
        return p->tokens[p->pos++];
    }
    return peek(p);
}

static bool match(const parser_t *p, token_type_t type) {
    return peek(p).type == type;
}

static void skip_newlines(parser_t *p) {
    while (match(p, TOKEN_NEWLINE)) {
        advance(p);
    }
}

static bool is_redirection(token_type_t type) {
    return type == TOKEN_LESS || type == TOKEN_GREATER || type == TOKEN_DGREATER;
}

static ast_node_t *parse_list(parser_t *p);
static ast_node_t *parse_and_or(parser_t *p);
static ast_node_t *parse_pipeline(parser_t *p);
static ast_node_t *parse_command(parser_t *p);
static ast_node_t *parse_subshell(parser_t *p);
static ast_node_t *parse_simple_command(parser_t *p);

static bool parse_redirection(parser_t *p, redirection_t *out_redir) {
    token_t op = advance(p);
    redir_type_t rtype;
    if (op.type == TOKEN_LESS) {
        rtype = REDIR_INPUT;
    } else if (op.type == TOKEN_GREATER) {
        rtype = REDIR_OUTPUT;
    } else if (op.type == TOKEN_DGREATER) {
        rtype = REDIR_APPEND;
    } else {
        parser_set_error(p, op.line, op.column, "unexpected redirection operator");
        return false;
    }

    if (!match(p, TOKEN_WORD)) {
        token_t next = peek(p);
        const char *val = next.value ? next.value : token_type_to_string(next.type);
        parser_set_error(p, next.line, next.column, "syntax error near unexpected token '%s'", val);
        return false;
    }

    token_t file_tok = advance(p);
    char *filename = strdup(file_tok.value ? file_tok.value : "");
    if (!filename) {
        parser_set_error(p, file_tok.line, file_tok.column, "out of memory");
        return false;
    }

    *out_redir = redirection_create(rtype, filename);
    return true;
}

static ast_node_t *parse_simple_command(parser_t *p) {
    size_t argv_cap = 8;
    size_t argc = 0;
    char **argv = malloc(argv_cap * sizeof(char *));
    if (!argv) {
        parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
        return nullptr;
    }

    size_t redir_cap = 4;
    size_t redir_count = 0;
    redirection_t *redirs = nullptr;

    while (!is_at_end(p)) {
        token_t tok = peek(p);

        if (tok.type == TOKEN_ERROR) {
            parser_set_error(p, tok.line, tok.column, "%s", tok.value ? tok.value : "syntax error");
            break;
        }

        if (is_redirection(tok.type)) {
            redirection_t r;
            if (!parse_redirection(p, &r)) {
                break;
            }

            if (redir_count + 1 > redir_cap || !redirs) {
                if (redirs && redir_cap > SIZE_MAX / (2 * sizeof(redirection_t))) {
                    redirection_free(&r);
                    parser_set_error(p, tok.line, tok.column, "out of memory");
                    break;
                }
                size_t new_cap = redirs ? redir_cap * 2 : redir_cap;
                redirection_t *new_redirs = realloc(redirs, new_cap * sizeof(redirection_t));
                if (!new_redirs) {
                    redirection_free(&r);
                    parser_set_error(p, tok.line, tok.column, "out of memory");
                    break;
                }
                redirs = new_redirs;
                redir_cap = new_cap;
            }
            redirs[redir_count++] = r;
        } else if (tok.type == TOKEN_WORD) {
            advance(p);
            char *word = strdup(tok.value ? tok.value : "");
            if (!word) {
                parser_set_error(p, tok.line, tok.column, "out of memory");
                break;
            }

            if (argc + 2 > argv_cap) {
                if (argv_cap > SIZE_MAX / (2 * sizeof(char *))) {
                    free(word);
                    parser_set_error(p, tok.line, tok.column, "out of memory");
                    break;
                }
                size_t new_cap = argv_cap * 2;
                char **new_argv = realloc(argv, new_cap * sizeof(char *));
                if (!new_argv) {
                    free(word);
                    parser_set_error(p, tok.line, tok.column, "out of memory");
                    break;
                }
                argv = new_argv;
                argv_cap = new_cap;
            }
            argv[argc++] = word;
        } else {
            // Metacharacter or separator ends simple command
            break;  
        }
    }

    if (p->has_error) {
        for (size_t i = 0; i < argc; ++i) {
            free(argv[i]);
        }
        free(argv);
        for (size_t i = 0; i < redir_count; ++i) {
            redirection_free(&redirs[i]);
        }
        free(redirs);
        return nullptr;
    }

    if (argc == 0) {
        if (redir_count > 0) {
            parser_set_error(p, peek(p).line, peek(p).column, "syntax error: redirection without command word");
        }
        for (size_t i = 0; i < redir_count; ++i) {
            redirection_free(&redirs[i]);
        }
        free(redirs);
        free(argv);
        return nullptr;
    }

    argv[argc] = nullptr;
    ast_node_t *node = ast_node_create_command(argv, argc, redirs, redir_count);
    if (!node) {
        for (size_t i = 0; i < argc; ++i) {
            free(argv[i]);
        }
        free(argv);
        for (size_t i = 0; i < redir_count; ++i) {
            redirection_free(&redirs[i]);
        }
        free(redirs);
        parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
        return nullptr;
    }
    return node;
}

static ast_node_t *parse_subshell(parser_t *p) {
    token_t lparen = advance(p);
    skip_newlines(p);

    ast_node_t *body = parse_list(p);
    if (!body) {
        if (!p->has_error) {
            parser_set_error(p, lparen.line, lparen.column, "syntax error: empty subshell");
        }
        return nullptr;
    }

    skip_newlines(p);
    if (!match(p, TOKEN_RPAREN)) {
        token_t cur = peek(p);
        const char *val = cur.value ? cur.value : token_type_to_string(cur.type);
        parser_set_error(p, cur.line, cur.column, "syntax error: expected ')' matching '(' at %zu:%zu, found '%s'",
                         lparen.line, lparen.column, val);
        ast_node_free(body);
        return nullptr;
    }
    advance(p);

    size_t redir_cap = 4;
    size_t redir_count = 0;
    redirection_t *redirs = nullptr;

    while (is_redirection(peek(p).type)) {
        redirection_t r;
        if (!parse_redirection(p, &r)) {
            ast_node_free(body);
            for (size_t i = 0; i < redir_count; ++i) {
                redirection_free(&redirs[i]);
            }
            free(redirs);
            return nullptr;
        }

        if (redir_count + 1 > redir_cap || !redirs) {
            if (redirs && redir_cap > SIZE_MAX / (2 * sizeof(redirection_t))) {
                redirection_free(&r);
                ast_node_free(body);
                for (size_t i = 0; i < redir_count; ++i) {
                    redirection_free(&redirs[i]);
                }
                free(redirs);
                parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
                return nullptr;
            }
            size_t new_cap = redirs ? redir_cap * 2 : redir_cap;
            redirection_t *new_redirs = realloc(redirs, new_cap * sizeof(redirection_t));
            if (!new_redirs) {
                redirection_free(&r);
                ast_node_free(body);
                for (size_t i = 0; i < redir_count; ++i) {
                    redirection_free(&redirs[i]);
                }
                free(redirs);
                parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
                return nullptr;
            }
            redirs = new_redirs;
            redir_cap = new_cap;
        }
        redirs[redir_count++] = r;
    }

    ast_node_t *node = ast_node_create_subshell(body, redirs, redir_count);
    if (!node) {
        ast_node_free(body);
        for (size_t i = 0; i < redir_count; ++i) {
            redirection_free(&redirs[i]);
        }
        free(redirs);
        parser_set_error(p, lparen.line, lparen.column, "out of memory");
        return nullptr;
    }
    return node;
}

static ast_node_t *parse_command(parser_t *p) {
    if (match(p, TOKEN_LPAREN)) {
        return parse_subshell(p);
    }
    return parse_simple_command(p);
}

static ast_node_t *parse_pipeline(parser_t *p) {
    ast_node_t *first_cmd = parse_command(p);
    if (!first_cmd) {
        return nullptr;
    }

    if (!match(p, TOKEN_PIPE)) {
        return first_cmd;
    }

    size_t cap = 4;
    size_t count = 0;
    ast_node_t **commands = malloc(cap * sizeof(ast_node_t *));
    if (!commands) {
        ast_node_free(first_cmd);
        parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
        return nullptr;
    }
    commands[count++] = first_cmd;

    while (match(p, TOKEN_PIPE)) {
        token_t pipe_tok = advance(p);
        skip_newlines(p);

        ast_node_t *next_cmd = parse_command(p);
        if (!next_cmd) {
            if (!p->has_error) {
                token_t next = peek(p);
                const char *val = next.value ? next.value : token_type_to_string(next.type);
                parser_set_error(p, pipe_tok.line, pipe_tok.column,
                                 "syntax error near unexpected token after '|' ('%s')", val);
            }
            for (size_t i = 0; i < count; ++i) {
                ast_node_free(commands[i]);
            }
            free(commands);
            return nullptr;
        }

        if (count + 1 > cap) {
            if (cap > SIZE_MAX / (2 * sizeof(ast_node_t *))) {
                ast_node_free(next_cmd);
                for (size_t i = 0; i < count; ++i) {
                    ast_node_free(commands[i]);
                }
                free(commands);
                parser_set_error(p, pipe_tok.line, pipe_tok.column, "out of memory");
                return nullptr;
            }
            size_t new_cap = cap * 2;
            ast_node_t **new_commands = realloc(commands, new_cap * sizeof(ast_node_t *));
            if (!new_commands) {
                ast_node_free(next_cmd);
                for (size_t i = 0; i < count; ++i) {
                    ast_node_free(commands[i]);
                }
                free(commands);
                parser_set_error(p, pipe_tok.line, pipe_tok.column, "out of memory");
                return nullptr;
            }
            commands = new_commands;
            cap = new_cap;
        }
        commands[count++] = next_cmd;
    }

    ast_node_t *node = ast_node_create_pipeline(commands, count);
    if (!node) {
        for (size_t i = 0; i < count; ++i) {
            ast_node_free(commands[i]);
        }
        free(commands);
        parser_set_error(p, peek(p).line, peek(p).column, "out of memory");
        return nullptr;
    }
    return node;
}

static ast_node_t *parse_and_or(parser_t *p) {
    ast_node_t *left = parse_pipeline(p);
    if (!left) {
        return nullptr;
    }

    while (match(p, TOKEN_AND_IF) || match(p, TOKEN_OR_IF)) {
        token_t op = advance(p);
        ast_node_type_t ntype = (op.type == TOKEN_AND_IF) ? NODE_AND : NODE_OR;
        skip_newlines(p);

        ast_node_t *right = parse_pipeline(p);
        if (!right) {
            if (!p->has_error) {
                token_t next = peek(p);
                const char *val = next.value ? next.value : token_type_to_string(next.type);
                parser_set_error(p, op.line, op.column,
                                 "syntax error near unexpected token after '%s' ('%s')",
                                 op.value ? op.value : "", val);
            }
            ast_node_free(left);
            return nullptr;
        }

        ast_node_t *combined = ast_node_create_binary(ntype, left, right);
        if (!combined) {
            parser_set_error(p, op.line, op.column, "out of memory");
            ast_node_free(left);
            ast_node_free(right);
            return nullptr;
        }
        left = combined;
    }

    return left;
}

static ast_node_t *parse_list(parser_t *p) {
    skip_newlines(p);

    if (is_at_end(p) || match(p, TOKEN_EOF) || match(p, TOKEN_RPAREN)) {
        return nullptr;
    }

    ast_node_t *result = nullptr;

    while (true) {
        ast_node_t *item = parse_and_or(p);
        if (!item) {
            if (!p->has_error) {
                token_t bad = peek(p);
                const char *val = bad.value ? bad.value : token_type_to_string(bad.type);
                parser_set_error(p, bad.line, bad.column, "syntax error near unexpected token '%s'", val);
            }
            ast_node_free(result);
            return nullptr;
        }

        bool has_sep = false;
        token_t sep = {0};
        if (match(p, TOKEN_SEMICOLON) || match(p, TOKEN_AMPERSAND) || match(p, TOKEN_NEWLINE)) {
            has_sep = true;
            sep = advance(p);
            if (sep.type == TOKEN_AMPERSAND) {
                ast_node_t *bg = ast_node_create_binary(NODE_BACKGROUND, item, nullptr);
                if (!bg) {
                    parser_set_error(p, sep.line, sep.column, "out of memory");
                    ast_node_free(item);
                    ast_node_free(result);
                    return nullptr;
                }
                item = bg;
            }
            skip_newlines(p);
        }

        if (!result) {
            result = item;
        } else {
            ast_node_t *seq = ast_node_create_binary(NODE_SEQUENCE, result, item);
            if (!seq) {
                parser_set_error(p, sep.line, sep.column, "out of memory");
                ast_node_free(result);
                ast_node_free(item);
                return nullptr;
            }
            result = seq;
        }

        if (!has_sep || is_at_end(p) || match(p, TOKEN_EOF) || match(p, TOKEN_RPAREN)) {
            break;
        }
    }

    return result;
}

ast_node_t *parser_parse(parser_t *parser) {
    if (!parser) {
        return nullptr;
    }

    if (!parser->tokens || parser->count == 0) {
        parser_set_error(parser, 0, 0, "empty or invalid token stream");
        return nullptr;
    }

    for (size_t i = 0; i < parser->count; ++i) {
        if (parser->tokens[i].type == TOKEN_ERROR) {
            token_t tok = parser->tokens[i];
            parser_set_error(parser, tok.line, tok.column, "%s", tok.value ? tok.value : "lexical error");
            return nullptr;
        }
    }

    if (parser->tokens[parser->count - 1].type != TOKEN_EOF) {
        parser_set_error(parser, 0, 0, "truncated token stream (missing EOF)");
        return nullptr;
    }

    skip_newlines(parser);

    if (is_at_end(parser) || match(parser, TOKEN_EOF)) {
        return nullptr;
    }

    ast_node_t *root = parse_list(parser);
    if (!root || parser->has_error) {
        if (!parser->has_error) {
            token_t tok = peek(parser);
            const char *val = tok.value ? tok.value : token_type_to_string(tok.type);
            parser_set_error(parser, tok.line, tok.column, "syntax error near unexpected token '%s'", val);
        }
        ast_node_free(root);
        return nullptr;
    }

    skip_newlines(parser);

    if (!is_at_end(parser) && !match(parser, TOKEN_EOF)) {
        token_t tok = peek(parser);
        const char *val = tok.value ? tok.value : token_type_to_string(tok.type);
        parser_set_error(parser, tok.line, tok.column, "syntax error near unexpected token '%s'", val);
        ast_node_free(root);
        return nullptr;
    }

    return root;
}
