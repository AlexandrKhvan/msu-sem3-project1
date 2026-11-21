#include "executor.h"
#include "builtins.h"
#include "common.h"
#include "fd.h"
#include "redirection.h"
#include "util.h"
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static vector_t command_paths(const char *name);
static void append_path(vector_t *paths, const char *directory, size_t length, const char *name);
static int wait_command(pid_t child);
[[noreturn]] static void exec_command(char *const argv[], const vector_t *paths);
static bool has_background(const ast_node_t *node);
static int run_node(const ast_node_t *node, shell_state_t *shell);
static int run_simple(char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell);
static int run_subshell(const ast_node_t *node, shell_state_t *shell);
static int run_pipeline(const ast_node_t *node, shell_state_t *shell);
[[noreturn]] static void run_pipeline_stage(const ast_node_t *node, shell_state_t *shell,
                                        int input, const int output[2], const int start[2]);

int executor_run(const ast_node_t *node, shell_state_t *shell) {
    if (!node) return shell->last_status;
    if (has_background(node)) {
        shell_error("background execution is not implemented yet");
        return SHELL_EXIT_FAILURE;
    }
    return run_node(node, shell);
}

int executor_run_argv(char *const argv[], shell_state_t *shell) {
    return run_simple(argv, nullptr, 0, shell);
}

static bool has_background(const ast_node_t *node) {
    switch (node->type) {
        case NODE_BACKGROUND:
            return true;
        case NODE_AND:
        case NODE_OR:
        case NODE_SEQUENCE:
            return has_background(node->as.binary.left) || has_background(node->as.binary.right);
        case NODE_SUBSHELL:
            return has_background(node->as.subshell.body);
        case NODE_PIPELINE:
            for (size_t i = 0; i < node->as.pipeline.count; ++i) {
                if (has_background(node->as.pipeline.commands[i])) return true;
            }
            return false;
        case NODE_COMMAND:
            return false;
    }
    return false;
}

static int run_node(const ast_node_t *node, shell_state_t *shell) {
    int status = SHELL_EXIT_FAILURE;
    switch (node->type) {
        case NODE_COMMAND:
            status = run_simple(node->as.command.argv, node->as.command.redirs,
                                node->as.command.redir_count, shell);
            break;
        case NODE_SUBSHELL:
            status = run_subshell(node, shell);
            break;
        case NODE_PIPELINE:
            status = run_pipeline(node, shell);
            break;
        case NODE_SEQUENCE:
        case NODE_AND:
        case NODE_OR:
            status = run_node(node->as.binary.left, shell);
            if (!shell->exit_requested &&
                (node->type == NODE_SEQUENCE ||
                 (node->type == NODE_AND && status == SHELL_EXIT_SUCCESS) ||
                 (node->type == NODE_OR && status != SHELL_EXIT_SUCCESS))) {
                status = run_node(node->as.binary.right, shell);
            }
            break;
        case NODE_BACKGROUND:
            break;
    }
    shell->last_status = status;
    return status;
}

static int run_simple(char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell) {
    builtin_fn builtin = builtin_find(argv[0]);
    if (builtin) {
        if (!count) return builtin(shell, argv);
        saved_stdio_t saved;
        if (!redirections_save(redirs, count, &saved)) return SHELL_EXIT_FAILURE;
        int status = SHELL_EXIT_FAILURE;
        if (redirections_apply(redirs, count)) status = builtin(shell, argv);
        return redirections_restore(&saved) ? status : SHELL_EXIT_FAILURE;
    }
    vector_t paths = command_paths(argv[0]);
    pid_t child = fork();
    if (child == 0) {
        if (!redirections_apply(redirs, count)) _exit(SHELL_EXIT_FAILURE);
        exec_command(argv, &paths);
    }
    int saved_errno = errno;
    vector_destroy(&paths, free_string_element);
    if (child < 0) {
        shell_cmd_error(argv[0], "fork: %s", strerror(saved_errno));
        return SHELL_EXIT_FAILURE;
    }
    return wait_command(child);
}

static int run_subshell(const ast_node_t *node, shell_state_t *shell) {
    pid_t child = fork();
    if (child < 0) {
        shell_error("fork: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    if (child == 0) {
        if (!redirections_apply(node->as.subshell.redirs, node->as.subshell.redir_count))
            _exit(SHELL_EXIT_FAILURE);
        _exit(run_node(node->as.subshell.body, shell));
    }
    return wait_command(child);
}

static int run_pipeline(const ast_node_t *node, shell_state_t *shell) {
    int start[2];
    if (!fd_pipe(start)) {
        shell_error("pipe: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    vector_t children = vector_init(sizeof(pid_t));
    vector_reserve(&children, node->as.pipeline.count);
    int input = -1;
    for (size_t i = 0; i < node->as.pipeline.count; ++i) {
        int output[2] = {-1, -1};
        if (i + 1 < node->as.pipeline.count && !fd_pipe(output)) {
            shell_error("pipe: %s", strerror(errno));
            break;
        }
        pid_t child = fork();
        if (child == 0) run_pipeline_stage(node->as.pipeline.commands[i], shell, input, output, start);
        int error = errno;
        fd_close(input);
        fd_close(output[1]);
        input = output[0];
        if (child < 0) {
            shell_error("fork: %s", strerror(error));
            break;
        }
        vector_push(&children, &child);
    }
    fd_close(input);
    fd_close(start[0]);
    bool complete = children.count == node->as.pipeline.count;
    pid_t *pids = children.data;
    if (!complete) {
        for (size_t i = 0; i < children.count; ++i) {
            if (kill(pids[i], SIGKILL) < 0 && errno != ESRCH)
                shell_error("kill: %s", strerror(errno));
        }
    }
    fd_close(start[1]);
    int status = SHELL_EXIT_FAILURE;
    for (size_t i = 0; i < children.count; ++i) status = wait_command(pids[i]);
    vector_destroy(&children, nullptr);
    return complete ? status : SHELL_EXIT_FAILURE;
}

[[noreturn]] static void run_pipeline_stage(const ast_node_t *node, shell_state_t *shell,
                                         int input, const int output[2], const int start[2]) {
    fd_close(start[1]);
    fd_close(output[0]);
    if ((input >= 0 && fd_replace(input, STDIN_FILENO) < 0) ||
        (output[1] >= 0 && fd_replace(output[1], STDOUT_FILENO) < 0)) {
        shell_error("dup2: %s", strerror(errno));
        _exit(SHELL_EXIT_FAILURE);
    }
    fd_close(input);
    fd_close(output[1]);
    char byte;
    ssize_t ready;
    do { ready = read(start[0], &byte, 1); } while (ready < 0 && errno == EINTR);
    if (ready < 0) {
        shell_error("pipeline start: %s", strerror(errno));
        _exit(SHELL_EXIT_FAILURE);
    }
    fd_close(start[0]);

    if (node->type == NODE_SUBSHELL) {
        if (!redirections_apply(node->as.subshell.redirs, node->as.subshell.redir_count))
            _exit(SHELL_EXIT_FAILURE);
        _exit(run_node(node->as.subshell.body, shell));
    }
    if (!redirections_apply(node->as.command.redirs, node->as.command.redir_count))
        _exit(SHELL_EXIT_FAILURE);
    char **argv = node->as.command.argv;
    builtin_fn builtin = builtin_find(argv[0]);
    if (builtin) _exit(builtin(shell, argv));
    vector_t paths = command_paths(argv[0]);
    exec_command(argv, &paths);
}

static void append_path(vector_t *paths, const char *directory, size_t length, const char *name) {
    vector_t path = vector_init(sizeof(char));
    if (length) {
        string_append(&path, directory, length);
        string_append(&path, "/", 1);
    }
    string_append(&path, name, strlen(name));
    char *owned = vector_take(&path);
    vector_push(paths, &owned);
}

static vector_t command_paths(const char *name) {
    vector_t paths = vector_init(sizeof(char *));
    if (!*name || strchr(name, '/')) {
        append_path(&paths, "", 0, name);
        return paths;
    }
    const char *path = getenv("PATH");
    vector_t fallback = vector_init(sizeof(char));
    if (!path) {
        size_t length = confstr(_CS_PATH, nullptr, 0);
        xcheck(length > 0, "cannot obtain the default executable search path");
        vector_reserve(&fallback, length);
        size_t actual = confstr(_CS_PATH, fallback.data, fallback.capacity);
        xcheck(actual > 0 && actual <= fallback.capacity, "cannot obtain the default executable search path");
        path = fallback.data;
    }
    do {
        const char *colon = strchr(path, ':');
        append_path(&paths, path, colon ? (size_t)(colon - path) : strlen(path), name);
        if (!colon) break;
        path = colon + 1;
    } while (true);
    vector_destroy(&fallback, nullptr);
    return paths;
}

[[noreturn]] static void exec_command(char *const argv[], const vector_t *paths) {
    int error = ENOENT, status = SHELL_EXIT_NOT_FOUND;
    char **candidates = paths->data;
    for (size_t i = 0; i < paths->count; ++i) {
        int result;
        do { result = execv(candidates[i], argv); } while (result < 0 && errno == EINTR);
        int reason = errno;
        if (reason == ENOENT || reason == ENOTDIR) {
            struct stat info;
            do { result = stat(candidates[i], &info); } while (result < 0 && errno == EINTR);
            if (result == 0 && status == SHELL_EXIT_NOT_FOUND) {
                error = reason;
                status = SHELL_EXIT_CANNOT_EXEC;
            }
            continue;
        }
        error = reason;
        status = SHELL_EXIT_CANNOT_EXEC;
        if (reason != EACCES) break;
    }
    shell_cmd_error(argv[0], "%s", strerror(error));
    _exit(status);
}

static int wait_command(pid_t child) {
    int status;
    pid_t result;
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    if (result < 0) {
        shell_error("waitpid: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return SHELL_EXIT_SIGNAL_BASE + WTERMSIG(status);
    return SHELL_EXIT_FAILURE;
}
