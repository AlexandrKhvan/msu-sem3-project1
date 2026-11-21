#include "redirection.h"
#include "common.h"
#include "fd.h"
#include <fcntl.h>
#include <unistd.h>

static int target_fd(redir_type_t type);
static bool apply_one(const redirection_t *redir);

bool redirections_apply(const redirection_t *redirs, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (!apply_one(&redirs[i])) return false;
    }
    return true;
}

bool redirections_save(const redirection_t *redirs, size_t count, saved_stdio_t *saved) {
    *saved = (saved_stdio_t){ .fd = {-1, -1} };
    for (size_t i = 0; i < count; ++i) {
        int target = target_fd(redirs[i].type);
        if (saved->changed[target]) continue;
        int copy = fd_duplicate(target);
        if (copy < 0 && errno != EBADF) {
            shell_error("saving descriptor %d: %s", target, strerror(errno));
            fd_close(saved->fd[STDIN_FILENO]);
            fd_close(saved->fd[STDOUT_FILENO]);
            return false;
        }
        saved->fd[target] = copy;
        saved->changed[target] = true;
    }
    return true;
}

bool redirections_restore(const saved_stdio_t *saved) {
    bool ok = true;
    for (int target = STDIN_FILENO; target <= STDOUT_FILENO; ++target) {
        if (!saved->changed[target]) continue;
        int copy = saved->fd[target];
        if (copy < 0) {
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

static int target_fd(redir_type_t type) {
    return type == REDIR_INPUT ? STDIN_FILENO : STDOUT_FILENO;
}

static bool apply_one(const redirection_t *redir) {
    int target = target_fd(redir->type);
    int flags = O_RDONLY;
    if (target == STDOUT_FILENO) {
        flags = O_WRONLY | O_CREAT;
        flags |= redir->type == REDIR_APPEND ? O_APPEND : O_TRUNC;
    }
    int fd;
    do { fd = open(redir->filename, flags, 0666); } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        shell_cmd_error(redir->filename, "%s", strerror(errno));
        return false;
    }
    if (fd == target) return true;
    int result = fd_replace(fd, target);
    int error = errno;
    fd_close(fd);
    if (result >= 0) return true;
    shell_cmd_error(redir->filename, "dup2: %s", strerror(error));
    return false;
}
