#include "test_framework.h"
#include "executor.h"
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t interrupted;
static void on_alarm(int signal_number) {
    (void)signal_number;
    interrupted = 1;
}

void test_executor_child_status(void) {
    shell_state_t shell = shell_init(false);
    char *normal[] = {"/bin/sh", "-c", "exit 37", nullptr};
    ASSERT_EQ(executor_run_argv(normal, &shell), 37);
    char *signalled[] = {"/bin/sh", "-c", "kill -TERM $$", nullptr};
    ASSERT_EQ(executor_run_argv(signalled, &shell), 128 + SIGTERM);
    int status;
    ASSERT_EQ(waitpid(-1, &status, WNOHANG), -1);
    ASSERT_EQ(errno, ECHILD);
}

void test_executor_interrupted_wait(void) {
    struct sigaction action = { .sa_handler = on_alarm }, previous;
    ASSERT_EQ(sigemptyset(&action.sa_mask), 0);
    ASSERT_EQ(sigaction(SIGALRM, &action, &previous), 0);
    interrupted = 0;
    alarm(1);
    shell_state_t shell = shell_init(false);
    char *argv[] = {"/bin/sleep", "2", nullptr};
    int result = executor_run_argv(argv, &shell);
    alarm(0);
    int restored = sigaction(SIGALRM, &previous, nullptr);
    ASSERT_EQ(restored, 0);
    ASSERT(interrupted);
    ASSERT_EQ(result, 0);
    int status;
    ASSERT_EQ(waitpid(-1, &status, WNOHANG), -1);
    ASSERT_EQ(errno, ECHILD);
}
