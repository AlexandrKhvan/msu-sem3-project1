#include "lexer.h"
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    bool oom;
} string_builder_t;

static void sb_init(string_builder_t *sb) {
    sb->cap = 32;
    sb->len = 0;
    sb->oom = false;
    sb->data = malloc(sb->cap);
    if (!sb->data) {
        sb->oom = true;
        sb->cap = 0;
        return;
    }
    sb->data[0] = '\0';
}

static void sb_append_char(string_builder_t *sb, char c) {
    if (sb->oom) {
        return;
    }
    if (sb->len + 2 > sb->cap) {
        if (sb->cap > SIZE_MAX / 2) {
            sb->oom = true;
            return;
        }
        size_t new_cap = sb->cap * 2;
        char *new_data = realloc(sb->data, new_cap);
        if (!new_data) {
            sb->oom = true;
            return;
        }
        sb->data = new_data;
        sb->cap = new_cap;
    }
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

static char *sb_detach(string_builder_t *sb) {
    if (sb->oom) {
        if (sb->data) {
            free(sb->data);
            sb->data = nullptr;
        }
        sb->len = 0;
        sb->cap = 0;
        return nullptr;
    }
    char *res = sb->data;
    sb->data = nullptr;
    sb->len = 0;
    sb->cap = 0;
    return res ? res : strdup("");
}

static void sb_free(string_builder_t *sb) {
    if (sb->data) {
        free(sb->data);
        sb->data = nullptr;
    }
    sb->len = 0;
    sb->cap = 0;
    sb->oom = false;
}

lexer_t lexer_init(const char *input) {
    lexer_t l = {
        .src = input ? input : "",
        .pos = 0,
        .len = input ? strlen(input) : 0,
        .line = 1,
        .column = 1,
        .has_error = false,
        .oom = false,
        .error_msg = nullptr
    };
    return l;
}

void lexer_destroy(lexer_t *lexer) {
    if (!lexer) {
        return;
    }
    if (lexer->error_msg) {
        free(lexer->error_msg);
        lexer->error_msg = nullptr;
    }
}

static bool is_at_end(const lexer_t *l) {
    return l->pos >= l->len;
}

static char peek(const lexer_t *l) {
    if (is_at_end(l)) {
        return '\0';
    }
    return l->src[l->pos];
}

static char peek_next(const lexer_t *l) {
    if (l->pos + 1 >= l->len) {
        return '\0';
    }
    return l->src[l->pos + 1];
}

static char advance(lexer_t *l) {
    if (is_at_end(l)) {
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

static bool is_whitespace(char c) {
    return c == ' ' || c == '\t';
}

static bool is_metachar(char c) {
    return c == ' ' || c == '\t' || c == '\n' ||
           c == '|' || c == '&' || c == ';' ||
           c == '(' || c == ')' || c == '<' || c == '>';
}

static void skip_whitespace_and_comments(lexer_t *l) {
    while (!is_at_end(l)) {
        char c = peek(l);

        if (is_whitespace(c)) {
            advance(l);
        } else if (c == '\\' && peek_next(l) == '\n') {
            advance(l);
            advance(l);
        } else if (c == '#') {
            while (!is_at_end(l) && peek(l) != '\n') {
                advance(l);
            }
        } else {
            break;
        }
    }
}

static token_t make_oom_token(lexer_t *l, size_t line, size_t col) {
    l->has_error = true;
    l->oom = true;
    if (l->error_msg) {
        free(l->error_msg);
    }
    l->error_msg = strdup("out of memory");
    return token_create(TOKEN_ERROR, strdup("out of memory"), line, col);
}

static token_t make_operator(lexer_t *l, token_type_t type, const char *symbol, size_t line, size_t col) {
    char *val = strdup(symbol);
    if (!val) {
        return make_oom_token(l, line, col);
    }
    return token_create(type, val, line, col);
}

static token_t scan_word(lexer_t *l) {
    string_builder_t sb;
    sb_init(&sb);

    size_t start_line = l->line;
    size_t start_col = l->column;
    bool quote_seen = false;

    if (sb.oom) {
        return make_oom_token(l, start_line, start_col);
    }

    while (!is_at_end(l)) {
        char c = peek(l);

        if (c == '\'') {
            quote_seen = true;
            advance(l);
            bool closed = false;

            while (!is_at_end(l)) {
                char qc = advance(l);
                if (qc == '\'') {
                    closed = true;
                    break;
                }
                sb_append_char(&sb, qc);
                if (sb.oom) {
                    break;
                }
            }

            if (sb.oom) {
                sb_free(&sb);
                return make_oom_token(l, start_line, start_col);
            }

            if (!closed) {
                sb_free(&sb);
                l->has_error = true;
                if (l->error_msg) {
                    free(l->error_msg);
                }
                l->error_msg = strdup("unexpected EOF while looking for matching `'`");
                if (!l->error_msg) {
                    return make_oom_token(l, start_line, start_col);
                }
                char *tok_val = strdup(l->error_msg);
                if (!tok_val) {
                    return make_oom_token(l, start_line, start_col);
                }
                return token_create(TOKEN_ERROR, tok_val, start_line, start_col);
            }
        } else if (c == '"') {
            quote_seen = true;
            advance(l);
            bool closed = false;

            while (!is_at_end(l)) {
                char qc = advance(l);
                if (qc == '"') {
                    closed = true;
                    break;
                }

                if (qc == '\\') {
                    if (is_at_end(l)) {
                        sb_append_char(&sb, '\\');
                        break;
                    }
                    char next = peek(l);
                    if (next == '"' || next == '\\') {
                        advance(l);
                        sb_append_char(&sb, next);
                    } else if (next == '\n') {
                        advance(l);
                    } else {
                        sb_append_char(&sb, '\\');
                    }
                } else {
                    sb_append_char(&sb, qc);
                }

                if (sb.oom) {
                    break;
                }
            }

            if (sb.oom) {
                sb_free(&sb);
                return make_oom_token(l, start_line, start_col);
            }

            if (!closed) {
                sb_free(&sb);
                l->has_error = true;
                if (l->error_msg) {
                    free(l->error_msg);
                }
                l->error_msg = strdup("unexpected EOF while looking for matching `\"`");
                if (!l->error_msg) {
                    return make_oom_token(l, start_line, start_col);
                }
                char *tok_val = strdup(l->error_msg);
                if (!tok_val) {
                    return make_oom_token(l, start_line, start_col);
                }
                return token_create(TOKEN_ERROR, tok_val, start_line, start_col);
            }
        } else if (c == '\\') {
            advance(l);
            if (is_at_end(l)) {
                sb_free(&sb);
                l->has_error = true;
                if (l->error_msg) {
                    free(l->error_msg);
                }
                l->error_msg = strdup("unexpected EOF after backslash");
                if (!l->error_msg) {
                    return make_oom_token(l, start_line, start_col);
                }
                char *tok_val = strdup(l->error_msg);
                if (!tok_val) {
                    return make_oom_token(l, start_line, start_col);
                }
                return token_create(TOKEN_ERROR, tok_val, start_line, start_col);
            }
            char escaped = advance(l);
            if (escaped == '\n') {
                continue;
            }
            sb_append_char(&sb, escaped);
        } else if (is_metachar(c)) {
            break;
        } else {
            sb_append_char(&sb, advance(l));
        }

        if (sb.oom) {
            sb_free(&sb);
            return make_oom_token(l, start_line, start_col);
        }
    }

    if (sb.len == 0 && !quote_seen) {
        sb_free(&sb);
        return token_create(TOKEN_EOF, nullptr, l->line, l->column);
    }

    char *word = sb_detach(&sb);
    if (!word) {
        return make_oom_token(l, start_line, start_col);
    }
    return token_create(TOKEN_WORD, word, start_line, start_col);
}

token_t lexer_next_token(lexer_t *l) {
    skip_whitespace_and_comments(l);

    size_t line = l->line;
    size_t col = l->column;

    if (is_at_end(l)) {
        return token_create(TOKEN_EOF, nullptr, line, col);
    }

    char c = peek(l);
    if (c == '\n') {
        advance(l);
        return make_operator(l, TOKEN_NEWLINE, "\n", line, col);
    }

    if (c == ';') {
        advance(l);
        return make_operator(l, TOKEN_SEMICOLON, ";", line, col);
    }

    if (c == '(') {
        advance(l);
        return make_operator(l, TOKEN_LPAREN, "(", line, col);
    }

    if (c == ')') {
        advance(l);
        return make_operator(l, TOKEN_RPAREN, ")", line, col);
    }

    if (c == '<') {
        advance(l);
        return make_operator(l, TOKEN_LESS, "<", line, col);
    }

    if (c == '>') {
        advance(l);
        if (peek(l) == '>') {
            advance(l);
            return make_operator(l, TOKEN_DGREATER, ">>", line, col);
        }
        return make_operator(l, TOKEN_GREATER, ">", line, col);
    }

    if (c == '|') {
        advance(l);
        if (peek(l) == '|') {
            advance(l);
            return make_operator(l, TOKEN_OR_IF, "||", line, col);
        }
        return make_operator(l, TOKEN_PIPE, "|", line, col);
    }

    if (c == '&') {
        advance(l);
        if (peek(l) == '&') {
            advance(l);
            return make_operator(l, TOKEN_AND_IF, "&&", line, col);
        }
        return make_operator(l, TOKEN_AMPERSAND, "&", line, col);
    }

    return scan_word(l);
}

token_array_t token_array_init(void) {
    token_array_t arr = {
        .items = nullptr,
        .count = 0,
        .capacity = 0,
        .oom = false
    };
    return arr;
}

bool token_array_push(token_array_t *arr, token_t tok) {
    if (arr->count + 1 > arr->capacity) {
        if (arr->capacity > SIZE_MAX / (2 * sizeof(token_t))) {
            arr->oom = true;
            token_free(&tok);
            return false;
        }
        size_t new_cap = arr->capacity == 0 ? 16 : arr->capacity * 2;
        token_t *new_items = realloc(arr->items, new_cap * sizeof(token_t));
        if (!new_items) {
            arr->oom = true;
            token_free(&tok);
            return false;
        }
        arr->items = new_items;
        arr->capacity = new_cap;
    }
    arr->items[arr->count++] = tok;
    return true;
}

void token_array_free(token_array_t *arr) {
    if (!arr) {
        return;
    }
    for (size_t i = 0; i < arr->count; ++i) {
        token_free(&arr->items[i]);
    }
    if (arr->items) {
        free(arr->items);
        arr->items = nullptr;
    }
    arr->count = 0;
    arr->capacity = 0;
    arr->oom = false;
}

token_array_t lexer_tokenize_all(const char *input, bool *out_has_error) {
    lexer_t lexer = lexer_init(input);
    token_array_t arr = token_array_init();

    while (true) {
        token_t tok = lexer_next_token(&lexer);
        token_type_t type = tok.type;
        if (lexer.oom) {
            arr.oom = true;
        }

        if (!token_array_push(&arr, tok)) {
            if (out_has_error) {
                *out_has_error = true;
            }
            break;
        }

        if (type == TOKEN_ERROR) {
            if (out_has_error) {
                *out_has_error = true;
            }
            break;
        }

        if (type == TOKEN_EOF) {
            if (out_has_error) {
                *out_has_error = false;
            }
            break;
        }
    }

    lexer_destroy(&lexer);
    return arr;
}
