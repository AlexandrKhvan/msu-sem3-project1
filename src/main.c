#include "common.h"
#include "executor.h"
#include "history.h"
#include "input.h"
#include "jobs.h"
#include "lexer.h"
#include "line_editor.h"
#include "parser.h"
#include "shell.h"
#include <signal.h>
#include <unistd.h>

#define MODE_EXEC 0
#define MODE_TOKENS 1
#define MODE_AST 2

typedef struct {
    int mode;
    const char *command;
    bool help;
} options_t;

static bool parse_options(int argc, char **argv, options_t *options);
static void usage(const char *name);
static process_result_t process(shell_state_t *shell, const char *source, int mode, bool allow_more);
static int read_loop(shell_state_t *shell, int mode);
static int lexer_error(const token_array_t *tokens);

int main(int argc, char **argv) {
    options_t options = {0};
    if (!parse_options(argc, argv, &options)) {
        return SHELL_EXIT_FAILURE;
    }
    if (options.help) {
        usage(argv[0]);
        return SHELL_EXIT_SUCCESS;
    }
    // интерактивный режим: обычный запуск без -c и stdin привязан к терминалу
    bool interactive = options.mode == MODE_EXEC && !options.command && isatty(STDIN_FILENO);
    shell_state_t shell = shell_init(interactive);
    if (options.mode == MODE_EXEC) {
        jobs_init(shell.interactive);
        if (shell.interactive) {
            history_init();
        }
    }

    if (options.command) {
        shell_record_result(&shell, process(&shell, options.command, options.mode, false));
        if (options.mode == MODE_EXEC) {
            jobs_cleanup();
        }
        return shell.last_status;
    }
    if (options.mode == MODE_EXEC) {
        int status = read_loop(&shell, options.mode);
        if (shell.interactive) {
            history_cleanup();
        }
        jobs_cleanup();
        return status;
    }

    vector_t source = vector_init(sizeof(char));
    if (input_read_all(STDIN_FILENO, &source) < 0) {
        shell_error("reading stdin: %s", strerror(errno));
        shell_record_result(&shell, (process_result_t){RESULT_INPUT_ERROR, SHELL_EXIT_FAILURE});
    } else {
        const char *text = source.data ? source.data : "";
        shell_record_result(&shell, process(&shell, text, options.mode, false));
    }
    vector_destroy(&source, nullptr);
    return shell.last_status;
}

static void usage(const char *name) {
    fprintf(stderr, "Usage: %s [-c command] [--dump-tokens | --dump-ast]\n", name);
    fprintf(stderr, "Supports external commands, builtins, redirections, pipelines, lists, subshells, and job control.\n");
    fprintf(stderr, "Without -c, reads commands from stdin; shows a prompt and raw-mode editor on a terminal.\n");
    fprintf(stderr, "--dump-tokens and --dump-ast show parsing results without executing commands.\n");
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
            int mode = !strcmp(argv[i], "--dump-tokens") ? MODE_TOKENS : MODE_AST;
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

static process_result_t process(shell_state_t *shell, const char *source, int mode, bool allow_more) {
    bool lex_error = false;
    token_array_t tokens = lexer_tokenize_all(source, &lex_error);
    parser_t parser = parser_init(tokens.items, tokens.count);
    ast_node_t *root = nullptr;
    process_result_t result = {RESULT_EMPTY, SHELL_EXIT_SUCCESS};

    if (mode == MODE_TOKENS) {
        for (size_t i = 0; i < tokens.count; ++i) {
            token_print(&tokens.items[i]);
        }
    }
    if (allow_more && tokens.incomplete) {
        result.kind = RESULT_NEED_MORE;
    } else if (lex_error) {
        result = (process_result_t){RESULT_SYNTAX_ERROR, lexer_error(&tokens)};
    } else if (mode != MODE_TOKENS) {
        root = parser_parse(&parser);
        if (allow_more && parser.incomplete) {
            result.kind = RESULT_NEED_MORE;
        } else if (parser.has_error) {
            shell_error("line %zu, column %zu: %s", parser.error_line, parser.error_col, parser.error_msg);
            result = (process_result_t){RESULT_SYNTAX_ERROR, SHELL_EXIT_SYNTAX_ERROR};
        } else if (root) {
            result.kind = RESULT_COMMAND;
            if (mode == MODE_AST) {
                ast_print(root, 0, stdout);
            } else {
                result.status = executor_run(root, shell);
            }
        }
    }

    ast_node_free(root);
    parser_destroy(&parser);
    token_array_free(&tokens);
    return result;
}

static int read_loop(shell_state_t *shell, int mode) {
    vector_t source = vector_init(sizeof(char));
    while (true) {
        if (!source.count) {
            // уведомления о Done/Stopped печатаем только перед основным prompt, не посреди многострочного "> "
            if (shell->interactive) {
                jobs_notify();
            } else {
                jobs_reap();
            }
        }
        size_t prev_len = source.count ? source.count - 1 : 0;
        int read_status;
        if (shell->interactive) {
            char *prompt = line_editor_prompt(source.count > 0);
            read_status = line_editor_read_line(STDIN_FILENO, STDERR_FILENO, prompt, &source);
            free(prompt);
            if (read_status == INPUT_LINE && source.count > prev_len + 1) {
                history_add((const char *)source.data + prev_len);
            }
        } else {
            read_status = input_read_line(STDIN_FILENO, &source);
        }

        if (read_status == INPUT_INTERRUPTED) {
            vector_destroy(&source, nullptr);
            shell->last_status = SHELL_EXIT_SIGNAL_BASE + SIGINT;
            shell->exit_warned = false;
            continue;
        }
        if (read_status < 0) {
            shell_error("reading stdin: %s", strerror(errno));
            shell_record_result(shell, (process_result_t){RESULT_INPUT_ERROR, SHELL_EXIT_FAILURE});
            break;
        }
        if (read_status == INPUT_EOF) {
            if (source.count) {
                shell_record_result(shell, process(shell, source.data, mode, false));
                break;
            }
            if (shell->interactive && jobs_has_stopped() && !shell->exit_warned) {
                // первый Ctrl-D при остановленных заданиях только предупреждает; второй выйдет
                (void)fputc('\n', stderr);
                shell_cmd_error("exit", "there are stopped jobs");
                shell->exit_warned = true;
                shell->last_status = SHELL_EXIT_FAILURE;
                continue;
            }
            if (shell->interactive) {
                // перед выходом шлем SIGHUP всем незавершенным заданиям (кроме disown)
                jobs_hup_all();
            }
            break;
        }
        process_result_t current = process(shell, source.data, mode, true);
        if (current.kind == RESULT_NEED_MORE) {
            // незакрытая кавычка, '\' в конце или оператор вроде '|'/'&&' -> дочитываем следующую строку
            continue;
        }
        if (current.kind == RESULT_SYNTAX_ERROR) {
            shell->exit_warned = false;
        }
        bool stop = shell_record_result(shell, current);
        vector_destroy(&source, nullptr);
        if (stop) {
            if (shell->exit_requested && shell->interactive) {
                jobs_hup_all();
            }
            break;
        }
    }
    vector_destroy(&source, nullptr);
    return shell->last_status;
}
