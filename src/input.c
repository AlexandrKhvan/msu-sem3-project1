/* Reading is separate from lexing; retry interrupted POSIX reads. */
#include "input.h"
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
            if (errno == EINTR) continue;
            return -1;
        }
        if (!n) return received ? 1 : 0;
        if (append(buffer, &c, 1) < 0) return -1;
        received = true;
        if (c == '\n') return 1;
    }
}

int input_read_all(int fd, vector_t *buffer) {
    char chunk[4096];
    while (true) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (!n) return 0;
        if (append(buffer, chunk, (size_t)n) < 0) return -1;
    }
}

static int append(vector_t *buffer, const char *data, size_t length) {
    /* Source text is a C string: never silently ignore bytes after NUL. */
    if (memchr(data, '\0', length)) { errno = EINVAL; return -1; }
    string_append(buffer, data, length);
    return 1;
}
