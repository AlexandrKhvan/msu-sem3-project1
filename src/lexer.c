#include "lexer.h"
#include "util.h"
#include <stdint.h>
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
static char next_logical_char(const lexer_t *l);
static bool name_start(char c);
static bool name_char(char c);
static bool numbered_redirection(const char *word);
static const char *unsupported_char(const lexer_t *l, bool word_start);

token_array_t lexer_tokenize_all(const char *input, bool *out_has_error) {
    lexer_t lexer = lexer_init(input);
    token_array_t tokens = token_array_init();
    while (true) {
        token_t token = lexer_next_token(&lexer);
        token_type_t type = token.type;
        token_array_push(&tokens, token);
        if (type == TOKEN_EOF || type == TOKEN_ERROR) {
            break;
        }
    }
    tokens.incomplete = lexer.incomplete;
    if (out_has_error) {
        *out_has_error = lexer.has_error;
    }
    lexer_destroy(&lexer);
    return tokens;
}

lexer_t lexer_init(const char *input) {
    return (lexer_t){
        .src = input ? input : "",
        .len = input ? strlen(input) : 0,
        .line = 1,
        .column = 1
    };
}

void lexer_destroy(lexer_t *l) {
    if (l) {
        free(l->error_msg);
        l->error_msg = nullptr;
    }
}

token_t lexer_next_token(lexer_t *l) {
    skip_space(l);
    size_t line = l->line;
    size_t col = l->column;
    if (at_end(l)) {
        return token_create(TOKEN_EOF, nullptr, line, col);
    }

    token_type_t type;
    char c = peek(l);
    switch (c) {
        case '\n':
            type = TOKEN_NEWLINE;
            break;
        case ';':
            type = TOKEN_SEMICOLON;
            break;
        case '(':
            type = TOKEN_LPAREN;
            break;
        case ')':
            type = TOKEN_RPAREN;
            break;
        case '<':
            type = TOKEN_LESS;
            break;
        case '>':
            type = TOKEN_GREATER;
            break;
        case '|':
            type = TOKEN_PIPE;
            break;
        case '&':
            type = TOKEN_AMPERSAND;
            break;
        default:
            return scan_word(l);
    }

    advance(l);
    // склеиваем оператор даже если его разрезали переносом строки через '\' + '\n'
    while (continuation(l)) {
    }
    char next = peek(l);
    // сразу отвергаем неподдерживаемые операторы вроде <<, <&, >&, >|, ;;, ;&
    if ((c == '<' && (next == '<' || next == '&' || next == '(')) ||
        (c == '>' && (next == '|' || next == '&' || next == '(')) ||
        (c == ';' && (next == ';' || next == '&'))) {
        return error_token(l, line, col, "syntax error: unsupported operator", false);
    }

    if (c == '<' && next == '>') {
        advance(l);
        type = TOKEN_LESSGREATER;
    } else if (c == '>' && next == '>') {
        advance(l);
        type = TOKEN_DGREATER;
    } else if (c == '|' && next == '|') {
        advance(l);
        type = TOKEN_OR_IF;
    } else if (c == '|' && next == '&') {
        advance(l);
        type = TOKEN_PIPE_AMP;
    } else if (c == '&' && next == '&') {
        advance(l);
        type = TOKEN_AND_IF;
    } else if (c == '&' && next == '>') {
        advance(l);
        while (continuation(l)) {
        }
        if (peek(l) == '>') {
            advance(l);
            type = TOKEN_AMP_DGREATER;
        } else {
            type = TOKEN_AMP_GREATER;
        }
    }
    return token_create(type, nullptr, line, col);
}

token_array_t token_array_init(void) {
    return (token_array_t){0};
}

void token_array_push(token_array_t *arr, token_t token) {
    vector_t v = { arr->items, arr->count, arr->capacity, sizeof(token_t) };
    vector_push(&v, &token);
    arr->items = v.data;
    arr->count = v.count;
    arr->capacity = v.capacity;
}

void token_array_free(token_array_t *arr) {
    if (!arr) {
        return;
    }
    vector_t v = { arr->items, arr->count, arr->capacity, sizeof(token_t) };
    vector_destroy(&v, free_token_element);
    *arr = token_array_init();
}

static void free_token_element(void *element) {
    token_free(element);
}

static bool at_end(const lexer_t *l) {
    return l->pos >= l->len;
}

static char peek(const lexer_t *l) {
    return at_end(l) ? '\0' : l->src[l->pos];
}

static char advance(lexer_t *l) {
    if (at_end(l)) {
        return '\0';
    }
    char c = l->src[l->pos++];
    if (c == '\n') {
        l->line++;
        l->column = 1;
    } else {
        l->column++;
    }
    return c;
}

static bool continuation(lexer_t *l) {
    if (peek(l) != '\\' || l->pos + 1 >= l->len || l->src[l->pos + 1] != '\n') {
        return false;
    }
    advance(l);
    advance(l);
    if (at_end(l)) {
        l->incomplete = true;
    }
    return true;
}

static void skip_space(lexer_t *l) {
    while (!at_end(l)) {
        if (peek(l) == ' ' || peek(l) == '\t') {
            advance(l);
        } else if (continuation(l)) {
            continue;
        } else if (peek(l) == '#') {
            while (!at_end(l) && peek(l) != '\n') {
                advance(l);
            }
        } else {
            break;
        }
    }
}

static bool metachar(char c) {
    return c && strchr(" \t\n|&;()<>", c) != nullptr;
}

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

static bool quoted(lexer_t *l, vector_t *word, char quote) {
    advance(l);
    while (!at_end(l)) {
        char c = advance(l);
        if (c == quote) {
            return true;
        }
        if (quote == '"' && c == '\\') {
            if (peek(l) == '\n') {
                advance(l);
                continue;
            }
            // внутри двойных кавычек '\' экранирует только '"' и '\' (остальное идет буквально)
            if (peek(l) == '"' || peek(l) == '\\') {
                c = advance(l);
            }
        }
        string_append(word, &c, 1);
    }
    l->incomplete = true;
    return false;
}

static token_t scan_word(lexer_t *l) {
    size_t line = l->line;
    size_t col = l->column;
    vector_t word = vector_init(sizeof(char));
    const char *error = nullptr;
    bool protected = false;
    bool assignment = false;
    bool valid_name = true;
    size_t bracket = SIZE_MAX;
    bool bracket_negation = false;
    string_append(&word, "", 0);

    while (!error && !at_end(l) && !metachar(peek(l))) {
        char c = peek(l);
        if (continuation(l)) {
            continue;
        }
        if (c == '\'' || c == '"') {
            bracket_negation = false;
            protected = true;
            valid_name = false;
            if (!quoted(l, &word, c)) {
                if (c == '\'') {
                    error = "unexpected EOF while looking for matching SINGLE_QUOTE";
                } else {
                    error = "unexpected EOF while looking for matching DOUBLE_QUOTE";
                }
            }
            continue;
        }

        // в кавычках и после '\' символы вроде '*', '$', '~' остаются обычным текстом
        size_t length = word.count - 1;
        error = unsupported_char(l, length == 0 && !protected);
        if (error) {
            break;
        }
        // ловим незаэкранированный glob вида [a-z] или [!0-9]
        if (c == '[' && bracket == SIZE_MAX) {
            bracket = length + 1;
            bracket_negation = true;
        } else if (bracket != SIZE_MAX) {
            if (bracket_negation && (c == '!' || c == '^')) {
                bracket++;
            }
            bracket_negation = false;
            if (c == ']' && length > bracket) {
                error = "syntax error: filename patterns are not supported";
                break;
            }
        }

        bool append_assignment = c == '+' && next_logical_char(l) == '=';
        advance(l);
        if (c == '\\') {
            protected = true;
            valid_name = false;
            if (at_end(l)) {
                error = "unexpected EOF after backslash";
                l->incomplete = true;
                break;
            }
            c = advance(l);
        } else {
            if (length && valid_name && (c == '=' || append_assignment)) {
                assignment = true;
            }
            valid_name = valid_name && (length ? name_char(c) : name_start(c));
        }
        string_append(&word, &c, 1);
    }

    // ловим явные номера FD вроде 2>err (только если слово не было в кавычках)
    if (!error && !protected && (peek(l) == '<' || peek(l) == '>') && numbered_redirection(word.data)) {
        error = "syntax error: explicit file descriptors are not supported";
    }
    if (error) {
        vector_destroy(&word, nullptr);
        bool unfinished = l->incomplete && at_end(l);
        return error_token(l, line, col, error, unfinished);
    }

    token_t token = token_create(TOKEN_WORD, vector_take(&word), line, col);
    token.quoted = protected;
    token.assignment = assignment;
    return token;
}

static bool name_start(char c) {
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool name_char(char c) {
    return name_start(c) || (c >= '0' && c <= '9');
}

static char next_logical_char(const lexer_t *l) {
    size_t pos = l->pos + 1;
    while (pos + 1 < l->len && l->src[pos] == '\\' && l->src[pos + 1] == '\n') {
        pos += 2;
    }
    return pos < l->len ? l->src[pos] : '\0';
}

static const char *unsupported_char(const lexer_t *l, bool word_start) {
    char c = peek(l);
    char next = next_logical_char(l);
    if (c == '$' && next && (name_char(next) || strchr("{(?$!#@*-\"'", next))) {
        return "syntax error: substitutions are not supported";
    }
    if (c == '`') {
        return "syntax error: command substitution is not supported";
    }
    if (c == '*' || c == '?') {
        return "syntax error: filename patterns are not supported";
    }
    if (c == '~' && word_start) {
        return "syntax error: tilde expansion is not supported";
    }
    return nullptr;
}

static bool numbered_redirection(const char *word) {
    if (!*word) {
        return false;
    }
    if (*word == '{' && name_start(word[1])) {
        size_t i = 2;
        while (name_char(word[i])) {
            i++;
        }
        return word[i] == '}' && word[i + 1] == '\0';
    }
    for (size_t i = 0; word[i]; ++i) {
        if (word[i] < '0' || word[i] > '9') {
            return false;
        }
    }
    return true;
}
