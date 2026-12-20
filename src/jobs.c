#include "jobs.h"
#include "common.h"
#include "fd.h"
#include "signals.h"
#include "util.h"
#include <ctype.h>
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define JOB_RUNNING 0
#define JOB_STOPPED 1
#define JOB_DONE 2

typedef struct {
    pid_t pid;
    bool completed;
    bool stopped;
    int status;
} job_process_t;

typedef struct {
    int id;
    pid_t pgid;
    job_process_t *procs;
    size_t proc_count;
    char *command;
    int state;
    bool notified;
    bool background;
    bool has_tmodes;
    struct termios tmodes;
    uint64_t order;
} job_t;

static vector_t job_table;
static bool table_ready = false;
static bool job_control = false;
static bool has_terminal = false;
static int terminal_fd = -1;
static pid_t shell_pgid = 0;
static struct termios shell_tmodes;
static uint64_t next_order = 1;

static void ensure_table(void);
static void free_job_element(void *element);
static job_t *find_job_by_id(int job_id, size_t *out_index);
static job_t *find_job_by_pid(pid_t pid, size_t *out_job_idx, size_t *out_proc_idx);
static void remove_job_at(size_t index);
static void update_job_state(job_t *job);
static void mark_process_status(pid_t pid, int status);
static int process_exit_status(int raw_status);
static int job_exit_status(const job_t *job);
static void compute_markers(int *current_id, int *previous_id);
static char job_marker(int job_id, int current_id, int previous_id);
static void format_state_label(const job_t *job, char *buf, size_t size);
static bool wait_one_event(const char *cmd, int *out_error);
static bool format_job_line(const job_t *job, char marker, vector_t *out);
static int resolve_job_spec(const char *cmd, const char *spec, bool allow_empty);
static int parse_positive_int(const char *text, int *out);

void jobs_init(bool interactive) {
    if (table_ready) {
        vector_destroy(&job_table, free_job_element);
    }
    job_table = vector_init(sizeof(job_t));
    table_ready = true;
    job_control = interactive;
    has_terminal = false;
    terminal_fd = -1;
    next_order = 1;

    if (interactive) {
        terminal_fd = STDIN_FILENO;
        pid_t fg;
        // если сам mysh запустили в фоне (./mysh &), останавливаем себя через SIGTTIN, пока не вернут в fg
        while ((fg = tcgetpgrp(terminal_fd)) > 0 && fg != getpgrp()) {
            (void)kill(-getpgrp(), SIGTTIN);
        }
        // сигналы ставим ДО tcsetpgrp, чтобы SIGTTOU уже игнорировался
        signals_init_shell(true);
        pid_t self = getpid();
        if (getpgrp() != self) {
            // EPERM/EACCES бывают если процесс уже лидер сессии, это нормально
            if (setpgid(self, self) < 0 && errno != EPERM && errno != EACCES) {
                shell_error("setpgid: %s", strerror(errno));
            }
        }
        shell_pgid = getpgrp();
        int res;
        do {
            res = tcsetpgrp(terminal_fd, shell_pgid);
        } while (res < 0 && errno == EINTR);
        if (res == 0) {
            has_terminal = true;
            // запоминаем эталонные настройки терминала шелла для возврата после программ
            (void)tcgetattr(terminal_fd, &shell_tmodes);
        }
    } else {
        signals_init_shell(false);
        shell_pgid = getpgrp();
    }
}

void jobs_cleanup(void) {
    if (table_ready) {
        jobs_reap();
        vector_destroy(&job_table, free_job_element);
        table_ready = false;
    }
    job_control = false;
    has_terminal = false;
    terminal_fd = -1;
    next_order = 1;
}

// в ребенке освобождаем копию таблицы родителя БЕЗ jobs_reap и выключаем job control
void jobs_reset_after_fork(void) {
    if (table_ready) {
        vector_destroy(&job_table, free_job_element);
        table_ready = false;
    }
    job_control = false;
    has_terminal = false;
    terminal_fd = -1;
    next_order = 1;
}

bool jobs_is_enabled(void) {
    return job_control;
}

bool jobs_has_terminal(void) {
    return has_terminal;
}

pid_t jobs_shell_pgid(void) {
    return shell_pgid;
}

void jobs_give_terminal(pid_t pgid) {
    if (!has_terminal || pgid <= 0) {
        return;
    }
    int res;
    do {
        res = tcsetpgrp(terminal_fd, pgid);
    } while (res < 0 && errno == EINTR);
}

void jobs_take_terminal(void) {
    if (!has_terminal || shell_pgid <= 0) {
        return;
    }
    int res;
    do {
        res = tcsetpgrp(terminal_fd, shell_pgid);
    } while (res < 0 && errno == EINTR);
    do {
        res = tcsetattr(terminal_fd, TCSADRAIN, &shell_tmodes);
    } while (res < 0 && errno == EINTR);
}

int jobs_add(pid_t pgid, const pid_t *pids, size_t count, char *command, bool background) {
    ensure_table();
    // берем минимальный свободный номер >= 1 (как в bash)
    int id = 1;
    while (find_job_by_id(id, nullptr) != nullptr) {
        id++;
    }

    job_process_t *procs = xmalloc(count, sizeof(job_process_t));
    for (size_t i = 0; i < count; ++i) {
        procs[i] = (job_process_t){ .pid = pids[i] };
    }
    job_t job = {
        .id = id,
        .pgid = pgid,
        .procs = procs,
        .proc_count = count,
        .command = command ? command : xstrdup(""),
        .state = JOB_RUNNING,
        .notified = false,
        .background = background,
        .has_tmodes = false,
        .order = background ? next_order++ : 0
    };

    vector_push(&job_table, &job);
    // держим таблицу отсортированной по возрастанию id
    job_t *items = job_table.data;
    size_t pos = job_table.count - 1;
    while (pos > 0 && items[pos - 1].id > items[pos].id) {
        job_t tmp = items[pos - 1];
        items[pos - 1] = items[pos];
        items[pos] = tmp;
        pos--;
    }
    return id;
}

void jobs_announce_background(int job_id) {
    if (!job_control) {
        return;
    }
    job_t *job = find_job_by_id(job_id, nullptr);
    if (!job || !job->proc_count) {
        return;
    }
    // по POSIX для конвейера выводим PID его последнего процесса
    pid_t display_pid = job->procs[job->proc_count - 1].pid;
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "[%d] %ld\n", job->id, (long)display_pid);
    if (n > 0) {
        (void)fd_write_all(STDERR_FILENO, buf, (size_t)n);
    }
}

int jobs_wait_foreground(int job_id, bool *out_stopped) {
    if (out_stopped) {
        *out_stopped = false;
    }
    while (true) {
        job_t *job = find_job_by_id(job_id, nullptr);
        if (!job || job->state != JOB_RUNNING) {
            break;
        }

        int status = 0;
        pid_t target = (job_control && job->pgid > 0) ? -job->pgid : -1;
        pid_t pid;
        do {
            // ждем строго группу этого foreground-задания (-pgid) с WUNTRACED
            pid = waitpid(target, &status, WUNTRACED);
        } while (pid < 0 && errno == EINTR);
        if (pid < 0) {
            if (errno != ECHILD) {
                shell_error("waitpid: %s", strerror(errno));
            }
            break;
        }
        mark_process_status(pid, status);
    }

    size_t idx = 0;
    job_t *job = find_job_by_id(job_id, &idx);
    if (job && job->state == JOB_STOPPED) {
        if (has_terminal) {
            // сохраняем настройки TTY задания ДО того, как вернем терминал шеллу
            job->has_tmodes = tcgetattr(terminal_fd, &job->tmodes) == 0;
        }
        jobs_take_terminal();
        signals_clear_sigint();
        // печатаем статус сами прямо сейчас, чтобы jobs_notify не продублировал его
        job->notified = true;
        if (out_stopped) {
            *out_stopped = true;
        }
        if (job_control) {
            int cur_id = 0;
            int prev_id = 0;
            compute_markers(&cur_id, &prev_id);
            vector_t line = vector_init(sizeof(char));
            string_append(&line, "\n", 1);
            format_job_line(job, job_marker(job->id, cur_id, prev_id), &line);
            (void)fd_write_all(STDERR_FILENO, line.data, line.count - 1);
            vector_destroy(&line, nullptr);
        }
        return job_exit_status(job);
    }

    jobs_take_terminal();
    signals_clear_sigint();
    if (!job) {
        return SHELL_EXIT_FAILURE;
    }

    int exit_code = job_exit_status(job);
    if (job_control && job->proc_count > 0) {
        int last_raw = job->procs[job->proc_count - 1].status;
        if (WIFSIGNALED(last_raw) && WTERMSIG(last_raw) == SIGINT) {
            (void)fd_write_all(STDERR_FILENO, "\n", 1);
            if (out_stopped) {
                // при Ctrl-C тоже обрываем остаток цепочки ; / && / ||
                *out_stopped = true;
            }
        }
    }
    remove_job_at(idx);
    return exit_code;
}

void jobs_reap(void) {
    (void)signals_consume_sigchld();
    if (!table_ready) {
        return;
    }
    while (true) {
        int status = 0;
        pid_t pid;
        do {
            // WNOHANG не блокирует; WUNTRACED и WCONTINUED ловят внешние kill -STOP / kill -CONT
            pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED);
        } while (pid < 0 && errno == EINTR);
        if (pid <= 0) {
            break;
        }
        mark_process_status(pid, status);
    }
}

void jobs_notify(void) {
    jobs_reap();
    if (!table_ready || !job_table.count) {
        return;
    }

    int cur_id = 0;
    int prev_id = 0;
    compute_markers(&cur_id, &prev_id);

    size_t i = 0;
    while (i < job_table.count) {
        job_t *items = job_table.data;
        job_t *job = &items[i];
        if (!job->notified && (job->state == JOB_DONE || job->state == JOB_STOPPED)) {
            if (job_control) {
                vector_t line = vector_init(sizeof(char));
                string_append(&line, "", 0);
                format_job_line(job, job_marker(job->id, cur_id, prev_id), &line);
                (void)fd_write_all(STDERR_FILENO, line.data, line.count - 1);
                vector_destroy(&line, nullptr);
            }
            job->notified = true;
        }
        if (job->state == JOB_DONE && job->notified) {
            // без i++, потому что remove_job_at сдвигает следующий элемент на индекс i
            remove_job_at(i);
            continue;
        }
        i++;
    }
}

bool jobs_has_stopped(void) {
    jobs_reap();
    if (!table_ready) {
        return false;
    }
    job_t *items = job_table.data;
    for (size_t i = 0; i < job_table.count; ++i) {
        if (items[i].state == JOB_STOPPED) {
            return true;
        }
    }
    return false;
}

void jobs_hup_all(void) {
    if (!table_ready) {
        return;
    }
    jobs_reap();
    job_t *items = job_table.data;
    for (size_t i = 0; i < job_table.count; ++i) {
        if (items[i].state == JOB_DONE) {
            continue;
        }
        bool was_stopped = items[i].state == JOB_STOPPED;
        if (job_control && items[i].pgid > 0) {
            (void)kill(-items[i].pgid, SIGHUP);
            if (was_stopped) {
                // SIGHUP шлем до SIGCONT: спящий процесс обработает его сразу после пробуждения
                (void)kill(-items[i].pgid, SIGCONT);
            }
        } else {
            // без job_control процессы в группе шелла, поэтому бьем поштучно по PID, а не -pgid
            for (size_t j = 0; j < items[i].proc_count; ++j) {
                if (!items[i].procs[j].completed) {
                    (void)kill(items[i].procs[j].pid, SIGHUP);
                    if (was_stopped) {
                        (void)kill(items[i].procs[j].pid, SIGCONT);
                    }
                }
            }
        }
    }
}

int jobs_disown(const char *spec) {
    jobs_reap();
    int job_id = resolve_job_spec("disown", spec, true);
    if (job_id < 0) {
        return SHELL_EXIT_FAILURE;
    }
    size_t idx = 0;
    if (!find_job_by_id(job_id, &idx)) {
        return SHELL_EXIT_FAILURE;
    }
    remove_job_at(idx);
    return SHELL_EXIT_SUCCESS;
}

int jobs_print_list(void) {
    jobs_reap();
    if (!table_ready || !job_table.count) {
        return SHELL_EXIT_SUCCESS;
    }

    int cur_id = 0;
    int prev_id = 0;
    compute_markers(&cur_id, &prev_id);

    vector_t out = vector_init(sizeof(char));
    string_append(&out, "", 0);

    size_t i = 0;
    while (i < job_table.count) {
        job_t *items = job_table.data;
        job_t *job = &items[i];
        format_job_line(job, job_marker(job->id, cur_id, prev_id), &out);
        if (job->state == JOB_DONE) {
            remove_job_at(i);
            continue;
        }
        // фиксим дублирование: пользователь уже увидел статус в jobs, jobs_notify не должен повторять строку
        job->notified = true;
        i++;
    }

    bool ok = true;
    if (out.count > 1) {
        ok = fd_write_all(STDOUT_FILENO, out.data, out.count - 1);
        if (!ok) {
            shell_cmd_error("jobs", "%s", strerror(errno));
        }
    }
    vector_destroy(&out, nullptr);
    return ok ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

int jobs_fg(const char *spec, bool *out_stopped) {
    if (out_stopped) {
        *out_stopped = false;
    }
    if (!job_control) {
        shell_cmd_error("fg", "no job control");
        return SHELL_EXIT_FAILURE;
    }
    jobs_reap();
    int job_id = resolve_job_spec("fg", spec, true);
    if (job_id < 0) {
        return SHELL_EXIT_FAILURE;
    }

    size_t idx = 0;
    job_t *job = find_job_by_id(job_id, &idx);
    if (!job) {
        return SHELL_EXIT_FAILURE;
    }
    if (job->state == JOB_DONE) {
        shell_cmd_error("fg", "job has terminated");
        remove_job_at(idx);
        return SHELL_EXIT_FAILURE;
    }

    vector_t line = vector_init(sizeof(char));
    string_append(&line, job->command, strlen(job->command));
    string_append(&line, "\n", 1);
    bool wrote = fd_write_all(STDOUT_FILENO, line.data, line.count - 1);
    vector_destroy(&line, nullptr);
    if (!wrote) {
        shell_cmd_error("fg", "%s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }

    for (size_t i = 0; i < job->proc_count; ++i) {
        if (!job->procs[i].completed) {
            job->procs[i].stopped = false;
        }
    }
    job->state = JOB_RUNNING;
    job->background = false;
    job->notified = false;

    // сначала отдаем терминал и возвращаем termios задания, и только потом шлем SIGCONT (иначе словит SIGTTIN)
    jobs_give_terminal(job->pgid);
    if (has_terminal && job->has_tmodes) {
        int res;
        do {
            res = tcsetattr(terminal_fd, TCSADRAIN, &job->tmodes);
        } while (res < 0 && errno == EINTR);
    }
    if (kill(-job->pgid, SIGCONT) < 0 && errno != ESRCH) {
        int err = errno;
        jobs_take_terminal();
        shell_cmd_error("fg", "kill(SIGCONT): %s", strerror(err));
        return SHELL_EXIT_FAILURE;
    }
    return jobs_wait_foreground(job_id, out_stopped);
}

int jobs_bg(const char *spec) {
    if (!job_control) {
        shell_cmd_error("bg", "no job control");
        return SHELL_EXIT_FAILURE;
    }
    jobs_reap();
    int job_id = resolve_job_spec("bg", spec, true);
    if (job_id < 0) {
        return SHELL_EXIT_FAILURE;
    }

    size_t idx = 0;
    job_t *job = find_job_by_id(job_id, &idx);
    if (!job) {
        return SHELL_EXIT_FAILURE;
    }
    if (job->state == JOB_DONE) {
        shell_cmd_error("bg", "job has terminated");
        remove_job_at(idx);
        return SHELL_EXIT_FAILURE;
    }
    if (job->state == JOB_RUNNING) {
        shell_cmd_error("bg", "job %d already in background", job->id);
        return SHELL_EXIT_SUCCESS;
    }

    for (size_t i = 0; i < job->proc_count; ++i) {
        if (!job->procs[i].completed) {
            job->procs[i].stopped = false;
        }
    }
    job->state = JOB_RUNNING;
    job->background = true;
    job->notified = false;
    job->order = next_order++;

    int cur_id = 0;
    int prev_id = 0;
    compute_markers(&cur_id, &prev_id);
    char marker = job_marker(job->id, cur_id, prev_id);
    vector_t line = vector_init(sizeof(char));
    char prefix[32];
    int n = snprintf(prefix, sizeof(prefix), "[%d]%c ", job->id, marker);
    if (n > 0) {
        string_append(&line, prefix, (size_t)n);
    }
    string_append(&line, job->command, strlen(job->command));
    string_append(&line, " &\n", 3);
    bool wrote = fd_write_all(STDOUT_FILENO, line.data, line.count - 1);
    vector_destroy(&line, nullptr);
    if (!wrote) {
        shell_cmd_error("bg", "%s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }

    if (kill(-job->pgid, SIGCONT) < 0) {
        shell_cmd_error("bg", "kill(SIGCONT): %s", strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    return SHELL_EXIT_SUCCESS;
}

int jobs_kill(int sig, const char *target) {
    jobs_reap();
    if (!target || !*target) {
        shell_cmd_error("kill", "invalid target");
        return SHELL_EXIT_FAILURE;
    }
    if (target[0] == '%') {
        int job_id = resolve_job_spec("kill", target, false);
        if (job_id < 0) {
            return SHELL_EXIT_FAILURE;
        }
        job_t *job = find_job_by_id(job_id, nullptr);
        if (!job || job->state == JOB_DONE) {
            shell_cmd_error("kill", "%s: job has terminated", target);
            return SHELL_EXIT_FAILURE;
        }
        if (job_control && job->pgid > 0) {
            if (kill(-job->pgid, sig) < 0) {
                shell_cmd_error("kill", "(%ld): %s", (long)job->pgid, strerror(errno));
                return SHELL_EXIT_FAILURE;
            }
        } else {
            bool any_sent = false;
            for (size_t i = 0; i < job->proc_count; ++i) {
                if (job->procs[i].completed) {
                    continue;
                }
                if (kill(job->procs[i].pid, sig) < 0 && errno != ESRCH) {
                    shell_cmd_error("kill", "(%ld): %s", (long)job->procs[i].pid, strerror(errno));
                    return SHELL_EXIT_FAILURE;
                }
                any_sent = true;
            }
            if (!any_sent) {
                shell_cmd_error("kill", "%s: job has terminated", target);
                return SHELL_EXIT_FAILURE;
            }
        }
        // если разбудили остановленное задание через kill -CONT %1, сразу отмечаем Running
        if (sig == SIGCONT && job->state == JOB_STOPPED) {
            for (size_t i = 0; i < job->proc_count; ++i) {
                if (!job->procs[i].completed) {
                    job->procs[i].stopped = false;
                }
            }
            job->state = JOB_RUNNING;
        }
        return SHELL_EXIT_SUCCESS;
    }

    char *end = nullptr;
    errno = 0;
    long val = strtol(target, &end, 10);
    if (errno != 0 || !end || end == target || *end != '\0' || val < INT_MIN || val > INT_MAX) {
        shell_cmd_error("kill", "%s: arguments must be process or job IDs", target);
        return SHELL_EXIT_FAILURE;
    }
    if (kill((pid_t)val, sig) < 0) {
        shell_cmd_error("kill", "(%ld): %s", val, strerror(errno));
        return SHELL_EXIT_FAILURE;
    }
    return SHELL_EXIT_SUCCESS;
}

int jobs_wait_all(void) {
    jobs_reap();
    if (!table_ready) {
        return SHELL_EXIT_SUCCESS;
    }
    while (true) {
        bool any_running = false;
        job_t *items = job_table.data;
        for (size_t i = 0; i < job_table.count; ++i) {
            // остановленные задания (JOB_STOPPED) не ждем, иначе wait зависнет навсегда
            if (items[i].state == JOB_RUNNING) {
                any_running = true;
                break;
            }
        }
        if (!any_running) {
            break;
        }

        int wait_err = -1;
        if (!wait_one_event("wait", &wait_err)) {
            if (wait_err >= 0) {
                return wait_err;
            }
            break;
        }
    }

    size_t i = 0;
    while (i < job_table.count) {
        job_t *items = job_table.data;
        if (items[i].state == JOB_DONE) {
            remove_job_at(i);
            continue;
        }
        i++;
    }
    return SHELL_EXIT_SUCCESS;
}

int jobs_wait_target(const char *target) {
    jobs_reap();
    if (!target || !*target) {
        shell_cmd_error("wait", "invalid target");
        return SHELL_EXIT_FAILURE;
    }

    if (target[0] == '%') {
        int job_id = resolve_job_spec("wait", target, false);
        if (job_id == -2) {
            // плохой формат вроде %foo -> код 1
            return SHELL_EXIT_FAILURE;
        }
        if (job_id < 0) {
            // такого задания нет -> по POSIX код 127
            return SHELL_EXIT_NOT_FOUND;
        }

        while (true) {
            job_t *job = find_job_by_id(job_id, nullptr);
            if (!job || job->state != JOB_RUNNING) {
                break;
            }
            int wait_err = -1;
            if (!wait_one_event("wait", &wait_err)) {
                if (wait_err >= 0) {
                    return wait_err;
                }
                break;
            }
        }

        size_t idx = 0;
        job_t *job = find_job_by_id(job_id, &idx);
        if (!job) {
            return SHELL_EXIT_NOT_FOUND;
        }
        int code = job_exit_status(job);
        if (job->state == JOB_DONE) {
            remove_job_at(idx);
        }
        return code;
    }

    int pid_num = 0;
    if (!parse_positive_int(target, &pid_num)) {
        shell_cmd_error("wait", "'%s': not a pid or valid job spec", target);
        return SHELL_EXIT_FAILURE;
    }
    pid_t target_pid = (pid_t)pid_num;
    size_t jidx = 0;
    size_t pidx = 0;
    if (!find_job_by_pid(target_pid, &jidx, &pidx)) {
        shell_cmd_error("wait", "pid %ld is not a child of this shell", (long)target_pid);
        return SHELL_EXIT_NOT_FOUND;
    }

    while (true) {
        job_t *job = find_job_by_pid(target_pid, &jidx, &pidx);
        if (!job) {
            return SHELL_EXIT_NOT_FOUND;
        }
        if (job->procs[pidx].completed || job->procs[pidx].stopped) {
            break;
        }
        int wait_err = -1;
        if (!wait_one_event("wait", &wait_err)) {
            if (wait_err >= 0) {
                return wait_err;
            }
            break;
        }
    }

    job_t *job = find_job_by_pid(target_pid, &jidx, &pidx);
    if (!job) {
        return SHELL_EXIT_NOT_FOUND;
    }
    int code = process_exit_status(job->procs[pidx].status);
    if (job->state == JOB_DONE) {
        remove_job_at(jidx);
    }
    return code;
}

static void ensure_table(void) {
    if (!table_ready) {
        job_table = vector_init(sizeof(job_t));
        table_ready = true;
    }
}

static void free_job_element(void *element) {
    job_t *job = element;
    free(job->procs);
    free(job->command);
    job->procs = nullptr;
    job->command = nullptr;
}

static job_t *find_job_by_id(int job_id, size_t *out_index) {
    if (!table_ready) {
        return nullptr;
    }
    job_t *items = job_table.data;
    for (size_t i = 0; i < job_table.count; ++i) {
        if (items[i].id == job_id) {
            if (out_index) {
                *out_index = i;
            }
            return &items[i];
        }
    }
    return nullptr;
}

static job_t *find_job_by_pid(pid_t pid, size_t *out_job_idx, size_t *out_proc_idx) {
    if (!table_ready) {
        return nullptr;
    }
    job_t *items = job_table.data;
    for (size_t i = 0; i < job_table.count; ++i) {
        for (size_t j = 0; j < items[i].proc_count; ++j) {
            if (items[i].procs[j].pid == pid) {
                if (out_job_idx) {
                    *out_job_idx = i;
                }
                if (out_proc_idx) {
                    *out_proc_idx = j;
                }
                return &items[i];
            }
        }
    }
    return nullptr;
}

static void remove_job_at(size_t index) {
    job_t *items = job_table.data;
    free_job_element(&items[index]);
    if (index + 1 < job_table.count) {
        memmove(&items[index], &items[index + 1], (job_table.count - index - 1) * sizeof(job_t));
    }
    job_table.count--;
}

static void update_job_state(job_t *job) {
    bool any_running = false;
    bool any_stopped = false;
    for (size_t i = 0; i < job->proc_count; ++i) {
        if (job->procs[i].completed) {
            continue;
        }
        if (job->procs[i].stopped) {
            any_stopped = true;
        } else {
            any_running = true;
        }
    }
    if (!any_running && !any_stopped) {
        job->state = JOB_DONE;
    } else if (!any_running && any_stopped) {
        job->state = JOB_STOPPED;
    } else {
        job->state = JOB_RUNNING;
    }
}

static void mark_process_status(pid_t pid, int status) {
    size_t jidx = 0;
    size_t pidx = 0;
    job_t *job = find_job_by_pid(pid, &jidx, &pidx);
    if (!job) {
        // процесс мог быть отвязан через disown: зомби уже собран ядром, просто выходим
        return;
    }

    int prev_state = job->state;
    job_process_t *proc = &job->procs[pidx];
    if (WIFSTOPPED(status)) {
        proc->stopped = true;
        proc->status = status;
    } else if (WIFCONTINUED(status)) {
        proc->stopped = false;
    } else {
        proc->completed = true;
        proc->stopped = false;
        proc->status = status;
    }

    update_job_state(job);
    if (job->state != prev_state) {
        if (job->state == JOB_STOPPED) {
            job->order = next_order++;
            job->notified = false;
        } else if (job->state == JOB_DONE) {
            job->notified = false;
        }
    }
}

static int process_exit_status(int raw_status) {
    if (WIFEXITED(raw_status)) {
        return WEXITSTATUS(raw_status);
    }
    if (WIFSIGNALED(raw_status)) {
        return SHELL_EXIT_SIGNAL_BASE + WTERMSIG(raw_status);
    }
    if (WIFSTOPPED(raw_status)) {
        return SHELL_EXIT_SIGNAL_BASE + WSTOPSIG(raw_status);
    }
    return SHELL_EXIT_FAILURE;
}

static int job_exit_status(const job_t *job) {
    if (!job || !job->proc_count) {
        return SHELL_EXIT_FAILURE;
    }
    if (job->state == JOB_STOPPED) {
        for (size_t i = job->proc_count; i > 0; --i) {
            if (job->procs[i - 1].stopped) {
                return process_exit_status(job->procs[i - 1].status);
            }
        }
    }
    return process_exit_status(job->procs[job->proc_count - 1].status);
}

static void compute_markers(int *current_id, int *previous_id) {
    *current_id = 0;
    *previous_id = 0;
    if (!table_ready) {
        return;
    }
    uint64_t best_order = 0;
    uint64_t second_order = 0;
    job_t *items = job_table.data;
    for (size_t i = 0; i < job_table.count; ++i) {
        uint64_t ord = items[i].order;
        if (*current_id == 0 || ord >= best_order) {
            *previous_id = *current_id;
            second_order = best_order;
            *current_id = items[i].id;
            best_order = ord;
        } else if (*previous_id == 0 || ord >= second_order) {
            *previous_id = items[i].id;
            second_order = ord;
        }
    }
}

static char job_marker(int job_id, int current_id, int previous_id) {
    if (job_id == current_id) {
        return '+';
    }
    if (job_id == previous_id) {
        return '-';
    }
    return ' ';
}

static void format_state_label(const job_t *job, char *buf, size_t size) {
    if (job->state == JOB_RUNNING) {
        snprintf(buf, size, "Running");
    } else if (job->state == JOB_STOPPED) {
        snprintf(buf, size, "Stopped");
    } else {
        int raw = job->proc_count ? job->procs[job->proc_count - 1].status : 0;
        if (WIFEXITED(raw) && WEXITSTATUS(raw) == 0) {
            snprintf(buf, size, "Done");
        } else if (WIFEXITED(raw)) {
            snprintf(buf, size, "Done(%d)", WEXITSTATUS(raw));
        } else if (WIFSIGNALED(raw)) {
            snprintf(buf, size, "Done(signal %d)", WTERMSIG(raw));
        } else {
            snprintf(buf, size, "Done");
        }
    }
}

static bool format_job_line(const job_t *job, char marker, vector_t *out) {
    char state_buf[32];
    format_state_label(job, state_buf, sizeof(state_buf));
    char header[64];
    int n = snprintf(header, sizeof(header), "[%d]%c  %-24s", job->id, marker, state_buf);
    if (n > 0) {
        string_append(out, header, (size_t)n);
    }
    string_append(out, job->command, strlen(job->command));
    if (job->state == JOB_RUNNING && job->background) {
        string_append(out, " &", 2);
    }
    string_append(out, "\n", 1);
    return true;
}

static bool wait_one_event(const char *cmd, int *out_error) {
    int status = 0;
    pid_t pid = waitpid(-1, &status, WUNTRACED);
    if (pid < 0) {
        if (errno == EINTR) {
            if (signals_consume_sigint()) {
                // Ctrl-C прерывает встроенный wait с кодом 130
                *out_error = SHELL_EXIT_SIGNAL_BASE + SIGINT;
                return false;
            }
            return true;
        }
        if (errno == ECHILD) {
            return false;
        }
        shell_cmd_error(cmd, "%s", strerror(errno));
        *out_error = SHELL_EXIT_FAILURE;
        return false;
    }
    mark_process_status(pid, status);
    return true;
}

static int parse_positive_int(const char *text, int *out) {
    if (!text || !isdigit((unsigned char)text[0])) {
        return 0;
    }
    char *end = nullptr;
    errno = 0;
    long val = strtol(text, &end, 10);
    if (errno != 0 || !end || *end != '\0' || val <= 0 || val > INT_MAX) {
        return 0;
    }
    *out = (int)val;
    return 1;
}

static int resolve_job_spec(const char *cmd, const char *spec, bool allow_empty) {
    int cur_id = 0;
    int prev_id = 0;
    compute_markers(&cur_id, &prev_id);

    if (!spec) {
        if (!allow_empty || cur_id == 0) {
            shell_cmd_error(cmd, "current: no such job");
            return -1;
        }
        return cur_id;
    }
    if (spec[0] != '%') {
        shell_cmd_error(cmd, "%s: no such job", spec);
        return -1;
    }
    const char *rest = spec + 1;
    if (*rest == '\0' || !strcmp(rest, "+") || !strcmp(rest, "%")) {
        if (cur_id == 0) {
            shell_cmd_error(cmd, "%s: no such job", spec);
            return -1;
        }
        return cur_id;
    }
    if (!strcmp(rest, "-")) {
        if (prev_id == 0) {
            shell_cmd_error(cmd, "%s: no such job", spec);
            return -1;
        }
        return prev_id;
    }
    int num = 0;
    if (parse_positive_int(rest, &num)) {
        if (!find_job_by_id(num, nullptr)) {
            shell_cmd_error(cmd, "%s: no such job", spec);
            return -1;
        }
        return num;
    }
    shell_cmd_error(cmd, "%s: unsupported job specification", spec);
    return -2;
}
