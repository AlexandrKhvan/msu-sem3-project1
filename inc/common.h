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

// formatted error printing
#define shell_error(fmt, ...) \
    fprintf(stderr, "%s: " fmt "\n", SHELL_NAME __VA_OPT__(,) __VA_ARGS__)

#define shell_cmd_error(cmd, fmt, ...) \
    fprintf(stderr, "%s: %s: " fmt "\n", SHELL_NAME, cmd __VA_OPT__(,) __VA_ARGS__)

#endif // COMMON_H
