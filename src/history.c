#include "history.h"
#include "common.h"
#include "fd.h"
#include "util.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static vector_t entries;
static bool initialized = false;
static char *history_path = nullptr;

static bool write_all_fd(int fd, const char *data, size_t len);
static void rewrite_file(void);
static void push_entry_memory(const char *line, size_t len);

void history_init(void) {
    history_cleanup();
    entries = vector_init(sizeof(char *));
    initialized = true;

    const char *home = getenv("HOME");
    if (!home || !*home) {
        return;
    }

    vector_t path = vector_init(sizeof(char));
    string_append(&path, home, strlen(home));
    string_append(&path, "/.", 2);
    string_append(&path, SHELL_NAME, strlen(SHELL_NAME));
    string_append(&path, "_history", 8);
    history_path = vector_take(&path);

    int fd;
    do {
        fd = open(history_path, O_RDONLY);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return;
    }

    vector_t raw = vector_init(sizeof(char));
    char chunk[4096];
    while (true) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (n == 0) {
            break;
        }
        string_append(&raw, chunk, (size_t)n);
    }
    fd_close(fd);

    if (raw.count > 1) {
        const char *text = raw.data;
        size_t total = raw.count - 1;
        size_t start = 0;
        size_t total_lines = 0;
        for (size_t i = 0; i <= total; ++i) {
            if (i == total || text[i] == '\n') {
                size_t len = i - start;
                while (len > 0 && text[start + len - 1] == '\r') {
                    len--;
                }
                if (len > 0) {
                    push_entry_memory(text + start, len);
                    total_lines++;
                }
                start = i + 1;
            }
        }
        if (total_lines > HISTORY_MAX_ENTRIES) {
            rewrite_file();
        }
    }
    vector_destroy(&raw, nullptr);
}

void history_cleanup(void) {
    if (initialized) {
        vector_destroy(&entries, free_string_element);
        initialized = false;
    }
    free(history_path);
    history_path = nullptr;
}

void history_add(const char *line) {
    if (!line) {
        return;
    }
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        len--;
    }
    if (len == 0) {
        return;
    }

    if (!initialized) {
        entries = vector_init(sizeof(char *));
        initialized = true;
    }
    push_entry_memory(line, len);

    if (!history_path) {
        return;
    }
    int fd;
    do {
        fd = open(history_path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return;
    }

    vector_t record = vector_init(sizeof(char));
    string_append(&record, line, len);
    string_append(&record, "\n", 1);
    (void)write_all_fd(fd, record.data, record.count - 1);
    vector_destroy(&record, nullptr);
    fd_close(fd);
}

size_t history_count(void) {
    return initialized ? entries.count : 0;
}

const char *history_get(size_t index) {
    if (!initialized || index >= entries.count) {
        return nullptr;
    }
    char **items = entries.data;
    return items[index];
}

ssize_t history_search_backward(const char *query, size_t start_index) {
    if (!initialized || !entries.count || !query) {
        return -1;
    }
    if (start_index >= entries.count) {
        start_index = entries.count - 1;
    }
    char **items = entries.data;
    for (size_t i = start_index + 1; i > 0; --i) {
        if (strstr(items[i - 1], query) != nullptr) {
            return (ssize_t)(i - 1);
        }
    }
    return -1;
}

int history_print(void) {
    if (!initialized || !entries.count) {
        return SHELL_EXIT_SUCCESS;
    }
    vector_t out = vector_init(sizeof(char));
    string_append(&out, "", 0);
    char **items = entries.data;
    for (size_t i = 0; i < entries.count; ++i) {
        char prefix[32];
        int n = snprintf(prefix, sizeof(prefix), "%5zu  ", i + 1);
        if (n > 0) {
            string_append(&out, prefix, (size_t)n);
        }
        string_append(&out, items[i], strlen(items[i]));
        string_append(&out, "\n", 1);
    }
    bool ok = write_all_fd(STDOUT_FILENO, out.data, out.count - 1);
    if (!ok) {
        shell_cmd_error("history", "%s", strerror(errno));
    }
    vector_destroy(&out, nullptr);
    return ok ? SHELL_EXIT_SUCCESS : SHELL_EXIT_FAILURE;
}

static void push_entry_memory(const char *line, size_t len) {
    if (entries.count >= HISTORY_MAX_ENTRIES) {
        char **items = entries.data;
        free(items[0]);
        memmove(&items[0], &items[1], (entries.count - 1) * sizeof(char *));
        entries.count--;
    }
    char *copy = xmalloc(len + 1, 1);
    memcpy(copy, line, len);
    copy[len] = '\0';
    vector_push(&entries, &copy);
}

static void rewrite_file(void) {
    if (!history_path) {
        return;
    }
    int fd;
    do {
        fd = open(history_path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        return;
    }

    vector_t out = vector_init(sizeof(char));
    string_append(&out, "", 0);
    char **items = entries.data;
    for (size_t i = 0; i < entries.count; ++i) {
        string_append(&out, items[i], strlen(items[i]));
        string_append(&out, "\n", 1);
    }
    if (out.count > 1) {
        (void)write_all_fd(fd, out.data, out.count - 1);
    }
    vector_destroy(&out, nullptr);
    fd_close(fd);
}

static bool write_all_fd(int fd, const char *data, size_t len) {
    while (len) {
        ssize_t n = write(fd, data, len);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            if (n == 0) {
                errno = EIO;
            }
            return false;
        }
        data += n;
        len -= (size_t)n;
    }
    return true;
}
