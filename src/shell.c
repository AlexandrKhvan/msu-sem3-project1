#include "shell.h"

shell_state_t shell_init(bool interactive) {
    return (shell_state_t){ .interactive = interactive };
}

bool shell_record_result(shell_state_t *shell, process_result_t result) {
    if (result.kind != RESULT_EMPTY && result.kind != RESULT_NEED_MORE) {
        shell->last_status = result.status;
    }
    if (shell->exit_requested) {
        return true;
    }
    if (result.kind == RESULT_INPUT_ERROR) {
        return true;
    }
    if (result.kind == RESULT_SYNTAX_ERROR && !shell->interactive) {
        return true;
    }
    return false;
}
