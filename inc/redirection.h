#ifndef REDIRECTION_H
#define REDIRECTION_H

#include "ast.h"

typedef struct {
    int fd[3];
    bool changed[3];
} saved_stdio_t;

bool redirections_apply(const redirection_t *redirs, size_t count);
bool redirections_save(const redirection_t *redirs, size_t count, saved_stdio_t *saved);
bool redirections_restore(const saved_stdio_t *saved);

#endif
