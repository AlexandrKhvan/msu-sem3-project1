#ifndef COMMON_H
#define COMMON_H

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>

#define SHELL_NAME "mysh"

// standard shell exit codes
#define SHELL_EXIT_SUCCESS       0
#define SHELL_EXIT_FAILURE       1
#define SHELL_EXIT_SYNTAX_ERROR  2
#define SHELL_EXIT_CANNOT_EXEC   126
#define SHELL_EXIT_NOT_FOUND     127
#define SHELL_EXIT_SIGNAL_BASE   128

#include <stdarg.h>

// Formatted error printing
static inline void shell_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "%s: ", SHELL_NAME);
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
}

static inline void shell_cmd_error(const char *cmd, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "%s: %s: ", SHELL_NAME, cmd);
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);
}

#endif // COMMON_H
