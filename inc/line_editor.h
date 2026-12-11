#ifndef LINE_EDITOR_H
#define LINE_EDITOR_H

#include "util.h"
#include <stdbool.h>

char *line_editor_prompt(bool continuation);
int line_editor_read_line(int in_fd, int out_fd, const char *prompt, vector_t *buffer);

#endif
