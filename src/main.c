/* CLI and input loop for the lexer/parser stage. Executor is not implemented. */
#include "common.h"
#include "input.h"
#include "lexer.h"
#include "parser.h"
#include <unistd.h>

typedef enum { MODE_CHECK, MODE_TOKENS, MODE_AST } output_mode_t;
typedef struct { output_mode_t mode; const char *command; bool help; } options_t;
enum { NEED_MORE = -1 };

static bool parse_options(int argc, char **argv, options_t *options);
static void usage(const char *name);
static int process(const char *source, output_mode_t mode, bool allow_more);
static int read_loop(bool interactive, output_mode_t mode);
static int lexer_error(const token_array_t *tokens);

int main(int argc, char **argv) {
    options_t options = {0};
    if (!parse_options(argc, argv, &options)) return SHELL_EXIT_FAILURE;
    if (options.help) { usage(argv[0]); return SHELL_EXIT_SUCCESS; }
    if (options.command) return process(options.command, options.mode, false);
    if (options.mode == MODE_CHECK) return read_loop(isatty(STDIN_FILENO), options.mode);

    /* Dump modes consume the whole stream and exit as specified. */
    vector_t source = vector_init(sizeof(char));
    int status;
    if (input_read_all(STDIN_FILENO, &source) < 0) {
        shell_error("reading stdin: %s", strerror(errno));
        status = SHELL_EXIT_FAILURE;
    } else status = process(source.data ? source.data : "", options.mode, false);
    vector_destroy(&source, nullptr);
    return status;
}

static void usage(const char *name) {
    fprintf(stderr, "Usage: %s [-c command] [--dump-tokens | --dump-ast]\n", name);
    fprintf(stderr, "Lexer/parser stage: command execution is not implemented.\n");
}

static bool parse_options(int argc, char **argv, options_t *options) {
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            options->help = true;
            return true;
        }
        if (!strcmp(argv[i], "-c")) {
            if (options->command || i + 1 == argc) {
                shell_error("-c requires exactly one command argument");
                return false;
            }
            options->command = argv[++i];
        } else if (!strcmp(argv[i], "--dump-tokens") || !strcmp(argv[i], "--dump-ast")) {
            output_mode_t mode = !strcmp(argv[i], "--dump-tokens") ? MODE_TOKENS : MODE_AST;
            if (options->mode != MODE_CHECK && options->mode != mode) {
                shell_error("cannot specify both --dump-tokens and --dump-ast");
                return false;
            }
            options->mode = mode;
        } else {
            shell_error("unrecognized option '%s'", argv[i]);
            return false;
        }
    }
    return true;
}

static int lexer_error(const token_array_t *tokens) {
    for (size_t i = 0; i < tokens->count; ++i) {
        const token_t *token = &tokens->items[i];
        if (token->type == TOKEN_ERROR) {
            shell_error("line %zu, column %zu: %s", token->line, token->column, token_text(token));
            break;
        }
    }
    return SHELL_EXIT_SYNTAX_ERROR;
}

static int process(const char *source, output_mode_t mode, bool allow_more) {
    bool lex_error = false;
    token_array_t tokens = lexer_tokenize_all(source, &lex_error);
    parser_t parser = parser_init(tokens.items, tokens.count);
    ast_node_t *root = nullptr;
    int status = SHELL_EXIT_SUCCESS;
    if (mode == MODE_TOKENS) {
        for (size_t i = 0; i < tokens.count; ++i) token_print(&tokens.items[i]);
    }
    if (allow_more && tokens.incomplete) status = NEED_MORE;
    else if (lex_error) status = lexer_error(&tokens);
    else if (mode != MODE_TOKENS) {
        root = parser_parse(&parser);
        if (allow_more && parser.incomplete) status = NEED_MORE;
        else if (parser.has_error) {
            shell_error("line %zu, column %zu: %s", parser.error_line, parser.error_col,
                        parser.error_msg);
            status = SHELL_EXIT_SYNTAX_ERROR;
        } else if (root) {
            if (mode == MODE_AST) ast_print(root, 0, stdout);
            else {
                shell_error("command execution is not implemented (lexer/parser stage)");
                status = SHELL_EXIT_FAILURE;
            }
        }
    }
    ast_node_free(root);
    parser_destroy(&parser);
    token_array_free(&tokens);
    return status;
}

static int read_loop(bool interactive, output_mode_t mode) {
    vector_t source = vector_init(sizeof(char));
    int status = SHELL_EXIT_SUCCESS;
    while (true) {
        if (interactive) {
            if (fputs(source.count ? "> " : "mysh$ ", stderr) == EOF || fflush(stderr) == EOF) {
                status = SHELL_EXIT_FAILURE;
                break;
            }
        }
        int read_status = input_read_line(STDIN_FILENO, &source);
        if (read_status < 0) {
            shell_error("reading stdin: %s", strerror(errno));
            status = SHELL_EXIT_FAILURE;
            break;
        }
        if (!read_status) {
            if (source.count) status = process(source.data, mode, false);
            break;
        }
        int current = process(source.data, mode, true);
        if (current == NEED_MORE) continue;
        status = current;
        vector_destroy(&source, nullptr);
        if (!interactive && status != SHELL_EXIT_SUCCESS) break;
    }
    vector_destroy(&source, nullptr);
    return status;
}
