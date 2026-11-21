#include "common.h"
#include "executor.h"
#include "input.h"
#include "lexer.h"
#include "parser.h"
#include "shell.h"
#include <unistd.h>

typedef enum { MODE_EXEC, MODE_TOKENS, MODE_AST } output_mode_t;
typedef struct { output_mode_t mode; const char *command; bool help; } options_t;
static bool parse_options(int argc, char **argv, options_t *options);
static void usage(const char *name);
static process_result_t process(shell_state_t *shell, const char *source, output_mode_t mode, bool allow_more);
static int read_loop(shell_state_t *shell, output_mode_t mode);
static int lexer_error(const token_array_t *tokens);

int main(int argc, char **argv) {
    options_t options = {0};
    if (!parse_options(argc, argv, &options)) return SHELL_EXIT_FAILURE;
    if (options.help) { usage(argv[0]); return SHELL_EXIT_SUCCESS; }
    shell_state_t shell = shell_init(!options.command && isatty(STDIN_FILENO));
    if (options.command) {
        shell_record_result(&shell, process(&shell, options.command, options.mode, false));
        return shell.last_status;
    }
    if (options.mode == MODE_EXEC) return read_loop(&shell, options.mode);

    vector_t source = vector_init(sizeof(char));
    if (input_read_all(STDIN_FILENO, &source) < 0) {
        shell_error("reading stdin: %s", strerror(errno));
        shell_record_result(&shell, (process_result_t){ RESULT_INPUT_ERROR, SHELL_EXIT_FAILURE });
    } else shell_record_result(&shell, process(&shell, source.data ? source.data : "", options.mode, false));
    vector_destroy(&source, nullptr);
    return shell.last_status;
}

static void usage(const char *name) {
    fprintf(stderr, "Usage: %s [-c command] [--dump-tokens | --dump-ast]\n", name);
    fprintf(stderr, "Executes simple external commands and builtins: cd, pwd, echo, help, exit.\n");
    fprintf(stderr, "Without -c, reads commands from stdin; shows a prompt on a terminal.\n");
    fprintf(stderr, "--dump-tokens and --dump-ast show parsing results without executing commands.\n");
    fprintf(stderr, "Redirections, pipelines, lists, subshells and jobs are not implemented yet.\n");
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
            if (options->mode != MODE_EXEC && options->mode != mode) {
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

static process_result_t process(shell_state_t *shell, const char *source, output_mode_t mode, bool allow_more) {
    bool lex_error = false;
    token_array_t tokens = lexer_tokenize_all(source, &lex_error);
    parser_t parser = parser_init(tokens.items, tokens.count);
    ast_node_t *root = nullptr;
    process_result_t result = { RESULT_EMPTY, SHELL_EXIT_SUCCESS };
    if (mode == MODE_TOKENS) {
        for (size_t i = 0; i < tokens.count; ++i) token_print(&tokens.items[i]);
    }
    if (allow_more && tokens.incomplete) result.kind = RESULT_NEED_MORE;
    else if (lex_error) result = (process_result_t){ RESULT_SYNTAX_ERROR, lexer_error(&tokens) };
    else if (mode != MODE_TOKENS) {
        root = parser_parse(&parser);
        if (allow_more && parser.incomplete) result.kind = RESULT_NEED_MORE;
        else if (parser.has_error) {
            shell_error("line %zu, column %zu: %s", parser.error_line, parser.error_col,
                        parser.error_msg);
            result = (process_result_t){ RESULT_SYNTAX_ERROR, SHELL_EXIT_SYNTAX_ERROR };
        } else if (root) {
            result.kind = RESULT_COMMAND;
            if (mode == MODE_AST) ast_print(root, 0, stdout);
            else result.status = executor_run(root, shell);
        }
    }
    ast_node_free(root);
    parser_destroy(&parser);
    token_array_free(&tokens);
    return result;
}

static int read_loop(shell_state_t *shell, output_mode_t mode) {
    vector_t source = vector_init(sizeof(char));
    while (true) {
        if (shell->interactive) {
            if (fputs(source.count ? "> " : "mysh$ ", stderr) == EOF || fflush(stderr) == EOF) {
                shell_record_result(shell, (process_result_t){ RESULT_INPUT_ERROR, SHELL_EXIT_FAILURE });
                break;
            }
        }
        int read_status = input_read_line(STDIN_FILENO, &source);
        if (read_status < 0) {
            shell_error("reading stdin: %s", strerror(errno));
            shell_record_result(shell, (process_result_t){ RESULT_INPUT_ERROR, SHELL_EXIT_FAILURE });
            break;
        }
        if (!read_status) {
            if (source.count) shell_record_result(shell, process(shell, source.data, mode, false));
            break;
        }
        process_result_t current = process(shell, source.data, mode, true);
        if (current.kind == RESULT_NEED_MORE) continue;
        bool stop = shell_record_result(shell, current);
        vector_destroy(&source, nullptr);
        if (stop) break;
    }
    vector_destroy(&source, nullptr);
    return shell->last_status;
}
