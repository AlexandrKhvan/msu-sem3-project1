#include "input.h"
#include "signals.h"
#include <errno.h>
#include <string.h>
#include <unistd.h>

static int append(vector_t *buffer, const char *data, size_t length);

int input_read_line(int fd, vector_t *buffer) {
    bool received = false;
    while (true) {
        char c;
        ssize_t n = read(fd, &c, 1);
        if (n < 0) {
            if (errno == EINTR) {
                if (signals_consume_sigint()) {
                    return INPUT_INTERRUPTED;
                }
                continue;
            }
            return INPUT_ERROR;
        }
        if (n == 0) {
            return received ? INPUT_LINE : INPUT_EOF;
        }
        if (append(buffer, &c, 1) < 0) {
            return INPUT_ERROR;
        }
        received = true;
        if (c == '\n') {
            return INPUT_LINE;
        }
    }
}

int input_read_all(int fd, vector_t *buffer) {
    char chunk[4096];
    while (true) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return INPUT_ERROR;
        }
        if (n == 0) {
            return INPUT_EOF;
        }
        if (append(buffer, chunk, (size_t)n) < 0) {
            return INPUT_ERROR;
        }
    }
}

static int append(vector_t *buffer, const char *data, size_t length) {
    if (memchr(data, '\0', length)) {
        errno = EINVAL;
        return -1;
    }
    string_append(buffer, data, length);
    return 1;
}
