#include "fd.h"
#include "common.h"
#include <fcntl.h>
#include <unistd.h>

int fd_replace(int from, int to) {
    int result;
    do {
        result = dup2(from, to);
    } while (result < 0 && errno == EINTR);
    return result;
}

int fd_duplicate(int fd) {
    int result;
    do {
        result = dup(fd);
    } while (result < 0 && errno == EINTR);
    if (result < 0 || result > STDERR_FILENO) {
        return result;
    }
    int moved;
    do {
        moved = fcntl(result, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
    } while (moved < 0 && errno == EINTR);
    int error = errno;
    fd_close(result);
    if (moved < 0) {
        errno = error;
    }
    return moved;
}

void fd_close(int fd) {
    if (fd < 0) {
        return;
    }
    int previous_error = errno;
    if (close(fd) < 0 && errno != EINTR && errno != EBADF) {
        shell_error("closing descriptor %d: %s", fd, strerror(errno));
    }
    errno = previous_error;
}

bool fd_pipe(int ends[2]) {
    int result;
    do {
        result = pipe(ends);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        return false;
    }
    for (size_t i = 0; i < 2; ++i) {
        if (ends[i] > STDERR_FILENO) {
            continue;
        }
        int moved = fd_duplicate(ends[i]);
        if (moved < 0) {
            int error = errno;
            fd_close(ends[0]);
            fd_close(ends[1]);
            errno = error;
            return false;
        }
        fd_close(ends[i]);
        ends[i] = moved;
    }
    return true;
}
