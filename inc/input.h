/* POSIX input reader; returns 1 for data, 0 for EOF, -1 for error (errno set). */
#ifndef INPUT_H
#define INPUT_H
#include "util.h"
int input_read_line(int fd, vector_t *buffer);
int input_read_all(int fd, vector_t *buffer);
#endif
