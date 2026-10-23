#include "common.h"
#include "lexer.h"
#include "ast.h"
#include "parser.h"

static void print_usage(const char *progname) {
    fprintf(stderr, "Usage: %s [-c command | --dump-tokens | --dump-ast]\n", progname);
}

static char *read_all_from_stdin(void) {
    size_t cap = 1024;
    size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        shell_error("out of memory");
        return nullptr;
    }

    char chunk[512];
    while (fgets(chunk, sizeof(chunk), stdin)) {
        size_t chunk_len = strlen(chunk);
        if (chunk_len > SIZE_MAX - len - 1) {
            shell_error("input too large");
            free(buf);
            return nullptr;
        }

        size_t required = len + chunk_len + 1;
        if (required > cap) {
            size_t new_cap = cap;
            while (new_cap < required) {
                if (new_cap > SIZE_MAX / 2) {
                    new_cap = required;
                    break;
                }
                new_cap *= 2;
            }
            char *new_buf = realloc(buf, new_cap);
            if (!new_buf) {
                shell_error("out of memory");
                free(buf);
                return nullptr;
            }
            buf = new_buf;
            cap = new_cap;
        }
        memcpy(buf + len, chunk, chunk_len);
        len += chunk_len;
        buf[len] = '\0';
    }

    if (ferror(stdin)) {
        shell_error("reading from stdin: %s", strerror(errno));
        free(buf);
        return nullptr;
    }

    if (len == 0) {
        buf[0] = '\0';
    }
    return buf;
}

static int report_lexer_error(const token_array_t *tokens) {
    if (tokens->oom) {
        shell_error("out of memory");
        return SHELL_EXIT_FAILURE;
    }
    const char *err = "syntax error in input tokens";
    size_t err_line = 0;
    size_t err_col = 0;
    for (size_t i = 0; i < tokens->count; ++i) {
        if (tokens->items[i].type == TOKEN_ERROR) {
            if (tokens->items[i].value) {
                err = tokens->items[i].value;
            }
            err_line = tokens->items[i].line;
            err_col = tokens->items[i].column;
            break;
        }
    }
    if (err_line > 0) {
        shell_error("line %zu, column %zu: %s", err_line, err_col, err);
    } else {
        shell_error("%s", err);
    }
    return SHELL_EXIT_SYNTAX_ERROR;
}

int main(int argc, char **argv) {
    bool dump_tokens = false;
    bool dump_ast = false;
    const char *command_str = nullptr;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--dump-tokens") == 0) {
            dump_tokens = true;
        } else if (strcmp(argv[i], "--dump-ast") == 0) {
            dump_ast = true;
        } else if (strcmp(argv[i], "-c") == 0) {
            if (command_str != nullptr) {
                shell_error("cannot specify multiple -c options");
                return SHELL_EXIT_FAILURE;
            }
            if (i + 1 < argc) {
                command_str = argv[++i];
            } else {
                shell_error("-c: option requires an argument");
                return SHELL_EXIT_FAILURE;
            }
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return SHELL_EXIT_SUCCESS;
        } else {
            shell_error("unrecognized option '%s'", argv[i]);
            print_usage(argv[0]);
            return SHELL_EXIT_FAILURE;
        }
    }

    if (dump_tokens && dump_ast) {
        shell_error("cannot specify both --dump-tokens and --dump-ast");
        return SHELL_EXIT_FAILURE;
    }

    char *allocated_input = nullptr;
    const char *input_to_process = command_str;

    if (!input_to_process) {
        allocated_input = read_all_from_stdin();
        if (!allocated_input) {
            return SHELL_EXIT_FAILURE;
        }
        input_to_process = allocated_input;
    }

    if (dump_tokens) {
        bool has_error = false;
        token_array_t tokens = lexer_tokenize_all(input_to_process, &has_error);

        for (size_t i = 0; i < tokens.count; ++i) {
            token_print(&tokens.items[i]);
        }

        int exit_code = SHELL_EXIT_SUCCESS;
        if (has_error) {
            exit_code = report_lexer_error(&tokens);
        }

        token_array_free(&tokens);
        if (allocated_input) {
            free(allocated_input);
        }
        return exit_code;
    }

    if (dump_ast) {
        bool lex_err = false;
        token_array_t tokens = lexer_tokenize_all(input_to_process, &lex_err);
        if (lex_err) {
            int exit_code = report_lexer_error(&tokens);
            token_array_free(&tokens);
            if (allocated_input) {
                free(allocated_input);
            }
            return exit_code;
        }

        parser_t parser = parser_init(tokens.items, tokens.count);
        ast_node_t *root = parser_parse(&parser);

        int exit_code = SHELL_EXIT_SUCCESS;
        if (parser.has_error) {
            if (parser.oom) {
                shell_error("out of memory");
                exit_code = SHELL_EXIT_FAILURE;
            } else {
                if (parser.error_line > 0) {
                    shell_error("line %zu, column %zu: %s", parser.error_line, parser.error_col,
                                parser.error_msg ? parser.error_msg : "syntax error");
                } else {
                    shell_error("%s", parser.error_msg ? parser.error_msg : "syntax error");
                }
                exit_code = SHELL_EXIT_SYNTAX_ERROR;
            }
        } else if (root) {
            ast_print(root, 0, stdout);
        }

        ast_node_free(root);
        parser_destroy(&parser);
        token_array_free(&tokens);
        if (allocated_input) {
            free(allocated_input);
        }
        return exit_code;
    }

    if (allocated_input) {
        free(allocated_input);
    }
    return SHELL_EXIT_SUCCESS;
}
