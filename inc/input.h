#ifndef INPUT_H
#define INPUT_H
#include "util.h"
int input_read_line(int fd, vector_t *buffer);
int input_read_all(int fd, vector_t *buffer);
#endif
