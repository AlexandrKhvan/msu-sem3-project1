#ifndef FD_H
#define FD_H

#include <stdbool.h>

int fd_replace(int from, int to);
int fd_duplicate(int fd);
void fd_close(int fd);
bool fd_pipe(int ends[2]);

#endif
