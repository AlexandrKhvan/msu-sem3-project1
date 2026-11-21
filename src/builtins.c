#include "builtins.h"
#include "common.h"
#include "util.h"
#include <ctype.h>
#include <unistd.h>

static int builtin_cd(shell_state_t *shell, char *const argv[]);
static int builtin_pwd(shell_state_t *shell, char *const argv[]);
static int builtin_echo(shell_state_t *shell, char *const argv[]);
static int builtin_help(shell_state_t *shell, char *const argv[]);
static int builtin_exit(shell_state_t *shell, char *const argv[]);
static int builtin_pending(shell_state_t *shell, char *const argv[]);
static bool write_text(const char *command, const char *text);
static bool parse_exit_status(const char *text, int *status);

builtin_fn builtin_find(const char *name) {
    static const struct { const char *name; builtin_fn run; } builtins[] = {
        {"cd", builtin_cd}, {"pwd", builtin_pwd}, {"echo", builtin_echo},
        {"help", builtin_help}, {"exit", builtin_exit},
        {"jobs", builtin_pending}, {"fg", builtin_pending}, {"bg", builtin_pending},
        {"kill", builtin_pending}, {"wait", builtin_pending}
    };
    for (size_t i = 0; i < sizeof(builtins) / sizeof(*builtins); ++i)
        if (!strcmp(name, builtins[i].name)) return builtins[i].run;
    return nullptr;
}

static bool write_text(const char *command, const char *text) {
    size_t remaining = strlen(text);
    while (remaining) {
        ssize_t written = write(STDOUT_FILENO, text, remaining);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            shell_cmd_error(command, "%s", strerror(written ? errno : EIO));
            return false;
        }
        text += written;
        remaining -= (size_t)written;
    }
    return true;
}

static int builtin_cd(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1] && argv[2]) {
        shell_cmd_error("cd", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    const char *path = argv[1] ? argv[1] : getenv("HOME");
    if (!path) {
        shell_cmd_error("cd", "HOME not set");
        return SHELL_EXIT_FAILURE;
    }
    if (!strcmp(path, "-") && argv[1]) {
        shell_cmd_error("cd", "cd - is not supported");
        return SHELL_EXIT_FAILURE;
    }
    int result;
    do { result = chdir(path); } while (result < 0 && errno == EINTR);
    if (result < 0) shell_cmd_error("cd", "%s: %s", path, strerror(errno));
    return result < 0 ? SHELL_EXIT_FAILURE : SHELL_EXIT_SUCCESS;
}

static int builtin_pwd(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("pwd", "arguments and options are not supported");
        return SHELL_EXIT_FAILURE;
    }
    vector_t path = vector_init(sizeof(char));
    vector_reserve(&path, 128);
    while (!getcwd(path.data, path.capacity)) {
        if (errno == EINTR) continue;
        if (errno != ERANGE) {
            shell_cmd_error("pwd", "%s", strerror(errno));
            vector_destroy(&path, nullptr);
            return SHELL_EXIT_FAILURE;
        }
        vector_reserve(&path, xmul(path.capacity, 2));
    }
    bool ok = write_text("pwd", path.data) && write_text("pwd", "\n");
    vector_destroy(&path, nullptr);
    return ok ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

static int builtin_echo(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    size_t first = 1;
    bool newline = true;
    if (argv[first] && !strcmp(argv[first], "-n")) {
        newline = false;
        first++;
    }
    if (argv[first] && argv[first][0] == '-' && argv[first][1] &&
        strspn(argv[first] + 1, "neE") == strlen(argv[first] + 1)) {
        shell_cmd_error("echo", "unsupported option '%s'", argv[first]);
        return SHELL_EXIT_FAILURE;
    }
    for (size_t i = first; argv[i]; ++i) {
        if (i != first && !write_text("echo", " ")) return SHELL_EXIT_FAILURE;
        if (!write_text("echo", argv[i])) return SHELL_EXIT_FAILURE;
    }
    return !newline || write_text("echo", "\n") ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

static int builtin_help(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("help", "arguments are not supported");
        return SHELL_EXIT_FAILURE;
    }
    return write_text("help",
        "Executes simple external commands (using PATH or an explicit path).\n"
        "Builtins:\n"
        "cd [directory]       change directory (default: HOME)\n"
        "pwd                  print current directory\n"
        "echo [-n] [args...]   print arguments literally\n"
        "help                 show this help\n"
        "exit [status]        exit (default: last status)\n"
        "jobs, fg, bg, kill, wait: not implemented yet\n"
        "Enter commands on separate lines.\n"
        "Redirections, pipelines, lists, subshells and background execution are not implemented yet.\n")
        ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

static bool parse_exit_status(const char *text, int *status) {
    char *end;
    errno = 0;
    long long value = strtoll(text, &end, 10);
    if (end == text || errno == ERANGE) return false;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return false;
    *status = (int)((unsigned long long)value % 256);
    return true;
}

static int builtin_exit(shell_state_t *shell, char *const argv[]) {
    int status = shell->last_status;
    if (argv[1] && !parse_exit_status(argv[1], &status)) {
        shell_cmd_error("exit", "%s: numeric argument required", argv[1]);
        shell->exit_requested = true;
        return SHELL_EXIT_SYNTAX_ERROR;
    }
    if (argv[1] && argv[2]) {
        shell_cmd_error("exit", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    shell->exit_requested = true;
    return status;
}

static int builtin_pending(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    shell_cmd_error(argv[0], "job control is not implemented yet");
    return SHELL_EXIT_FAILURE;
}
