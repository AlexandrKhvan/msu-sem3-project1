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

// дублирует fd строго на слот >= 3, чтобы редиректы 0/1/2 не затерли служебную копию
int fd_duplicate(int fd) {
    int result;
    do {
        result = dup(fd);
    } while (result < 0 && errno == EINTR);
    if (result < 0 || result > STDERR_FILENO) {
        return result;
    }
    // если dup() попал в 0..2 (кто-то закрыл stdin/stdout/stderr), переносим выше с CLOEXEC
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

// закрывает fd, не затирая errno вызывающей функции (удобно в ветках ошибок)
void fd_close(int fd) {
    if (fd < 0) {
        return;
    }
    int previous_error = errno;
    // в Linux после EINTR на close() дескриптор уже закрыт, повторять close нельзя
    if (close(fd) < 0 && errno != EINTR && errno != EBADF) {
        shell_error("closing descriptor %d: %s", fd, strerror(errno));
    }
    errno = previous_error;
}

// создает pipe с обоими концами >= 3 (иначе dup2 на 0/1 мог бы затереть второй конец трубы)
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

bool fd_write_all(int fd, const char *data, size_t length) {
    while (length) {
        ssize_t n = write(fd, data, length);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            if (n == 0) {
                // чтобы strerror(errno) потом не напечатал "Success"
                errno = EIO;
            }
            return false;
        }
        data += n;
        length -= (size_t)n;
    }
    return true;
}
