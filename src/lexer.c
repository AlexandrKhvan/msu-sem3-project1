/* Lexical analysis only: no input/output or command execution. */
#include "lexer.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

static bool at_end(const lexer_t *l);
static char peek(const lexer_t *l);
static char advance(lexer_t *l);
static bool continuation(lexer_t *l);
static void skip_space(lexer_t *l);
static bool metachar(char c);
static token_t scan_word(lexer_t *l);
static token_t error_token(lexer_t *l, size_t line, size_t col, const char *message, bool incomplete);
static bool quoted(lexer_t *l, vector_t *word, char quote);
static void free_token_element(void *element);

token_array_t lexer_tokenize_all(const char *input, bool *out_has_error) {
    lexer_t lexer = lexer_init(input);
    token_array_t tokens = token_array_init();
    while (true) {
        token_t token = lexer_next_token(&lexer);
        token_type_t type = token.type;
        token_array_push(&tokens, token);
        if (type == TOKEN_EOF || type == TOKEN_ERROR) break;
    }
    tokens.incomplete = lexer.incomplete;
    if (out_has_error) *out_has_error = lexer.has_error;
    lexer_destroy(&lexer);
    return tokens;
}

lexer_t lexer_init(const char *input) {
    return (lexer_t){ .src = input ? input : "", .len = input ? strlen(input) : 0,
                      .line = 1, .column = 1 };
}

void lexer_destroy(lexer_t *l) {
    if (l) { free(l->error_msg); l->error_msg = nullptr; }
}

token_t lexer_next_token(lexer_t *l) {
    skip_space(l);
    size_t line = l->line, col = l->column;
    if (at_end(l)) return token_create(TOKEN_EOF, nullptr, line, col);
    token_type_t type;
    char c = peek(l);
    switch (c) {
        case '\n': type = TOKEN_NEWLINE; break;
        case ';': type = TOKEN_SEMICOLON; break;
        case '(': type = TOKEN_LPAREN; break;
        case ')': type = TOKEN_RPAREN; break;
        case '<': type = TOKEN_LESS; break;
        case '>': type = TOKEN_GREATER; break;
        case '|': type = TOKEN_PIPE; break;
        case '&': type = TOKEN_AMPERSAND; break;
        default: return scan_word(l);
    }
    advance(l);
    if (c == '>' || c == '|' || c == '&') {
        /* Continuations do not split a compound operator. */
        while (continuation(l)) {}
        if (peek(l) == c) {
            advance(l);
            type = c == '>' ? TOKEN_DGREATER : c == '|' ? TOKEN_OR_IF : TOKEN_AND_IF;
        }
    }
    return token_create(type, nullptr, line, col);
}

token_array_t token_array_init(void) { return (token_array_t){0}; }

void token_array_push(token_array_t *arr, token_t token) {
    vector_t v = { arr->items, arr->count, arr->capacity, sizeof(token_t) };
    vector_push(&v, &token);
    arr->items = v.data;
    arr->count = v.count;
    arr->capacity = v.capacity;
}

void token_array_free(token_array_t *arr) {
    if (!arr) return;
    vector_t v = { arr->items, arr->count, arr->capacity, sizeof(token_t) };
    vector_destroy(&v, free_token_element);
    *arr = token_array_init();
}

static void free_token_element(void *element) { token_free(element); }
static bool at_end(const lexer_t *l) { return l->pos >= l->len; }
static char peek(const lexer_t *l) { return at_end(l) ? '\0' : l->src[l->pos]; }

static char advance(lexer_t *l) {
    if (at_end(l)) return '\0';
    char c = l->src[l->pos++];
    if (c == '\n') { l->line++; l->column = 1; }
    else l->column++;
    return c;
}

static bool continuation(lexer_t *l) {
    if (peek(l) != '\\' || l->pos + 1 >= l->len || l->src[l->pos + 1] != '\n') return false;
    advance(l);
    advance(l);
    if (at_end(l)) l->incomplete = true;
    return true;
}

static void skip_space(lexer_t *l) {
    while (!at_end(l)) {
        if (peek(l) == ' ' || peek(l) == '\t') advance(l);
        else if (continuation(l)) continue;
        else if (peek(l) == '#') {
            while (!at_end(l) && peek(l) != '\n') advance(l);
        } else break;
    }
}

static bool metachar(char c) { return c && strchr(" \t\n|&;()<>", c); }

static token_t error_token(lexer_t *l, size_t line, size_t col, const char *message, bool incomplete) {
    l->has_error = true;
    l->incomplete = incomplete;
    free(l->error_msg);
    l->error_msg = xstrdup(message);
    char *text = xstrdup(message);
    token_t token = token_create(TOKEN_ERROR, text, line, col);
    token.incomplete = incomplete;
    return token;
}

/* false means an unfinished quote. */
static bool quoted(lexer_t *l, vector_t *word, char quote) {
    advance(l);
    while (!at_end(l)) {
        char c = advance(l);
        if (c == quote) return true;
        if (quote == '"' && c == '\\') {
            if (peek(l) == '\n') { advance(l); continue; }
            if (peek(l) == '"' || peek(l) == '\\') c = advance(l);
        }
        string_append(word, &c, 1);
    }
    l->incomplete = true;
    return false;
}

static token_t scan_word(lexer_t *l) {
    size_t line = l->line, col = l->column;
    vector_t word = vector_init(sizeof(char));
    const char *error = nullptr;
    string_append(&word, "", 0);
    while (!error && !at_end(l) && !metachar(peek(l))) {
        char c = peek(l);
        if (c == '\'' || c == '"') {
            if (!quoted(l, &word, c)) {
                error = c == '\''
                    ? "unexpected EOF while looking for matching SINGLE_QUOTE"
                    : "unexpected EOF while looking for matching DOUBLE_QUOTE";
            }
        } else if (continuation(l)) {
            continue;
        } else {
            advance(l);
            if (c == '\\') {
                if (at_end(l)) { error = "unexpected EOF after backslash"; l->incomplete = true; break; }
                c = advance(l);
            }
            string_append(&word, &c, 1);
        }
    }
    if (error) {
        vector_destroy(&word, nullptr);
        return error_token(l, line, col, error, l->incomplete);
    }
    return token_create(TOKEN_WORD, vector_take(&word), line, col);
}
