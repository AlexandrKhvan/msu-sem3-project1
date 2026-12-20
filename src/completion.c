#include "completion.h"
#include "common.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void free_completion_item(void *element);
static bool is_word_delim(char c);
static bool is_command_position(const char *line, size_t word_start);
static bool contains_item(const vector_t *items, const char *text);
static void add_item(vector_t *items, const char *text, const char *display, bool is_dir);
static void collect_commands(vector_t *items, const char *prefix);
static void collect_path_dir(vector_t *items, const char *dir, size_t dir_len, const char *prefix);
static void collect_files(vector_t *items, const char *prefix);
static int compare_items(const void *a, const void *b);
static char *compute_common_prefix(const vector_t *items);

completion_result_t completion_find(const char *line, size_t cursor) {
    completion_result_t res = {
        .items = vector_init(sizeof(completion_item_t)),
        .word_start = cursor,
        .common_prefix = nullptr
    };
    if (!line) {
        return res;
    }

    size_t start = cursor;
    while (start > 0 && !is_word_delim(line[start - 1])) {
        start--;
    }
    res.word_start = start;

    size_t prefix_len = cursor - start;
    char *prefix = xmalloc(prefix_len + 1, 1);
    if (prefix_len) {
        memcpy(prefix, line + start, prefix_len);
    }
    prefix[prefix_len] = '\0';

    // в позиции команды без '/' ищем встроенные команды и PATH, иначе файлы/каталоги
    if (is_command_position(line, start) && !strchr(prefix, '/')) {
        collect_commands(&res.items, prefix);
    } else {
        collect_files(&res.items, prefix);
    }
    free(prefix);

    if (res.items.count > 1) {
        qsort(res.items.data, res.items.count, sizeof(completion_item_t), compare_items);
    }
    if (res.items.count > 0) {
        res.common_prefix = compute_common_prefix(&res.items);
    }
    return res;
}

void completion_free(completion_result_t *result) {
    if (!result) {
        return;
    }
    vector_destroy(&result->items, free_completion_item);
    free(result->common_prefix);
    result->common_prefix = nullptr;
    result->word_start = 0;
}

static void free_completion_item(void *element) {
    completion_item_t *item = element;
    free(item->text);
    free(item->display);
}

static bool is_word_delim(char c) {
    return c == ' ' || c == '\t' || c == '\n' ||
           c == '|' || c == '&' || c == ';' ||
           c == '(' || c == ')' || c == '<' || c == '>';
}

static bool is_command_position(const char *line, size_t word_start) {
    size_t pos = word_start;
    while (pos > 0 && (line[pos - 1] == ' ' || line[pos - 1] == '\t')) {
        pos--;
    }
    if (pos == 0) {
        return true;
    }
    char prev = line[pos - 1];
    if (prev == ';' || prev == '&' || prev == '|' || prev == '(' || prev == '\n') {
        return true;
    }
    size_t prev_start = pos;
    while (prev_start > 0 && !is_word_delim(line[prev_start - 1])) {
        prev_start--;
    }
    size_t prev_len = pos - prev_start;
    // после '{', '!' или 'time' в начале команды все еще идет позиция имени команды
    if (prev_len == 1 && (line[prev_start] == '{' || line[prev_start] == '!')) {
        return is_command_position(line, prev_start);
    }
    if (prev_len == 4 && !strncmp(line + prev_start, "time", 4)) {
        return is_command_position(line, prev_start);
    }
    return false;
}

static bool contains_item(const vector_t *items, const char *text) {
    const completion_item_t *arr = items->data;
    for (size_t i = 0; i < items->count; ++i) {
        if (!strcmp(arr[i].text, text)) {
            return true;
        }
    }
    return false;
}

static void add_item(vector_t *items, const char *text, const char *display, bool is_dir) {
    if (contains_item(items, text)) {
        return;
    }
    completion_item_t item = {
        .text = xstrdup(text),
        .display = xstrdup(display),
        .is_dir = is_dir
    };
    vector_push(items, &item);
}

static void collect_commands(vector_t *items, const char *prefix) {
    static const char *const names[] = {
        "cd", "pwd", "echo", "help", "exit", "exec", "umask",
        "jobs", "fg", "bg", "kill", "wait", "disown",
        "test", "ulimit", "history", "time"
    };
    size_t plen = strlen(prefix);
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        if (!strncmp(names[i], prefix, plen)) {
            add_item(items, names[i], names[i], false);
        }
    }

    const char *path = getenv("PATH");
    vector_t fallback = vector_init(sizeof(char));
    if (!path) {
        size_t len = confstr(_CS_PATH, nullptr, 0);
        if (len > 0) {
            vector_reserve(&fallback, len);
            if (confstr(_CS_PATH, fallback.data, fallback.capacity) > 0) {
                path = fallback.data;
            }
        }
    }
    if (path) {
        const char *cur = path;
        do {
            const char *colon = strchr(cur, ':');
            size_t dlen = colon ? (size_t)(colon - cur) : strlen(cur);
            collect_path_dir(items, cur, dlen, prefix);
            if (!colon) {
                break;
            }
            cur = colon + 1;
        } while (true);
    }
    vector_destroy(&fallback, nullptr);
}

static void collect_path_dir(vector_t *items, const char *dir, size_t dir_len, const char *prefix) {
    char *dir_str;
    if (dir_len) {
        dir_str = xmalloc(dir_len + 1, 1);
        memcpy(dir_str, dir, dir_len);
        dir_str[dir_len] = '\0';
    } else {
        dir_str = xstrdup(".");
    }
    DIR *dp = opendir(dir_str);
    if (!dp) {
        free(dir_str);
        return;
    }
    size_t plen = strlen(prefix);
    struct dirent *ent;
    while ((ent = readdir(dp)) != nullptr) {
        const char *name = ent->d_name;
        if (name[0] == '.' && prefix[0] != '.') {
            continue;
        }
        if (strncmp(name, prefix, plen) != 0) {
            continue;
        }
        vector_t full = vector_init(sizeof(char));
        string_append(&full, dir_str, strlen(dir_str));
        string_append(&full, "/", 1);
        string_append(&full, name, strlen(name));
        // берем только исполняемые обычные файлы (каталоги из PATH не предлагаем)
        struct stat st;
        if (access(full.data, X_OK) == 0 && stat(full.data, &st) == 0 && !S_ISDIR(st.st_mode)) {
            add_item(items, name, name, false);
        }
        vector_destroy(&full, nullptr);
    }
    closedir(dp);
    free(dir_str);
}

static void collect_files(vector_t *items, const char *prefix) {
    const char *slash = strrchr(prefix, '/');
    char *dir_prefix = nullptr;
    char *open_dir = nullptr;
    const char *base_prefix = prefix;

    if (slash) {
        size_t p_len = (size_t)(slash - prefix) + 1;
        dir_prefix = xmalloc(p_len + 1, 1);
        memcpy(dir_prefix, prefix, p_len);
        dir_prefix[p_len] = '\0';
        if (slash == prefix) {
            open_dir = xstrdup("/");
        } else {
            size_t d_len = (size_t)(slash - prefix);
            open_dir = xmalloc(d_len + 1, 1);
            memcpy(open_dir, prefix, d_len);
            open_dir[d_len] = '\0';
        }
        base_prefix = slash + 1;
    } else {
        dir_prefix = xstrdup("");
        open_dir = xstrdup(".");
    }

    DIR *dp = opendir(open_dir);
    if (dp) {
        size_t blen = strlen(base_prefix);
        struct dirent *ent;
        while ((ent = readdir(dp)) != nullptr) {
            const char *name = ent->d_name;
            if ((!strcmp(name, ".") || !strcmp(name, "..")) && base_prefix[0] != '.') {
                continue;
            }
            if (name[0] == '.' && base_prefix[0] != '.') {
                continue;
            }
            if (strncmp(name, base_prefix, blen) != 0) {
                continue;
            }

            vector_t full = vector_init(sizeof(char));
            string_append(&full, dir_prefix, strlen(dir_prefix));
            string_append(&full, name, strlen(name));
            struct stat st;
            bool is_dir = stat(full.data, &st) == 0 && S_ISDIR(st.st_mode);
            add_item(items, full.data, name, is_dir);
            vector_destroy(&full, nullptr);
        }
        closedir(dp);
    }

    free(dir_prefix);
    free(open_dir);
}

static int compare_items(const void *a, const void *b) {
    const completion_item_t *ia = a;
    const completion_item_t *ib = b;
    return strcmp(ia->text, ib->text);
}

static char *compute_common_prefix(const vector_t *items) {
    const completion_item_t *arr = items->data;
    size_t len = strlen(arr[0].text);
    for (size_t i = 1; i < items->count && len > 0; ++i) {
        size_t j = 0;
        while (j < len && arr[0].text[j] == arr[i].text[j]) {
            j++;
        }
        len = j;
    }
    char *prefix = xmalloc(len + 1, 1);
    if (len) {
        memcpy(prefix, arr[0].text, len);
    }
    prefix[len] = '\0';
    return prefix;
}
