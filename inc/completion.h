#ifndef COMPLETION_H
#define COMPLETION_H

#include "util.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *text;
    char *display;
    bool is_dir;
} completion_item_t;

typedef struct {
    vector_t items;
    size_t word_start;
    char *common_prefix;
} completion_result_t;

completion_result_t completion_find(const char *line, size_t cursor);
void completion_free(completion_result_t *result);

#endif
