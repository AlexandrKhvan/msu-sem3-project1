#ifndef FD_H
#define FD_H

#include <stdbool.h>
#include <stddef.h>

int fd_replace(int from, int to);
int fd_duplicate(int fd);
void fd_close(int fd);
bool fd_pipe(int ends[2]);
bool fd_write_all(int fd, const char *data, size_t length);

#endif
