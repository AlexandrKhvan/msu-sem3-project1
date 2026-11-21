#include "parser.h"
#include "util.h"
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

static token_t peek(const parser_t *p);
static token_t advance(parser_t *p);
static bool match(const parser_t *p, token_type_t type);
static void skip_newlines(parser_t *p);
static void set_error(parser_t *p, token_t at, const char *fmt, ...);
static void expected(parser_t *p, const char *what);
static bool is_redirection(token_type_t type);
static bool append_redirection(parser_t *p, vector_t *redirs);
static void append_word(parser_t *p, vector_t *argv);
static void free_redirection(void *element);
static void free_node(void *element);
static bool unsupported_command(parser_t *p, token_t word);
static ast_node_t *parse_list(parser_t *p);
static ast_node_t *parse_and_or(parser_t *p);
static ast_node_t *parse_pipeline(parser_t *p);
static ast_node_t *parse_command(parser_t *p);
static ast_node_t *parse_subshell(parser_t *p);
static ast_node_t *parse_simple_command(parser_t *p);

ast_node_t *parser_parse(parser_t *p) {
    if (!p) return nullptr;
    if (!p->tokens || !p->count) {
        set_error(p, peek(p), "empty or invalid token stream");
        return nullptr;
    }
    for (size_t i = 0; i < p->count; ++i) {
        token_t token = p->tokens[i];
        if (token.type == TOKEN_ERROR) {
            p->incomplete = token.incomplete;
            set_error(p, token, "%s", token_text(&token));
            return nullptr;
        }
        if (token.type == TOKEN_EOF && i + 1 != p->count) {
            set_error(p, token, "unexpected tokens after EOF");
            return nullptr;
        }
    }
    if (p->tokens[p->count - 1].type != TOKEN_EOF) {
        set_error(p, peek(p), "truncated token stream (missing EOF)");
        return nullptr;
    }
    skip_newlines(p);
    if (match(p, TOKEN_EOF)) return nullptr;
    ast_node_t *root = parse_list(p);
    if (root && !match(p, TOKEN_EOF)) expected(p, "end of input");
    if (p->has_error) { ast_node_free(root); return nullptr; }
    return root;
}

parser_t parser_init(const token_t *tokens, size_t count) {
    return (parser_t){ .tokens = tokens, .count = count };
}

void parser_destroy(parser_t *p) {
    if (p) { free(p->error_msg); p->error_msg = nullptr; }
}

static token_t peek(const parser_t *p) {
    return p->tokens && p->pos < p->count ? p->tokens[p->pos] : (token_t){ .type = TOKEN_EOF };
}

static token_t advance(parser_t *p) {
    token_t token = peek(p);
    if (p->pos < p->count) p->pos++;
    return token;
}

static bool match(const parser_t *p, token_type_t type) { return peek(p).type == type; }
static void skip_newlines(parser_t *p) { while (match(p, TOKEN_NEWLINE)) advance(p); }

static void set_error(parser_t *p, token_t at, const char *fmt, ...) {
    if (p->has_error) return;
    p->has_error = true;
    p->error_line = at.line;
    p->error_col = at.column;
    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    p->error_msg = xstrdup(message);
}

static void expected(parser_t *p, const char *what) {
    token_t token = peek(p);
    if (!p->has_error) p->incomplete = token.type == TOKEN_EOF;
    set_error(p, token, "syntax error: expected %s, found '%s'", what, token_text(&token));
}

static bool is_redirection(token_type_t type) {
    return type == TOKEN_LESS || type == TOKEN_GREATER || type == TOKEN_DGREATER;
}

static void free_redirection(void *element) { redirection_free(element); }
static void free_node(void *element) { ast_node_free(*(ast_node_t **)element); }

static bool append_redirection(parser_t *p, vector_t *redirs) {
    token_t op = advance(p);
    if (!match(p, TOKEN_WORD)) { expected(p, "redirection filename"); return false; }
    token_t file = advance(p);
    const char *path = token_text(&file);
    if (!strncmp(path, "/dev/tcp/", 9) || !strncmp(path, "/dev/udp/", 9)) {
        set_error(p, file, "syntax error: network redirections are not supported");
        return false;
    }
    char *filename = xstrdup(path);
    redir_type_t type = op.type == TOKEN_LESS ? REDIR_INPUT
        : op.type == TOKEN_GREATER ? REDIR_OUTPUT : REDIR_APPEND;
    redirection_t redir = redirection_create(type, filename);
    vector_push(redirs, &redir);
    return true;
}

static void append_word(parser_t *p, vector_t *argv) {
    token_t token = advance(p);
    if (!argv->count && unsupported_command(p, token)) return;
    char *word = xstrdup(token_text(&token));
    vector_push(argv, &word);
}

static bool unsupported_command(parser_t *p, token_t word) {
    static const char *const reserved[] = {
        "if", "then", "elif", "else", "fi", "while", "until", "do", "done",
        "for", "in", "case", "esac", "select", "function", "{", "}", "!", "[[", "]]", "time", "coproc"
    };
    static const char *const directives[] = {
        "export", "set", "unset", "alias", "unalias", "trap", "source", ".",
        "eval", "exec", "declare", "typeset", "local", "readonly", "read",
        "shift", "return", "break", "continue", "enable", "shopt", "builtin",
        "command", "getopts", "hash", "history", "fc", "let", "mapfile", "readarray",
        "pushd", "popd", "dirs", "ulimit", "umask", "bind", "logout", "disown",
        "suspend", "compgen", "complete", "compopt", "caller", "times"
    };
    const char *text = token_text(&word);
    if (word.assignment) {
        set_error(p, word, "syntax error: assignments are not supported");
        return true;
    }
    for (size_t i = 0; !word.quoted && i < sizeof(reserved) / sizeof(*reserved); ++i) {
        if (!strcmp(text, reserved[i])) {
            set_error(p, word, "syntax error: unsupported shell construct '%s'", text);
            return true;
        }
    }
    for (size_t i = 0; i < sizeof(directives) / sizeof(*directives); ++i) {
        if (!strcmp(text, directives[i])) {
            set_error(p, word, "syntax error: unsupported shell builtin '%s'", text);
            return true;
        }
    }
    return false;
}

static ast_node_t *parse_list(parser_t *p) {
    ast_node_t *result = nullptr;
    while (true) {
        ast_node_t *item = parse_and_or(p);
        if (!item) { ast_node_free(result); return nullptr; }
        bool separator = match(p, TOKEN_SEMICOLON) || match(p, TOKEN_AMPERSAND) || match(p, TOKEN_NEWLINE);
        if (separator) {
            token_t sep = advance(p);
            if (sep.type == TOKEN_AMPERSAND) {
                ast_node_t *bg = ast_node_create_background(item);
                item = bg;
            }
            skip_newlines(p);
        }
        result = result ? ast_node_create_binary(NODE_SEQUENCE, result, item) : item;
        if (!result || !separator || match(p, TOKEN_EOF) || match(p, TOKEN_RPAREN)) return result;
    }
}

static ast_node_t *parse_and_or(parser_t *p) {
    ast_node_t *left = parse_pipeline(p);
    while (left && (match(p, TOKEN_AND_IF) || match(p, TOKEN_OR_IF))) {
        token_t op = advance(p);
        skip_newlines(p);
        ast_node_t *right = parse_pipeline(p);
        if (!right) { ast_node_free(left); return nullptr; }
        left = ast_node_create_binary(op.type == TOKEN_AND_IF ? NODE_AND : NODE_OR, left, right);
    }
    return left;
}

static ast_node_t *parse_pipeline(parser_t *p) {
    ast_node_t *first = parse_command(p);
    if (!first || !match(p, TOKEN_PIPE)) return first;
    vector_t commands = vector_init(sizeof(ast_node_t *));
    vector_push(&commands, &first);
    while (match(p, TOKEN_PIPE)) {
        advance(p);
        skip_newlines(p);
        ast_node_t *next = parse_command(p);
        if (!next) break;
        vector_push(&commands, &next);
    }
    ast_node_t *node = nullptr;
    if (!p->has_error) {
        node = ast_node_create_pipeline(commands.data, commands.count);
    }
    if (node) vector_take(&commands);
    vector_destroy(&commands, free_node);
    return node;
}

static ast_node_t *parse_command(parser_t *p) {
    return match(p, TOKEN_LPAREN) ? parse_subshell(p) : parse_simple_command(p);
}

static ast_node_t *parse_subshell(parser_t *p) {
    advance(p);
    skip_newlines(p);
    ast_node_t *body = parse_list(p);
    if (!body) return nullptr;
    if (!match(p, TOKEN_RPAREN)) { expected(p, "')'"); ast_node_free(body); return nullptr; }
    advance(p);
    vector_t redirs = vector_init(sizeof(redirection_t));
    while (is_redirection(peek(p).type) && append_redirection(p, &redirs)) {}
    ast_node_t *node = nullptr;
    if (!p->has_error) {
        node = ast_node_create_subshell(body, redirs.data, redirs.count);
    }
    if (node) vector_take(&redirs);
    else ast_node_free(body);
    vector_destroy(&redirs, free_redirection);
    return node;
}

static ast_node_t *parse_simple_command(parser_t *p) {
    vector_t argv = vector_init(sizeof(char *));
    vector_t redirs = vector_init(sizeof(redirection_t));
    while (!p->has_error) {
        if (match(p, TOKEN_WORD)) append_word(p, &argv);
        else if (is_redirection(peek(p).type)) append_redirection(p, &redirs);
        else break;
    }
    size_t argc = argv.count;
    if (!p->has_error && !argc) expected(p, "command word");
    char *end = nullptr;
    if (!p->has_error) vector_push(&argv, &end);
    ast_node_t *node = nullptr;
    if (!p->has_error) {
        node = ast_node_create_command(argv.data, argc, redirs.data, redirs.count);
    }
    if (node) { vector_take(&argv); vector_take(&redirs); }
    vector_destroy(&argv, free_string_element);
    vector_destroy(&redirs, free_redirection);
    return node;
}
