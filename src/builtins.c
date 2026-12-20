#include "builtins.h"
#include "shell.h"
#include "common.h"
#include "fd.h"
#include "history.h"
#include "jobs.h"
#include "signals.h"
#include "util.h"
#include <ctype.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

static int builtin_cd(shell_state_t *shell, char *const argv[]);
static int builtin_pwd(shell_state_t *shell, char *const argv[]);
static int builtin_echo(shell_state_t *shell, char *const argv[]);
static int builtin_help(shell_state_t *shell, char *const argv[]);
static int builtin_exit(shell_state_t *shell, char *const argv[]);
static int builtin_umask(shell_state_t *shell, char *const argv[]);
static int builtin_jobs(shell_state_t *shell, char *const argv[]);
static int builtin_fg(shell_state_t *shell, char *const argv[]);
static int builtin_bg(shell_state_t *shell, char *const argv[]);
static int builtin_kill(shell_state_t *shell, char *const argv[]);
static int builtin_wait(shell_state_t *shell, char *const argv[]);
static int builtin_disown(shell_state_t *shell, char *const argv[]);
static int builtin_test(shell_state_t *shell, char *const argv[]);
static int builtin_ulimit(shell_state_t *shell, char *const argv[]);
static int builtin_history(shell_state_t *shell, char *const argv[]);
static bool write_text(const char *command, const char *text);
static bool parse_exit_status(const char *text, int *status);
static bool parse_int64(const char *text, long long *out);
static bool is_test_binary_op(const char *op);
static int eval_test(char *const argv[], size_t argc);

// таблица обычных встроенных команд (exec сюда не входит, т.к. обрабатывается отдельно в executor.c)
builtin_fn builtin_find(const char *name) {
    static const struct {
        const char *name;
        builtin_fn run;
    } builtins[] = {
        {"cd", builtin_cd},         {"pwd", builtin_pwd},
        {"echo", builtin_echo},     {"help", builtin_help},
        {"exit", builtin_exit},     {"umask", builtin_umask},
        {"jobs", builtin_jobs},     {"fg", builtin_fg},
        {"bg", builtin_bg},         {"kill", builtin_kill},
        {"wait", builtin_wait},     {"disown", builtin_disown},
        {"test", builtin_test},     {"ulimit", builtin_ulimit},
        {"history", builtin_history},
    };
    for (size_t i = 0; i < sizeof(builtins) / sizeof(*builtins); ++i) {
        if (!strcmp(name, builtins[i].name)) {
            return builtins[i].run;
        }
    }
    return nullptr;
}

// пишем напрямую в FD 1 без буфера printf, чтобы при перенаправлениях (echo a > f) ничего не потерялось
static bool write_text(const char *command, const char *text) {
    if (!fd_write_all(STDOUT_FILENO, text, strlen(text))) {
        shell_cmd_error(command, "%s", strerror(errno));
        return false;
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
    // cd - не поддерживаем (проверяем argv[1], чтобы не перепутать с HOME="-")
    if (!strcmp(path, "-") && argv[1]) {
        shell_cmd_error("cd", "cd - is not supported");
        return SHELL_EXIT_FAILURE;
    }
    int result;
    do {
        result = chdir(path);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        shell_cmd_error("cd", "%s: %s", path, strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    return SHELL_EXIT_SUCCESS;
}

static int builtin_pwd(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("pwd", "arguments and options are not supported");
        return SHELL_EXIT_FAILURE;
    }
    // буфер расширяем динамически при ERANGE, чтобы не упираться в лимит PATH_MAX
    vector_t path = vector_init(sizeof(char));
    vector_reserve(&path, 128);
    while (!getcwd(path.data, path.capacity)) {
        if (errno == EINTR) {
            continue;
        }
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
    // флаги из n/e/E (-e, -E, -nn) отвергаем по ТЗ, а строки вроде -x печатаем буквально
    if (argv[first] &&
        argv[first][0] == '-' &&
        argv[first][1] != '\0' &&
        strspn(argv[first] + 1, "neE") == strlen(argv[first] + 1)) {
        shell_cmd_error("echo", "unsupported option '%s'", argv[first]);
        return SHELL_EXIT_FAILURE;
    }
    for (size_t i = first; argv[i]; ++i) {
        if (i != first && !write_text("echo", " ")) {
            return SHELL_EXIT_FAILURE;
        }
        if (!write_text("echo", argv[i])) {
            return SHELL_EXIT_FAILURE;
        }
    }
    if (newline && !write_text("echo", "\n")) {
        return SHELL_EXIT_FAILURE;
    }
    return SHELL_EXIT_SUCCESS;
}

static int builtin_help(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("help", "arguments are not supported");
        return SHELL_EXIT_FAILURE;
    }
    bool ok = write_text(
        "help",
        "Executes external commands (using PATH or an explicit path).\n"
        "Builtins:\n"
        "cd [directory]           change directory (default: HOME)\n"
        "pwd                      print current directory\n"
        "echo [-n] [args...]      print arguments literally\n"
        "help                     show this help\n"
        "exit [status]            exit (default: last status)\n"
        "exec [cmd [args...]]     replace shell with command or apply redirections\n"
        "umask [octal_mask]       print or set file creation mask\n"
        "jobs                     list active jobs\n"
        "fg [%n|%+|%-]            move job to foreground\n"
        "bg [%n|%+|%-]            resume stopped job in background\n"
        "kill [-s SIG|-SIG] id... send signal to process or job\n"
        "wait [pid|%n...]         wait for background jobs\n"
        "disown [%n|%+|%-]        remove job from job table\n"
        "test expr                evaluate file, string, or integer condition\n"
        "ulimit (-n|-t|-v) [val]  get or set process resource limits\n"
        "history                  print command history\n"
        "Supported: <, >, >>, <>, &>, &>>, pipelines (|, |&, !, time), lists (;, &, &&, ||), subshells (...) and groups { ...; }.\n");
    return ok ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

static bool parse_exit_status(const char *text, int *status) {
    char *end;
    errno = 0;
    long long value = strtoll(text, &end, 10);
    if (end == text || errno == ERANGE) {
        return false;
    }
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end) {
        return false;
    }
    // в UNIX код возврата всегда 0..255 (например exit -1 -> 255)
    *status = (int)((unsigned long long)value % 256);
    return true;
}

static int builtin_exit(shell_state_t *shell, char *const argv[]) {
    int status = shell->last_status;
    if (argv[1] && !parse_exit_status(argv[1], &status)) {
        // при нечисловом аргументе (exit abc) все равно выходим с кодом 2, как в bash
        shell_cmd_error("exit", "%s: numeric argument required", argv[1]);
        shell->exit_requested = true;
        return SHELL_EXIT_SYNTAX_ERROR;
    }
    if (argv[1] && argv[2]) {
        shell_cmd_error("exit", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    if (shell->interactive && jobs_has_stopped() && !shell->exit_warned) {
        // первый exit при остановленных задачах только предупреждает; повторный сразу выйдет
        shell_cmd_error("exit", "there are stopped jobs");
        shell->exit_warned = true;
        return SHELL_EXIT_FAILURE;
    }
    shell->exit_requested = true;
    return status;
}

static int builtin_umask(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1] && argv[2]) {
        shell_cmd_error("umask", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    if (!argv[1]) {
        // в POSIX нет getumask(), поэтому ставим 0 и сразу возвращаем старую маску
        mode_t current = umask(0);
        umask(current);
        char buf[16];
        int n = snprintf(buf, sizeof(buf), "%04o\n", (unsigned int)current);
        if (n < 0 || !write_text("umask", buf)) {
            return SHELL_EXIT_FAILURE;
        }
        return SHELL_EXIT_SUCCESS;
    }
    const char *text = argv[1];
    if (!*text) {
        shell_cmd_error("umask", "octal number out of range");
        return SHELL_EXIT_FAILURE;
    }
    for (size_t i = 0; text[i]; ++i) {
        if (text[i] < '0' || text[i] > '7') {
            shell_cmd_error("umask", "%s: invalid octal mask", text);
            return SHELL_EXIT_FAILURE;
        }
    }
    char *end = nullptr;
    errno = 0;
    unsigned long value = strtoul(text, &end, 8);
    if (errno != 0 || !end || *end != '\0' || value > 0777UL) {
        shell_cmd_error("umask", "%s: octal number out of range", text);
        return SHELL_EXIT_FAILURE;
    }
    umask((mode_t)value);
    return SHELL_EXIT_SUCCESS;
}

static int builtin_jobs(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("jobs", "arguments and options are not supported");
        return SHELL_EXIT_FAILURE;
    }
    return jobs_print_list();
}

static int builtin_fg(shell_state_t *shell, char *const argv[]) {
    if (argv[1] && argv[2]) {
        shell_cmd_error("fg", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    bool stopped = false;
    int status = jobs_fg(argv[1], &stopped);
    if (stopped) {
        // если задание снова остановили Ctrl-Z, обрываем остаток цепочки (fg ; echo hi)
        shell->foreground_stopped = true;
    }
    return status;
}

static int builtin_bg(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1] && argv[2]) {
        shell_cmd_error("bg", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    return jobs_bg(argv[1]);
}

static int builtin_kill(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    int sig = SIGTERM;
    size_t idx = 1;
    if (argv[idx] && argv[idx][0] == '-' && argv[idx][1] != '\0') {
        if (!strcmp(argv[idx], "--")) {
            idx++;
        } else if (!strcmp(argv[idx], "-s")) {
            if (!argv[idx + 1]) {
                shell_cmd_error("kill", "-s requires a signal argument");
                return SHELL_EXIT_FAILURE;
            }
            sig = signal_parse(argv[idx + 1]);
            if (sig < 0) {
                shell_cmd_error("kill", "%s: invalid signal specification", argv[idx + 1]);
                return SHELL_EXIT_FAILURE;
            }
            idx += 2;
        } else {
            int parsed = signal_parse(argv[idx] + 1);
            if (parsed < 0 && argv[idx][1] == 's' && argv[idx][2] != '\0') {
                parsed = signal_parse(argv[idx] + 2);
            }
            if (parsed < 0) {
                shell_cmd_error("kill", "%s: invalid signal specification", argv[idx] + 1);
                return SHELL_EXIT_FAILURE;
            }
            sig = parsed;
            idx++;
        }
        if (argv[idx] && !strcmp(argv[idx], "--")) {
            idx++;
        }
    }
    if (!argv[idx]) {
        shell_cmd_error("kill", "usage: kill [-s signal | -signal] pid|%%job ...");
        return SHELL_EXIT_FAILURE;
    }
    // если указано несколько целей, проходим все до конца, но при ошибке хоть на одной вернем 1
    int status = SHELL_EXIT_SUCCESS;
    for (; argv[idx]; ++idx) {
        if (jobs_kill(sig, argv[idx]) != SHELL_EXIT_SUCCESS) {
            status = SHELL_EXIT_FAILURE;
        }
    }
    return status;
}

static int builtin_wait(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (!argv[1]) {
        return jobs_wait_all();
    }
    int status = SHELL_EXIT_SUCCESS;
    for (size_t i = 1; argv[i]; ++i) {
        status = jobs_wait_target(argv[i]);
        if (status == SHELL_EXIT_SIGNAL_BASE + SIGINT && jobs_is_enabled()) {
            // Ctrl-C в интерактиве прерывает ожидание остальных целей в списке
            break;
        }
    }
    return status;
}

static int builtin_disown(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1] && argv[2]) {
        shell_cmd_error("disown", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }
    return jobs_disown(argv[1]);
}

static bool parse_int64(const char *text, long long *out) {
    if (!text || !*text) {
        return false;
    }
    char *end = nullptr;
    errno = 0;
    long long val = strtoll(text, &end, 10);
    if (errno == ERANGE || !end || end == text) {
        return false;
    }
    while (isspace((unsigned char)*end)) {
        end++;
    }
    if (*end != '\0') {
        return false;
    }
    *out = val;
    return true;
}

static bool is_test_binary_op(const char *op) {
    return !strcmp(op, "=") ||
           !strcmp(op, "!=") ||
           !strcmp(op, "-eq") ||
           !strcmp(op, "-ne") ||
           !strcmp(op, "-lt") ||
           !strcmp(op, "-le") ||
           !strcmp(op, "-gt") ||
           !strcmp(op, "-ge");
}

static int eval_test(char *const argv[], size_t argc) {
    if (argc == 0) {
        return SHELL_EXIT_FAILURE;
    }
    if (argc == 1) {
        return argv[0][0] ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
    }
    // при 3 аргументах бинарный оператор важнее '!' , т.е. test ! = ! -> истина
    if (!strcmp(argv[0], "!") && !(argc == 3 && is_test_binary_op(argv[1]))) {
        int inner = eval_test(argv + 1, argc - 1);
        if (inner == SHELL_EXIT_SYNTAX_ERROR) {
            // ошибку синтаксиса (код 2) не инвертируем
            return SHELL_EXIT_SYNTAX_ERROR;
        }
        return inner == SHELL_EXIT_SUCCESS ? SHELL_EXIT_FAILURE : SHELL_EXIT_SUCCESS;
    }
    if (argc == 2) {
        const char *op = argv[0];
        const char *arg = argv[1];
        struct stat st;
        if (!strcmp(op, "-e")) {
            return stat(arg, &st) == 0 ? 0 : 1;
        }
        if (!strcmp(op, "-f")) {
            return (stat(arg, &st) == 0 && S_ISREG(st.st_mode)) ? 0 : 1;
        }
        if (!strcmp(op, "-d")) {
            return (stat(arg, &st) == 0 && S_ISDIR(st.st_mode)) ? 0 : 1;
        }
        if (!strcmp(op, "-r")) {
            return access(arg, R_OK) == 0 ? 0 : 1;
        }
        if (!strcmp(op, "-w")) {
            return access(arg, W_OK) == 0 ? 0 : 1;
        }
        if (!strcmp(op, "-x")) {
            return access(arg, X_OK) == 0 ? 0 : 1;
        }
        if (!strcmp(op, "-z")) {
            return arg[0] == '\0' ? 0 : 1;
        }
        if (!strcmp(op, "-n")) {
            return arg[0] != '\0' ? 0 : 1;
        }
        shell_cmd_error("test", "%s: unary operator expected", op);
        return SHELL_EXIT_SYNTAX_ERROR;
    }
    if (argc == 3) {
        const char *lhs = argv[0];
        const char *op = argv[1];
        const char *rhs = argv[2];
        if (!strcmp(op, "=")) {
            return strcmp(lhs, rhs) == 0 ? 0 : 1;
        }
        if (!strcmp(op, "!=")) {
            return strcmp(lhs, rhs) != 0 ? 0 : 1;
        }
        if (!strcmp(op, "-eq") || !strcmp(op, "-ne") || !strcmp(op, "-lt") ||
            !strcmp(op, "-le") || !strcmp(op, "-gt") || !strcmp(op, "-ge")) {
            long long a = 0;
            long long b = 0;
            if (!parse_int64(lhs, &a)) {
                shell_cmd_error("test", "%s: integer expression expected", lhs);
                return SHELL_EXIT_SYNTAX_ERROR;
            }
            if (!parse_int64(rhs, &b)) {
                shell_cmd_error("test", "%s: integer expression expected", rhs);
                return SHELL_EXIT_SYNTAX_ERROR;
            }
            if (!strcmp(op, "-eq")) {
                return a == b ? 0 : 1;
            }
            if (!strcmp(op, "-ne")) {
                return a != b ? 0 : 1;
            }
            if (!strcmp(op, "-lt")) {
                return a < b ? 0 : 1;
            }
            if (!strcmp(op, "-le")) {
                return a <= b ? 0 : 1;
            }
            if (!strcmp(op, "-gt")) {
                return a > b ? 0 : 1;
            }
            return a >= b ? 0 : 1;
        }
        shell_cmd_error("test", "%s: binary operator expected", op);
        return SHELL_EXIT_SYNTAX_ERROR;
    }
    shell_cmd_error("test", "too many arguments");
    return SHELL_EXIT_SYNTAX_ERROR;
}

static int builtin_test(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    size_t argc = 0;
    while (argv[argc + 1]) {
        argc++;
    }
    return eval_test(argv + 1, argc);
}

static int builtin_ulimit(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (!argv[1]) {
        shell_cmd_error("ulimit", "usage: ulimit (-n | -t | -v) [value]");
        return SHELL_EXIT_FAILURE;
    }
    if (argv[2] && argv[3]) {
        shell_cmd_error("ulimit", "too many arguments");
        return SHELL_EXIT_FAILURE;
    }

    int resource = 0;
    // для -v ядро работает в байтах, а ulimit принимает и выводит кибибайты
    bool kib_units = false;
    if (!strcmp(argv[1], "-n")) {
        resource = RLIMIT_NOFILE;
    } else if (!strcmp(argv[1], "-t")) {
        resource = RLIMIT_CPU;
    } else if (!strcmp(argv[1], "-v")) {
        resource = RLIMIT_AS;
        kib_units = true;
    } else {
        shell_cmd_error("ulimit", "%s: invalid option", argv[1]);
        return SHELL_EXIT_FAILURE;
    }

    struct rlimit lim;
    if (getrlimit(resource, &lim) < 0) {
        shell_cmd_error("ulimit", "%s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }

    if (!argv[2]) {
        if (lim.rlim_cur == RLIM_INFINITY) {
            return write_text("ulimit", "unlimited\n") ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
        }
        unsigned long long shown = kib_units ? (unsigned long long)(lim.rlim_cur / 1024) : (unsigned long long)lim.rlim_cur;
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "%llu\n", shown);
        if (n < 0 || !write_text("ulimit", buf)) {
            return SHELL_EXIT_FAILURE;
        }
        return SHELL_EXIT_SUCCESS;
    }

    rlim_t target = RLIM_INFINITY;
    if (strcmp(argv[2], "unlimited") != 0) {
        const char *text = argv[2];
        if (!*text || !isdigit((unsigned char)text[0])) {
            shell_cmd_error("ulimit", "%s: invalid limit value", text);
            return SHELL_EXIT_FAILURE;
        }
        char *end = nullptr;
        errno = 0;
        unsigned long long num = strtoull(text, &end, 10);
        if (errno == ERANGE || !end || *end != '\0') {
            shell_cmd_error("ulimit", "%s: invalid limit value", text);
            return SHELL_EXIT_FAILURE;
        }
        if (kib_units) {
            if (num > (unsigned long long)RLIM_INFINITY / 1024ULL) {
                shell_cmd_error("ulimit", "%s: limit value overflow", text);
                return SHELL_EXIT_FAILURE;
            }
            num *= 1024ULL;
        }
        target = (rlim_t)num;
    }

    // по ТЗ меняем сразу и мягкий, и жесткий лимит
    lim.rlim_cur = target;
    lim.rlim_max = target;
    if (setrlimit(resource, &lim) < 0) {
        shell_cmd_error("ulimit", "%s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    return SHELL_EXIT_SUCCESS;
}

static int builtin_history(shell_state_t *shell, char *const argv[]) {
    (void)shell;
    if (argv[1]) {
        shell_cmd_error("history", "arguments and options are not supported");
        return SHELL_EXIT_FAILURE;
    }
    return history_print();
}
