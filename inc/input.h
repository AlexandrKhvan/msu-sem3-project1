#ifndef INPUT_H
#define INPUT_H
#include "util.h"

#define INPUT_INTERRUPTED (-2)
#define INPUT_ERROR (-1)
#define INPUT_EOF 0
#define INPUT_LINE 1

int input_read_line(int fd, vector_t *buffer);
int input_read_all(int fd, vector_t *buffer);
#endif
