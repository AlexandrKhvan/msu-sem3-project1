#include "signals.h"
#include "common.h"
#include <ctype.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>

// флаги для обработчиков сигналов (внутри них ничего кроме записи в флаг делать нельзя)
static volatile sig_atomic_t sigchld_received = 0;
static volatile sig_atomic_t sigint_received = 0;

static void on_sigchld(int signo);
static void on_sigint(int signo);
static void set_handler(int signo, void (*handler)(int), int flags);
static bool equals_ignore_case(const char *a, const char *b);

void signals_init_shell(bool interactive) {
    sigchld_received = 0;
    sigint_received = 0;
    // SA_RESTART: завершение фонового ребенка не должно срывать read/write оболочки
    set_handler(SIGCHLD, on_sigchld, SA_RESTART);
    if (!interactive) {
        return;
    }
    // без SA_RESTART: Ctrl-C должен сразу прерывать read/waitpid с EINTR
    set_handler(SIGINT, on_sigint, 0);
    set_handler(SIGQUIT, SIG_IGN, 0);
    set_handler(SIGTSTP, SIG_IGN, 0);
    set_handler(SIGTTIN, SIG_IGN, 0);
    // без игнора SIGTTOU вызов tcsetpgrp() из фона остановил бы сам mysh
    set_handler(SIGTTOU, SIG_IGN, 0);
}

// сбрасываем сигналы в ребенке: execv сохраняет SIG_IGN, и без этого программа не ловила бы SIGTSTP/SIGQUIT
void signals_reset_child(void) {
    static const int reset[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGCHLD};
    for (size_t i = 0; i < sizeof(reset) / sizeof(*reset); ++i) {
        set_handler(reset[i], SIG_DFL, 0);
    }
    sigset_t empty;
    if (sigemptyset(&empty) == 0) {
        (void)sigprocmask(SIG_SETMASK, &empty, nullptr);
    }
    sigchld_received = 0;
    sigint_received = 0;
}

bool signals_consume_sigchld(void) {
    if (!sigchld_received) {
        return false;
    }
    sigchld_received = 0;
    return true;
}

bool signals_consume_sigint(void) {
    if (!sigint_received) {
        return false;
    }
    sigint_received = 0;
    return true;
}

void signals_clear_sigint(void) {
    sigint_received = 0;
}

int signal_parse(const char *spec) {
    if (!spec || !*spec) {
        return -1;
    }
    if (isdigit((unsigned char)spec[0])) {
        char *end = nullptr;
        errno = 0;
        long value = strtol(spec, &end, 10);
        if (errno != 0 || !end || *end != '\0' || value < 0 || value > INT_MAX) {
            return -1;
        }
        if (value > 64) {
            return -1;
        }
        return (int)value;
    }
    const char *name = spec;
    if ((name[0] == 'S' || name[0] == 's') &&
        (name[1] == 'I' || name[1] == 'i') &&
        (name[2] == 'G' || name[2] == 'g')) {
        name += 3;
    }
    static const struct {
        const char *name;
        int number;
    } table[] = {
        {"HUP", SIGHUP}, {"INT", SIGINT}, {"QUIT", SIGQUIT}, {"ILL", SIGILL},
        {"ABRT", SIGABRT}, {"FPE", SIGFPE}, {"KILL", SIGKILL}, {"SEGV", SIGSEGV},
        {"PIPE", SIGPIPE}, {"ALRM", SIGALRM}, {"TERM", SIGTERM},
        {"USR1", SIGUSR1}, {"USR2", SIGUSR2}, {"CHLD", SIGCHLD},
        {"CONT", SIGCONT}, {"STOP", SIGSTOP}, {"TSTP", SIGTSTP},
        {"TTIN", SIGTTIN}, {"TTOU", SIGTTOU}
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); ++i) {
        if (equals_ignore_case(name, table[i].name)) {
            return table[i].number;
        }
    }
    return -1;
}

static void on_sigchld(int signo) {
    (void)signo;
    // сохраняем errno, чтобы сигнал не сломал его в прерванном системном вызове
    int saved_errno = errno;
    sigchld_received = 1;
    errno = saved_errno;
}

static void on_sigint(int signo) {
    (void)signo;
    int saved_errno = errno;
    sigint_received = 1;
    errno = saved_errno;
}

static void set_handler(int signo, void (*handler)(int), int flags) {
    struct sigaction action = {0};
    action.sa_handler = handler;
    action.sa_flags = flags;
    if (sigemptyset(&action.sa_mask) < 0) {
        return;
    }
    if (sigaction(signo, &action, nullptr) < 0) {
        shell_error("sigaction(%d): %s", signo, strerror(errno));
    }
}

static bool equals_ignore_case(const char *a, const char *b) {
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}
