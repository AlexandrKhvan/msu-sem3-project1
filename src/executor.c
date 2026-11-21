#include "executor.h"
#include "builtins.h"
#include "common.h"
#include "util.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static vector_t command_paths(const char *name);
static void append_path(vector_t *paths, const char *directory, size_t length, const char *name);
static int wait_command(pid_t child);
static void exec_command(char *const argv[], const vector_t *paths);

int executor_run(const ast_node_t *node, shell_state_t *shell) {
    if (!node) return shell->last_status;
    if (node->type != NODE_COMMAND || node->as.command.redir_count) {
        shell_error("stage 1 supports simple commands only; redirections, pipelines, "
                    "lists, subshells and background execution are not implemented");
        return SHELL_EXIT_FAILURE;
    }
    return executor_run_argv(node->as.command.argv, shell);
}

int executor_run_argv(char *const argv[], shell_state_t *shell) {
    builtin_fn builtin = builtin_find(argv[0]);
    if (builtin) return builtin(shell, argv);
    vector_t paths = command_paths(argv[0]);
    pid_t child = fork();
    if (child == 0) exec_command(argv, &paths);
    int saved_errno = errno;
    vector_destroy(&paths, free_string_element);
    if (child < 0) {
        shell_cmd_error(argv[0], "fork: %s", strerror(saved_errno));
        return SHELL_EXIT_FAILURE;
    }
    return wait_command(child);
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

static void exec_command(char *const argv[], const vector_t *paths) {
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
