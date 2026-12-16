#include "redirection.h"
#include "common.h"
#include "fd.h"
#include <fcntl.h>
#include <unistd.h>

static bool save_one_fd(int target, saved_stdio_t *saved);
static bool apply_one(const redirection_t *redir);

// применяем перенаправления строго слева направо; при первой ошибке останавливаемся
bool redirections_apply(const redirection_t *redirs, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (!apply_one(&redirs[i])) {
            return false;
        }
    }
    return true;
}

bool redirections_save(const redirection_t *redirs, size_t count, saved_stdio_t *saved) {
    *saved = (saved_stdio_t){ .fd = {-1, -1, -1} };
    for (size_t i = 0; i < count; ++i) {
        redir_type_t type = redirs[i].type;
        bool ok = true;
        if (type == REDIR_INPUT || type == REDIR_RDWR) {
            ok = save_one_fd(STDIN_FILENO, saved);
        } else if (type == REDIR_OUTPUT || type == REDIR_APPEND) {
            ok = save_one_fd(STDOUT_FILENO, saved);
        } else {
            ok = save_one_fd(STDOUT_FILENO, saved) && save_one_fd(STDERR_FILENO, saved);
        }
        if (!ok) {
            for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd) {
                fd_close(saved->fd[fd]);
            }
            return false;
        }
    }
    return true;
}

bool redirections_restore(const saved_stdio_t *saved) {
    bool ok = true;
    for (int target = STDIN_FILENO; target <= STDERR_FILENO; ++target) {
        if (!saved->changed[target]) {
            continue;
        }
        int copy = saved->fd[target];
        if (copy < 0) {
            // до команды этот дескриптор был закрыт -> закрываем обратно
            fd_close(target);
        } else {
            if (fd_replace(copy, target) < 0) {
                shell_error("restoring descriptor %d: %s", target, strerror(errno));
                ok = false;
            }
            fd_close(copy);
        }
    }
    return ok;
}

static bool save_one_fd(int target, saved_stdio_t *saved) {
    if (saved->changed[target]) {
        // уже сохраняли исходный FD (например при > a > b), не затираем
        return true;
    }
    int copy = fd_duplicate(target);
    // EBADF значит FD изначально был закрыт (сохраняем -1)
    if (copy < 0 && errno != EBADF) {
        shell_error("saving descriptor %d: %s", target, strerror(errno));
        return false;
    }
    saved->fd[target] = copy;
    saved->changed[target] = true;
    return true;
}

static bool apply_one(const redirection_t *redir) {
    int flags = O_RDONLY;
    bool both = false;
    int target = STDIN_FILENO;
    switch (redir->type) {
        case REDIR_INPUT:
            flags = O_RDONLY;
            target = STDIN_FILENO;
            break;
        case REDIR_RDWR:
            // <> открывает на чтение и запись без обнуления файла (без O_TRUNC)
            flags = O_RDWR | O_CREAT;
            target = STDIN_FILENO;
            break;
        case REDIR_OUTPUT:
            flags = O_WRONLY | O_CREAT | O_TRUNC;
            target = STDOUT_FILENO;
            break;
        case REDIR_APPEND:
            flags = O_WRONLY | O_CREAT | O_APPEND;
            target = STDOUT_FILENO;
            break;
        case REDIR_BOTH_OUT:
            flags = O_WRONLY | O_CREAT | O_TRUNC;
            target = STDOUT_FILENO;
            both = true;
            break;
        case REDIR_BOTH_APPEND:
            flags = O_WRONLY | O_CREAT | O_APPEND;
            target = STDOUT_FILENO;
            both = true;
            break;
    }

    int fd;
    do {
        fd = open(redir->filename, flags, 0666);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        shell_cmd_error(redir->filename, "%s", strerror(errno));
        return false;
    }

    if (both) {
        // для &> и &>> делаем один open и два dup2, чтобы stdout и stderr делили одну позицию в файле
        if (fd != STDOUT_FILENO && fd_replace(fd, STDOUT_FILENO) < 0) {
            int error = errno;
            fd_close(fd);
            shell_cmd_error(redir->filename, "dup2: %s", strerror(error));
            return false;
        }
        if (fd_replace(STDOUT_FILENO, STDERR_FILENO) < 0) {
            int error = errno;
            if (fd != STDOUT_FILENO && fd != STDERR_FILENO) {
                fd_close(fd);
            }
            shell_cmd_error(redir->filename, "dup2: %s", strerror(error));
            return false;
        }
        if (fd != STDOUT_FILENO && fd != STDERR_FILENO) {
            fd_close(fd);
        }
        return true;
    }

    if (fd == target) {
        // target был закрыт и open() сам выдал нужный номер, dup2 не нужен
        return true;
    }
    int result = fd_replace(fd, target);
    int error = errno;
    fd_close(fd);
    if (result >= 0) {
        return true;
    }
    shell_cmd_error(redir->filename, "dup2: %s", strerror(error));
    return false;
}
