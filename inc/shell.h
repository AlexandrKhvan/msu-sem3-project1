#ifndef SHELL_H
#define SHELL_H
#include <stdbool.h>

typedef struct {
    int last_status;
    bool interactive;
    bool exit_requested;
    bool exit_warned;
    bool foreground_stopped;
} shell_state_t;

typedef enum {
    RESULT_EMPTY,
    RESULT_NEED_MORE,
    RESULT_COMMAND,
    RESULT_SYNTAX_ERROR,
    RESULT_INPUT_ERROR
} process_kind_t;

typedef struct {
    process_kind_t kind;
    int status;
} process_result_t;

shell_state_t shell_init(bool interactive);
bool shell_record_result(shell_state_t *shell, process_result_t result);
#endif
