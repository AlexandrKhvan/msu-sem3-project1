#ifndef BUILTINS_H
#define BUILTINS_H
#include "shell.h"

typedef int (*builtin_fn)(shell_state_t *shell, char *const argv[]);
builtin_fn builtin_find(const char *name);
#endif
