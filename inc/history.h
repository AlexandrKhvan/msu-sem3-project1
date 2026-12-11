#ifndef HISTORY_H
#define HISTORY_H

#include <stddef.h>
#include <sys/types.h>

#define HISTORY_MAX_ENTRIES 1000

void history_init(void);
void history_cleanup(void);
void history_add(const char *line);
size_t history_count(void);
const char *history_get(size_t index);
ssize_t history_search_backward(const char *query, size_t start_index);
int history_print(void);

#endif
