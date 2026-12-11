#ifndef EXECUTOR_H
#define EXECUTOR_H
#include "ast.h"
#include "shell.h"

int executor_run(const ast_node_t *node, shell_state_t *shell);
int executor_run_argv(char *const argv[], shell_state_t *shell);
#endif
