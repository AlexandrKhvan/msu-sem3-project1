#include "executor.h"
#include "builtins.h"
#include "common.h"
#include "fd.h"
#include "jobs.h"
#include "redirection.h"
#include "signals.h"
#include "util.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static vector_t command_paths(const char *name);
static void append_path(vector_t *paths, const char *directory, size_t length, const char *name);
static int wait_command(pid_t child);
static void redirect_devnull_stdin(void);
static int try_exec_command(char *const argv[], const vector_t *paths);
[[noreturn]] static void exec_command(char *const argv[], const vector_t *paths);
static int run_node(const ast_node_t *node, shell_state_t *shell);
static int run_exec(char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell);
static int run_simple(const ast_node_t *node, char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell);
static int run_subshell(const ast_node_t *node, shell_state_t *shell);
static int run_group(const ast_node_t *node, shell_state_t *shell);
static int run_background(const ast_node_t *child, shell_state_t *shell);
static void print_timing(const struct timespec *t0, const struct timespec *t1, const struct rusage *c0, const struct rusage *c1, const struct rusage *s0, const struct rusage *s1);
static int run_single_job(const ast_node_t *node, char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell, bool background);
static int run_pipeline(const ast_node_t *node, shell_state_t *shell, bool background);
[[noreturn]] static void run_pipeline_stage(const ast_node_t *node, shell_state_t *shell, int input, const int output[2], const int start[2], pid_t pgid, bool background, bool pipe_stderr);

int executor_run(const ast_node_t *node, shell_state_t *shell) {
    if (!node) {
        return shell->last_status;
    }
    shell->foreground_stopped = false;
    return run_node(node, shell);
}

int executor_run_argv(char *const argv[], shell_state_t *shell) {
    shell->foreground_stopped = false;
    return run_simple(nullptr, argv, nullptr, 0, shell);
}

static int run_node(const ast_node_t *node, shell_state_t *shell) {
    int status = SHELL_EXIT_FAILURE;
    switch (node->type) {
        case NODE_COMMAND:
            status = run_simple(node, node->as.command.argv, node->as.command.redirs,
                                node->as.command.redir_count, shell);
            break;
        case NODE_SUBSHELL:
            status = run_subshell(node, shell);
            break;
        case NODE_GROUP:
            status = run_group(node, shell);
            break;
        case NODE_PIPELINE:
            status = run_pipeline(node, shell, false);
            break;
        case NODE_BACKGROUND:
            status = run_background(node->as.background.child, shell);
            break;
        case NODE_SEQUENCE:
        case NODE_AND:
        case NODE_OR: {
            status = run_node(node->as.binary.left, shell);
            bool run_right = false;
            // если левую часть прервали Ctrl-C/Ctrl-Z или там был exit, правую не запускаем
            if (!shell->exit_requested && !shell->foreground_stopped) {
                if (node->type == NODE_SEQUENCE) {
                    run_right = true;
                } else if (node->type == NODE_AND && status == SHELL_EXIT_SUCCESS) {
                    run_right = true;
                } else if (node->type == NODE_OR && status != SHELL_EXIT_SUCCESS) {
                    run_right = true;
                }
            }
            if (run_right) {
                status = run_node(node->as.binary.right, shell);
            }
            break;
        }
    }
    shell->last_status = status;
    return status;
}

static int run_exec(char *const argv[], const redirection_t *redirs, size_t count, shell_state_t *shell) {
    shell->exit_warned = false;
    size_t cmd_idx = 1;
    if (argv[cmd_idx] && !strcmp(argv[cmd_idx], "--")) {
        cmd_idx++;
    }

    if (!argv[cmd_idx]) {
        // exec без команды (типа exec > file): меняем FD навсегда, назад не восстанавливаем
        if (!redirections_apply(redirs, count)) {
            if (!shell->interactive) {
                // в неинтерактивном скрипте ошибка редиректа на exec завершает шелл
                shell->exit_requested = true;
            }
            return SHELL_EXIT_FAILURE;
        }
        return SHELL_EXIT_SUCCESS;
    }

    // в интерактиве сохраняем FD на случай, если execv упадет (чтобы шелл выжил)
    saved_stdio_t saved;
    bool restore_on_fail = shell->interactive && count > 0;
    if (restore_on_fail && !redirections_save(redirs, count, &saved)) {
        return SHELL_EXIT_FAILURE;
    }
    if (!redirections_apply(redirs, count)) {
        if (restore_on_fail) {
            (void)redirections_restore(&saved);
        } else {
            shell->exit_requested = true;
        }
        return SHELL_EXIT_FAILURE;
    }

    vector_t paths = command_paths(argv[cmd_idx]);
    // сбрасываем сигналы до execv, иначе новая программа унаследует SIG_IGN на SIGTSTP/SIGQUIT
    if (shell->interactive) {
        signals_reset_child();
    }
    int status = try_exec_command(&argv[cmd_idx], &paths);
    vector_destroy(&paths, free_string_element);

    // сюда доходим только если execv не удался (126 или 127)
    if (shell->interactive) {
        signals_init_shell(true);
        if (restore_on_fail) {
            (void)redirections_restore(&saved);
        }
    } else {
        shell->exit_requested = true;
    }
    return status;
}

static int run_simple(const ast_node_t *node, char *const argv[],
                      const redirection_t *redirs, size_t count, shell_state_t *shell) {
    // exec проверяем раньше остальных builtin: ему нельзя откатывать FD после вызова
    if (!strcmp(argv[0], "exec")) {
        return run_exec(argv, redirs, count, shell);
    }
    builtin_fn builtin = builtin_find(argv[0]);
    if (builtin) {
        // любая команда кроме повторного exit сбрасывает предупреждение про stopped jobs
        if (strcmp(argv[0], "exit") != 0) {
            shell->exit_warned = false;
        }
        if (!count) {
            return builtin(shell, argv);
        }
        // для builtin в процессе шелла временно сохраняем 0/1/2 и возвращаем обратно после вызова
        saved_stdio_t saved;
        if (!redirections_save(redirs, count, &saved)) {
            return SHELL_EXIT_FAILURE;
        }
        int status = SHELL_EXIT_FAILURE;
        if (redirections_apply(redirs, count)) {
            status = builtin(shell, argv);
        }
        if (!redirections_restore(&saved)) {
            return SHELL_EXIT_FAILURE;
        }
        return status;
    }
    shell->exit_warned = false;
    if (jobs_is_enabled()) {
        return run_single_job(node, argv, redirs, count, shell, false);
    }
    // пути по PATH собираем до fork, чтобы в ребенке уже не аллоцировать память
    vector_t paths = command_paths(argv[0]);
    pid_t child = fork();
    if (child == 0) {
        signals_reset_child();
        if (!redirections_apply(redirs, count)) {
            // в ребенке всегда _exit, чтобы не сбросить второй раз буферы stdio родителя
            _exit(SHELL_EXIT_FAILURE);
        }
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
    shell->exit_warned = false;
    if (jobs_is_enabled()) {
        return run_single_job(node, nullptr, nullptr, 0, shell, false);
    }
    pid_t child = fork();
    if (child < 0) {
        shell_error("fork: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    if (child == 0) {
        signals_reset_child();
        // чистим таблицу заданий родителя: подоболочка не владеет его jobs и не интерактивна
        jobs_reset_after_fork();
        shell_state_t sub = *shell;
        sub.interactive = false;
        if (!redirections_apply(node->as.subshell.redirs, node->as.subshell.redir_count)) {
            _exit(SHELL_EXIT_FAILURE);
        }
        _exit(run_node(node->as.subshell.body, &sub));
    }
    return wait_command(child);
}

// группа { ...; } выполняется прямо в процессе шелла без fork (cd/umask сохраняются)
static int run_group(const ast_node_t *node, shell_state_t *shell) {
    size_t count = node->as.subshell.redir_count;
    if (!count) {
        return run_node(node->as.subshell.body, shell);
    }
    saved_stdio_t saved;
    if (!redirections_save(node->as.subshell.redirs, count, &saved)) {
        return SHELL_EXIT_FAILURE;
    }
    int status = SHELL_EXIT_FAILURE;
    if (redirections_apply(node->as.subshell.redirs, count)) {
        status = run_node(node->as.subshell.body, shell);
    }
    if (!redirections_restore(&saved)) {
        return SHELL_EXIT_FAILURE;
    }
    return status;
}

static int run_background(const ast_node_t *child, shell_state_t *shell) {
    shell->exit_warned = false;
    // чистый конвейер a | b & пускаем напрямую, чтобы все его стадии попали в одно задание с общим PGID
    if (child->type == NODE_PIPELINE &&
        child->as.pipeline.count >= 2 &&
        !child->as.pipeline.negated &&
        !child->as.pipeline.timed) {
        return run_pipeline(child, shell, true);
    }
    // все остальное (sleep 5 &, a && b &, time ... &) идет в одном фоновом процессе
    return run_single_job(child, nullptr, nullptr, 0, shell, true);
}

static int run_single_job(const ast_node_t *node, char *const argv[],
                          const redirection_t *redirs, size_t count,
                          shell_state_t *shell, bool background) {
    // барьер start[2]: ребенок ждет на read(start[0]), пока родитель не сделает setpgid, jobs_add и tcsetpgrp
    int start[2];
    if (!fd_pipe(start)) {
        shell_error("pipe: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }

    bool is_cmd = !node || node->type == NODE_COMMAND;
    char *const *cmd_argv = is_cmd ? (node ? node->as.command.argv : argv) : nullptr;
    const redirection_t *cmd_redirs = is_cmd ? (node ? node->as.command.redirs : redirs) : nullptr;
    size_t cmd_redir_count = is_cmd ? (node ? node->as.command.redir_count : count) : 0;
    bool is_exec = is_cmd && !strcmp(cmd_argv[0], "exec");
    builtin_fn builtin = (is_cmd && !is_exec) ? builtin_find(cmd_argv[0]) : nullptr;
    vector_t paths = vector_init(sizeof(char *));
    if (is_cmd && !is_exec && !builtin) {
        paths = command_paths(cmd_argv[0]);
    }

    pid_t child = fork();
    if (child == 0) {
        fd_close(start[1]);
        bool jc = jobs_is_enabled();
        if (jc) {
            // setpgid и tcsetpgrp делаем ДО сброса сигналов, пока SIGTTOU еще игнорируется
            (void)setpgid(0, 0);
            if (!background) {
                jobs_give_terminal(getpid());
            }
        }
        signals_reset_child();

        // ждем EOF от родителя (он закроет start[1] после регистрации задания в таблице)
        char byte;
        ssize_t ready;
        do {
            ready = read(start[0], &byte, 1);
        } while (ready < 0 && errno == EINTR);
        if (ready < 0) {
            shell_error("job start: %s", strerror(errno));
            _exit(SHELL_EXIT_FAILURE);
        }
        fd_close(start[0]);
        jobs_reset_after_fork();

        // в неинтерактивном фоне отключаем stdin в /dev/null, чтобы ребенок не крал ввод скрипта
        if (background && !jc) {
            redirect_devnull_stdin();
        }

        shell_state_t sub = *shell;
        sub.interactive = false;
        if (is_cmd) {
            if (is_exec) {
                _exit(run_exec(cmd_argv, cmd_redirs, cmd_redir_count, &sub));
            }
            if (!redirections_apply(cmd_redirs, cmd_redir_count)) {
                _exit(SHELL_EXIT_FAILURE);
            }
            if (builtin) {
                _exit(builtin(&sub, cmd_argv));
            }
            exec_command(cmd_argv, &paths);
        }
        if (node->type == NODE_SUBSHELL || node->type == NODE_GROUP) {
            if (!redirections_apply(node->as.subshell.redirs, node->as.subshell.redir_count)) {
                _exit(SHELL_EXIT_FAILURE);
            }
            _exit(run_node(node->as.subshell.body, &sub));
        }
        _exit(run_node(node, &sub));
    }

    int saved_errno = errno;
    vector_destroy(&paths, free_string_element);
    fd_close(start[0]);
    if (child < 0) {
        fd_close(start[1]);
        if (is_cmd) {
            shell_cmd_error(cmd_argv[0], "fork: %s", strerror(saved_errno));
        } else {
            shell_error("fork: %s", strerror(saved_errno));
        }
        return SHELL_EXIT_FAILURE;
    }

    if (jobs_is_enabled()) {
        // дублируем setpgid и в родителе, чтобы убрать гонку с планировщиком
        (void)setpgid(child, child);
    }
    char *cmd_str = node ? ast_to_string(node) : xstrdup(cmd_argv[0]);
    int job_id = jobs_add(child, &child, 1, cmd_str, background);
    if (!background && jobs_is_enabled()) {
        jobs_give_terminal(child);
    }
    // снимаем барьер: ребенок получает EOF и запускается
    fd_close(start[1]);

    if (background) {
        jobs_announce_background(job_id);
        return SHELL_EXIT_SUCCESS;
    }
    bool stopped = false;
    int status = jobs_wait_foreground(job_id, &stopped);
    if (stopped) {
        shell->foreground_stopped = true;
    }
    return status;
}

static int run_pipeline(const ast_node_t *node, shell_state_t *shell, bool background) {
    struct timespec t0 = {0};
    struct timespec t1 = {0};
    struct rusage c0 = {0};
    struct rusage c1 = {0};
    struct rusage s0 = {0};
    struct rusage s1 = {0};
    bool timed = node->as.pipeline.timed && !background;
    if (timed) {
        (void)clock_gettime(CLOCK_MONOTONIC, &t0);
        (void)getrusage(RUSAGE_CHILDREN, &c0);
        (void)getrusage(RUSAGE_SELF, &s0);
    }

    int status = SHELL_EXIT_FAILURE;
    if (node->as.pipeline.count == 1 && !background) {
        // одиночная команда с ! или time идет без лишнего fork, чтобы cd/umask/test работали в шелле
        status = run_node(node->as.pipeline.commands[0], shell);
    } else {
        shell->exit_warned = false;
        int start[2];
        if (!fd_pipe(start)) {
            shell_error("pipe: %s", strerror(errno));
            return SHELL_EXIT_FAILURE;
        }
        vector_t children = vector_init(sizeof(pid_t));
        vector_reserve(&children, node->as.pipeline.count);
        int input = -1;
        pid_t pgid = 0;

        // запускаем все стадии сразу до ожидания, иначе yes | head -n 1 повиснет на буфере канала
        for (size_t i = 0; i < node->as.pipeline.count; ++i) {
            int output[2] = {-1, -1};
            if (i + 1 < node->as.pipeline.count && !fd_pipe(output)) {
                shell_error("pipe: %s", strerror(errno));
                break;
            }
            bool merge_err = node->as.pipeline.pipe_stderr && node->as.pipeline.pipe_stderr[i];
            pid_t child = fork();
            if (child == 0) {
                run_pipeline_stage(node->as.pipeline.commands[i], shell,
                                   input, output, start, pgid, background, merge_err);
            }
            int error = errno;
            fd_close(input);
            // обязательно закрываем пишущий конец в родителе, иначе следующая стадия не получит EOF
            fd_close(output[1]);
            input = output[0];
            if (child < 0) {
                shell_error("fork: %s", strerror(error));
                break;
            }
            if (i == 0) {
                // первая стадия становится лидером группы всего конвейера
                pgid = child;
            }
            if (jobs_is_enabled()) {
                (void)setpgid(child, pgid);
            }
            vector_push(&children, &child);
        }

        fd_close(input);
        fd_close(start[0]);
        bool complete = children.count == node->as.pipeline.count;
        pid_t *pids = children.data;
        if (!complete) {
            // если pipe/fork упал посреди конвейера, добиваем уже созданных детей и собираем их (без зомби)
            for (size_t i = 0; i < children.count; ++i) {
                if (kill(pids[i], SIGKILL) < 0 && errno != ESRCH) {
                    shell_error("kill: %s", strerror(errno));
                }
            }
            fd_close(start[1]);
            for (size_t i = 0; i < children.count; ++i) {
                (void)wait_command(pids[i]);
            }
            vector_destroy(&children, nullptr);
            return SHELL_EXIT_FAILURE;
        }

        if (jobs_is_enabled() || background) {
            int job_id = jobs_add(pgid, pids, children.count, ast_to_string(node), background);
            if (!background && jobs_is_enabled()) {
                jobs_give_terminal(pgid);
            }
            fd_close(start[1]);
            vector_destroy(&children, nullptr);
            if (background) {
                jobs_announce_background(job_id);
                return SHELL_EXIT_SUCCESS;
            }
            bool stopped = false;
            status = jobs_wait_foreground(job_id, &stopped);
            if (stopped) {
                shell->foreground_stopped = true;
            }
        } else {
            fd_close(start[1]);
            // ждем все стадии, а в status остается код самой последней
            for (size_t i = 0; i < children.count; ++i) {
                status = wait_command(pids[i]);
            }
            vector_destroy(&children, nullptr);
        }
    }

    if (timed) {
        (void)clock_gettime(CLOCK_MONOTONIC, &t1);
        (void)getrusage(RUSAGE_CHILDREN, &c1);
        (void)getrusage(RUSAGE_SELF, &s1);
        print_timing(&t0, &t1, &c0, &c1, &s0, &s1);
    }
    if (node->as.pipeline.negated) {
        status = status == SHELL_EXIT_SUCCESS ? SHELL_EXIT_FAILURE : SHELL_EXIT_SUCCESS;
    }
    return status;
}

static long long timeval_diff_us(struct timeval start, struct timeval end) {
    return (long long)(end.tv_sec - start.tv_sec) * 1000000LL +
           (long long)(end.tv_usec - start.tv_usec);
}

static void print_timing(const struct timespec *t0, const struct timespec *t1,
                         const struct rusage *c0, const struct rusage *c1,
                         const struct rusage *s0, const struct rusage *s1) {
    long long real_ms = (long long)(t1->tv_sec - t0->tv_sec) * 1000LL +
                        (long long)(t1->tv_nsec - t0->tv_nsec) / 1000000LL;
    long long user_us = timeval_diff_us(c0->ru_utime, c1->ru_utime) +
                        timeval_diff_us(s0->ru_utime, s1->ru_utime);
    long long sys_us = timeval_diff_us(c0->ru_stime, c1->ru_stime) +
                       timeval_diff_us(s0->ru_stime, s1->ru_stime);
    if (real_ms < 0) {
        real_ms = 0;
    }
    if (user_us < 0) {
        user_us = 0;
    }
    if (sys_us < 0) {
        sys_us = 0;
    }
    long long user_ms = user_us / 1000LL;
    long long sys_ms = sys_us / 1000LL;
    fprintf(stderr, "\nreal\t%lldm%lld.%03llds\nuser\t%lldm%lld.%03llds\nsys\t%lldm%lld.%03llds\n",
            real_ms / 60000LL, (real_ms / 1000LL) % 60LL, real_ms % 1000LL,
            user_ms / 60000LL, (user_ms / 1000LL) % 60LL, user_ms % 1000LL,
            sys_ms / 60000LL, (sys_ms / 1000LL) % 60LL, sys_ms % 1000LL);
}

[[noreturn]] static void run_pipeline_stage(const ast_node_t *node, shell_state_t *shell,
                                            int input, const int output[2], const int start[2],
                                            pid_t pgid, bool background, bool pipe_stderr) {
    fd_close(start[1]);
    fd_close(output[0]);
    bool jc = jobs_is_enabled();
    if (jc) {
        pid_t target_pgid = pgid ? pgid : getpid();
        (void)setpgid(0, pgid ? pgid : 0);
        if (!background) {
            jobs_give_terminal(target_pgid);
        }
    }
    signals_reset_child();

    if ((input >= 0 && fd_replace(input, STDIN_FILENO) < 0) ||
        (output[1] >= 0 && fd_replace(output[1], STDOUT_FILENO) < 0)) {
        shell_error("dup2: %s", strerror(errno));
        _exit(SHELL_EXIT_FAILURE);
    }
    fd_close(input);
    fd_close(output[1]);

    char byte;
    ssize_t ready;
    do {
        ready = read(start[0], &byte, 1);
    } while (ready < 0 && errno == EINTR);
    if (ready < 0) {
        shell_error("pipeline start: %s", strerror(errno));
        _exit(SHELL_EXIT_FAILURE);
    }
    fd_close(start[0]);
    jobs_reset_after_fork();

    if (background && !jc && input < 0) {
        redirect_devnull_stdin();
    }

    shell_state_t sub = *shell;
    sub.interactive = false;
    // свои редиректы идут после труб (перебивают трубу), а dup2(1, 2) для |& строго после редиректов
    if (node->type == NODE_SUBSHELL || node->type == NODE_GROUP) {
        if (!redirections_apply(node->as.subshell.redirs, node->as.subshell.redir_count)) {
            _exit(SHELL_EXIT_FAILURE);
        }
        if (pipe_stderr && fd_replace(STDOUT_FILENO, STDERR_FILENO) < 0) {
            shell_error("dup2: %s", strerror(errno));
            _exit(SHELL_EXIT_FAILURE);
        }
        _exit(run_node(node->as.subshell.body, &sub));
    }

    if (!redirections_apply(node->as.command.redirs, node->as.command.redir_count)) {
        _exit(SHELL_EXIT_FAILURE);
    }
    if (pipe_stderr && fd_replace(STDOUT_FILENO, STDERR_FILENO) < 0) {
        shell_error("dup2: %s", strerror(errno));
        _exit(SHELL_EXIT_FAILURE);
    }
    char **argv = node->as.command.argv;
    if (!strcmp(argv[0], "exec")) {
        _exit(run_exec(argv, nullptr, 0, &sub));
    }
    builtin_fn builtin = builtin_find(argv[0]);
    if (builtin) {
        // встроенные команды внутри конвейера работают в этом дочернем процессе
        _exit(builtin(&sub, argv));
    }
    vector_t paths = command_paths(argv[0]);
    exec_command(argv, &paths);
}

static void redirect_devnull_stdin(void) {
    int fd;
    do {
        fd = open("/dev/null", O_RDONLY);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return;
    }
    if (fd != STDIN_FILENO) {
        (void)fd_replace(fd, STDIN_FILENO);
        fd_close(fd);
    }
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
    // если имя пустое или содержит '/', по PATH не ищем
    if (!*name || strchr(name, '/')) {
        append_path(&paths, "", 0, name);
        return paths;
    }
    const char *path = getenv("PATH");
    vector_t fallback = vector_init(sizeof(char));
    if (!path) {
        // если PATH вообще не задан, берем системный путь по умолчанию через confstr
        size_t length = confstr(_CS_PATH, nullptr, 0);
        xcheck(length > 0, "cannot obtain the default executable search path");
        vector_reserve(&fallback, length);
        size_t actual = confstr(_CS_PATH, fallback.data, fallback.capacity);
        xcheck(actual > 0 && actual <= fallback.capacity, "cannot obtain the default executable search path");
        path = fallback.data;
    }
    do {
        const char *colon = strchr(path, ':');
        // пустой сегмент в PATH (например ":/bin") означает текущую папку
        size_t dir_len = colon ? (size_t)(colon - path) : strlen(path);
        append_path(&paths, path, dir_len, name);
        if (!colon) {
            break;
        }
        path = colon + 1;
    } while (true);
    vector_destroy(&fallback, nullptr);
    return paths;
}

static int try_exec_command(char *const argv[], const vector_t *paths) {
    int error = ENOENT;
    int status = SHELL_EXIT_NOT_FOUND;
    char **candidates = paths->data;
    for (size_t i = 0; i < paths->count; ++i) {
        int result;
        do {
            result = execv(candidates[i], argv);
        } while (result < 0 && errno == EINTR);
        int reason = errno;
        if (reason == ENOENT || reason == ENOTDIR) {
            // если execv дал ENOENT, но сам файл есть (битый #!-интерпретатор), это код 126, а не 127
            struct stat info;
            do {
                result = stat(candidates[i], &info);
            } while (result < 0 && errno == EINTR);
            if (result == 0 && status == SHELL_EXIT_NOT_FOUND) {
                error = reason;
                status = SHELL_EXIT_CANNOT_EXEC;
            }
            continue;
        }
        error = reason;
        status = SHELL_EXIT_CANNOT_EXEC;
        if (reason != EACCES) {
            // при EACCES идем дальше по PATH (вдруг в следующей папке файл исполняемый)
            break;
        }
    }
    shell_cmd_error(argv[0], "%s", strerror(error));
    return status;
}

[[noreturn]] static void exec_command(char *const argv[], const vector_t *paths) {
    _exit(try_exec_command(argv, paths));
}

static int wait_command(pid_t child) {
    int status;
    pid_t result;
    do {
        result = waitpid(child, &status, 0);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        shell_error("waitpid: %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return SHELL_EXIT_SIGNAL_BASE + WTERMSIG(status);
    }
    return SHELL_EXIT_FAILURE;
}
