#ifndef JOBS_H
#define JOBS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

void jobs_init(bool interactive);
void jobs_cleanup(void);
void jobs_reset_after_fork(void);

bool jobs_is_enabled(void);
bool jobs_has_terminal(void);
pid_t jobs_shell_pgid(void);
void jobs_give_terminal(pid_t pgid);
void jobs_take_terminal(void);

int jobs_add(pid_t pgid, const pid_t *pids, size_t count, char *command, bool background);
void jobs_announce_background(int job_id);
int jobs_wait_foreground(int job_id, bool *out_stopped);

void jobs_reap(void);
void jobs_notify(void);
bool jobs_has_stopped(void);
void jobs_hup_all(void);

int jobs_print_list(void);
int jobs_fg(const char *spec, bool *out_stopped);
int jobs_bg(const char *spec);
int jobs_kill(int sig, const char *target);
int jobs_wait_all(void);
int jobs_wait_target(const char *target);
int jobs_disown(const char *spec);

#endif
