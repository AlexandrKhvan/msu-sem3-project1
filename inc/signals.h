#ifndef SIGNALS_H
#define SIGNALS_H

#include <stdbool.h>

void signals_init_shell(bool interactive);
void signals_reset_child(void);
bool signals_consume_sigchld(void);
bool signals_consume_sigint(void);
void signals_clear_sigint(void);
int signal_parse(const char *spec);

#endif
