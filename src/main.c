#include "common.h"
#include "lexer.h"

static void print_usage(const char *progname) {
    fprintf(stderr, "Usage: %s [-c command | --dump-tokens | --dump-ast]\n", progname);
}

static char *read_all_from_stdin(void) {
    size_t cap = 1024;
    size_t len = 0;
    char *buf = malloc(cap);
    if (!buf) {
        return nullptr;
    }

    char chunk[512];
    while (fgets(chunk, sizeof(chunk), stdin)) {
        size_t chunk_len = strlen(chunk);
        if (len + chunk_len + 1 > cap) {
            size_t new_cap = cap * 2;
            while (len + chunk_len + 1 > new_cap) {
                new_cap *= 2;
            }
            char *new_buf = realloc(buf, new_cap);
            if (!new_buf) {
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

    if (len == 0) {
        buf[0] = '\0';
    }
    return buf;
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

    char *allocated_input = nullptr;
    const char *input_to_process = command_str;

    if (!input_to_process) {
        allocated_input = read_all_from_stdin();
        input_to_process = allocated_input ? allocated_input : "";
    }

    if (dump_tokens) {
        bool has_error = false;
        token_array_t tokens = lexer_tokenize_all(input_to_process, &has_error);

        for (size_t i = 0; i < tokens.count; ++i) {
            token_print(&tokens.items[i]);
        }

        int exit_code = SHELL_EXIT_SUCCESS;
        if (has_error) {
            shell_error("syntax error in input tokens");
            exit_code = SHELL_EXIT_SYNTAX_ERROR;
        }

        token_array_free(&tokens);
        if (allocated_input) {
            free(allocated_input);
        }
        return exit_code;
    }

    if (dump_ast) {
        // AST dump will be implemented later
        shell_error("--dump-ast is not yet implemented (pending parser stage)");
        if (allocated_input) {
            free(allocated_input);
        }
        return SHELL_EXIT_FAILURE;
    }

    (void)dump_ast;

    if (allocated_input) {
        free(allocated_input);
    }
    return SHELL_EXIT_SUCCESS;
}
