#include "line_editor.h"
#include "common.h"
#include "completion.h"
#include "fd.h"
#include "history.h"
#include "input.h"
#include "signals.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

// ASCII-коды управляющих клавиш для побайтового чтения в raw mode
enum {
    KEY_CTRL_A = 0x01,         // курсор в начало строки
    KEY_CTRL_C = 0x03,         // сброс ввода строки
    KEY_CTRL_D = 0x04,         // EOF на пустой строке
    KEY_CTRL_E = 0x05,         // курсор в конец строки
    KEY_BACKSPACE_BS = 0x08,   // Backspace (Ctrl-H)
    KEY_TAB = 0x09,            // автодополнение
    KEY_ENTER_LF = 0x0a,       // '\n'
    KEY_CTRL_K = 0x0b,         // удалить от курсора до конца строки
    KEY_CTRL_L = 0x0c,         // очистить экран
    KEY_ENTER_CR = 0x0d,       // Enter ('\r' при выключенном ICRNL)
    KEY_CTRL_R = 0x12,         // поиск по истории
    KEY_CTRL_U = 0x15,         // удалить от начала строки до курсора
    KEY_CTRL_W = 0x17,         // удалить слово слева
    KEY_CTRL_Z = 0x1a,         // игнорируем на вводе
    KEY_ESC = 0x1b,            // начало escape-последовательности (стрелки, Home/End/Del)
    KEY_CTRL_BACKSLASH = 0x1c, // игнорируем на вводе
    KEY_PRINTABLE_MIN = 0x20,  // пробел (первый печатный ASCII)
    KEY_PRINTABLE_MAX = 0x7e,  // '~' (последний печатный ASCII)
    KEY_BACKSPACE_DEL = 0x7f   // Backspace в Linux/xterm
};

#define SEARCH_EDIT 0   // вышли из Ctrl-R по Esc/стрелке -> редактируем дальше
#define SEARCH_RUN 1    // вышли по Enter -> сразу запускаем команду
#define SEARCH_CANCEL 2 // вышли по Ctrl-C -> вернули старую строку

typedef struct {
    int in_fd;
    int out_fd;
    const char *prompt;
    vector_t line;      // байты строки без '\0' (count = длина)
    size_t cursor;
    size_t hist_pos;    // history_count() = текущий черновик пользователя
    char *saved_draft;  // сохраненный черновик при листании истории вверх
    bool prev_tab;      // был ли прошлый символ Tab (для списка на второй Tab)
} editor_t;

static int set_termios(int fd, const struct termios *tio);
static int read_byte(int fd, unsigned char *out);
static bool byte_ready_soon(int fd, int timeout_ms);
static char *copy_line_text(const editor_t *ed);
static void redraw_line(const editor_t *ed);
static void set_line_text(editor_t *ed, const char *text);
static void move_cursor_left(int out_fd, size_t n);
static void move_cursor_right(int out_fd, size_t n);
static void insert_char(editor_t *ed, char ch);
static void delete_range(editor_t *ed, size_t start, size_t end);
static void delete_prev_word(editor_t *ed);
static void history_step(editor_t *ed, int delta);
static void handle_escape(editor_t *ed);
static void handle_tab(editor_t *ed);
static int handle_reverse_search(editor_t *ed);

char *line_editor_prompt(bool continuation) {
    if (continuation) {
        return xstrdup("> ");
    }
    vector_t cwd = vector_init(sizeof(char));
    vector_reserve(&cwd, 128);
    while (!getcwd(cwd.data, cwd.capacity)) {
        if (errno == EINTR) {
            continue;
        }
        if (errno != ERANGE) {
            vector_destroy(&cwd, nullptr);
            return xstrdup("mysh$ ");
        }
        vector_reserve(&cwd, xmul(cwd.capacity, 2));
    }
    cwd.count = strlen(cwd.data) + 1;
    string_append(&cwd, "$ ", 2);
    return vector_take(&cwd);
}

int line_editor_read_line(int in_fd, int out_fd, const char *prompt, vector_t *buffer) {
    struct termios original;
    if (tcgetattr(in_fd, &original) < 0) {
        if (prompt && !fd_write_all(out_fd, prompt, strlen(prompt))) {
            return INPUT_ERROR;
        }
        return input_read_line(in_fd, buffer);
    }

    // включаем raw mode: читаем по 1 байту (VMIN=1), без эха и без перехвата Ctrl-C/Ctrl-Z/Ctrl-S драйвером
    struct termios raw = original;
    raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
    raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (set_termios(in_fd, &raw) < 0) {
        if (prompt && !fd_write_all(out_fd, prompt, strlen(prompt))) {
            return INPUT_ERROR;
        }
        return input_read_line(in_fd, buffer);
    }

    // prompt печатаем строго ПОСЛЕ включения raw mode (иначе быстрый Ctrl-D в тестах прилетал в канонический режим)
    if (prompt && !fd_write_all(out_fd, prompt, strlen(prompt))) {
        int saved_errno = errno;
        (void)set_termios(in_fd, &original);
        errno = saved_errno;
        return INPUT_ERROR;
    }

    editor_t ed = {
        .in_fd = in_fd,
        .out_fd = out_fd,
        .prompt = prompt ? prompt : "",
        .line = vector_init(sizeof(char)),
        .cursor = 0,
        .hist_pos = history_count(),
        .saved_draft = nullptr,
        .prev_tab = false
    };
    int result = INPUT_EOF;

    while (true) {
        unsigned char ch = 0;
        int status = read_byte(in_fd, &ch);
        if (status == INPUT_INTERRUPTED) {
            (void)fd_write_all(out_fd, "^C\n", 3);
            result = INPUT_INTERRUPTED;
            break;
        }
        if (status == INPUT_ERROR) {
            result = INPUT_ERROR;
            break;
        }
        if (status == INPUT_EOF) {
            if (ed.line.count > 0) {
                string_append(buffer, ed.line.data, ed.line.count);
                result = INPUT_LINE;
            } else {
                result = INPUT_EOF;
            }
            break;
        }

        if (ch != KEY_TAB) {
            ed.prev_tab = false;
        }

        if (ch == KEY_ENTER_CR || ch == KEY_ENTER_LF) {
            if (!fd_write_all(out_fd, "\n", 1)) {
                result = INPUT_ERROR;
                break;
            }
            if (ed.line.count > 0) {
                string_append(buffer, ed.line.data, ed.line.count);
            }
            string_append(buffer, "\n", 1);
            result = INPUT_LINE;
            break;
        }
        if (ch == KEY_CTRL_C) {
            (void)fd_write_all(out_fd, "^C\n", 3);
            result = INPUT_INTERRUPTED;
            break;
        }
        if (ch == KEY_CTRL_D) {
            if (ed.line.count == 0) {
                result = INPUT_EOF;
                break;
            }
            continue;
        }
        if (ch == KEY_CTRL_BACKSLASH || ch == KEY_CTRL_Z) {
            continue;
        }
        if (ch == KEY_CTRL_A) {
            move_cursor_left(out_fd, ed.cursor);
            ed.cursor = 0;
            continue;
        }
        if (ch == KEY_CTRL_E) {
            move_cursor_right(out_fd, ed.line.count - ed.cursor);
            ed.cursor = ed.line.count;
            continue;
        }
        if (ch == KEY_CTRL_U) {
            delete_range(&ed, 0, ed.cursor);
            continue;
        }
        if (ch == KEY_CTRL_K) {
            delete_range(&ed, ed.cursor, ed.line.count);
            continue;
        }
        if (ch == KEY_CTRL_W) {
            delete_prev_word(&ed);
            continue;
        }
        if (ch == KEY_CTRL_L) {
            (void)fd_write_all(out_fd, "\x1b[2J\x1b[H", 7);
            redraw_line(&ed);
            continue;
        }
        if (ch == KEY_CTRL_R) {
            int outcome = handle_reverse_search(&ed);
            if (outcome == SEARCH_RUN) {
                if (!fd_write_all(out_fd, "\n", 1)) {
                    result = INPUT_ERROR;
                    break;
                }
                if (ed.line.count > 0) {
                    string_append(buffer, ed.line.data, ed.line.count);
                }
                string_append(buffer, "\n", 1);
                result = INPUT_LINE;
                break;
            }
            continue;
        }
        if (ch == KEY_TAB) {
            handle_tab(&ed);
            continue;
        }
        if (ch == KEY_BACKSPACE_DEL || ch == KEY_BACKSPACE_BS) {
            if (ed.cursor > 0) {
                delete_range(&ed, ed.cursor - 1, ed.cursor);
            }
            continue;
        }
        if (ch == KEY_ESC) {
            handle_escape(&ed);
            continue;
        }
        if (ch >= KEY_PRINTABLE_MIN && ch <= KEY_PRINTABLE_MAX) {
            insert_char(&ed, (char)ch);
        }
    }

    // всегда возвращаем исходный termios, иначе внешние программы получат сломанный терминал
    int saved_errno = errno;
    (void)set_termios(in_fd, &original);
    errno = saved_errno;
    free(ed.saved_draft);
    vector_destroy(&ed.line, nullptr);
    return result;
}

static int set_termios(int fd, const struct termios *tio) {
    int res;
    do {
        res = tcsetattr(fd, TCSADRAIN, tio);
    } while (res < 0 && errno == EINTR);
    return res;
}

static int read_byte(int fd, unsigned char *out) {
    while (true) {
        ssize_t n = read(fd, out, 1);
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
            return INPUT_EOF;
        }
        return INPUT_LINE;
    }
}

// проверяем через select, есть ли байт в ближайшие timeout_ms: отличает одиночный Esc от стрелок
static bool byte_ready_soon(int fd, int timeout_ms) {
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    struct timeval tv = {
        .tv_sec = timeout_ms / 1000,
        .tv_usec = (timeout_ms % 1000) * 1000
    };
    int res;
    do {
        res = select(fd + 1, &rfds, nullptr, nullptr, &tv);
    } while (res < 0 && errno == EINTR);
    return res > 0 && FD_ISSET(fd, &rfds);
}

static char *copy_line_text(const editor_t *ed) {
    char *copy = xmalloc(ed->line.count + 1, 1);
    if (ed->line.count) {
        memcpy(copy, ed->line.data, ed->line.count);
    }
    copy[ed->line.count] = '\0';
    return copy;
}

static void redraw_line(const editor_t *ed) {
    vector_t frame = vector_init(sizeof(char));
    string_append(&frame, "\r", 1);
    string_append(&frame, ed->prompt, strlen(ed->prompt));
    if (ed->line.count > 0) {
        string_append(&frame, ed->line.data, ed->line.count);
    }
    string_append(&frame, "\x1b[K", 3);
    if (ed->line.count > ed->cursor) {
        char move[32];
        int n = snprintf(move, sizeof(move), "\x1b[%zuD", ed->line.count - ed->cursor);
        if (n > 0) {
            string_append(&frame, move, (size_t)n);
        }
    }
    (void)fd_write_all(ed->out_fd, frame.data, frame.count - 1);
    vector_destroy(&frame, nullptr);
}

static void set_line_text(editor_t *ed, const char *text) {
    size_t len = text ? strlen(text) : 0;
    ed->line.count = 0;
    if (len > 0) {
        vector_reserve(&ed->line, len);
        memcpy(ed->line.data, text, len);
        ed->line.count = len;
    }
    ed->cursor = len;
}

static void move_cursor_left(int out_fd, size_t n) {
    // при n == 0 выходим, иначе терминал трактует "\x1b[0D" как сдвиг на 1
    if (n == 0) {
        return;
    }
    char move[32];
    int len = snprintf(move, sizeof(move), "\x1b[%zuD", n);
    if (len > 0) {
        (void)fd_write_all(out_fd, move, (size_t)len);
    }
}

static void move_cursor_right(int out_fd, size_t n) {
    if (n == 0) {
        return;
    }
    char move[32];
    int len = snprintf(move, sizeof(move), "\x1b[%zuC", n);
    if (len > 0) {
        (void)fd_write_all(out_fd, move, (size_t)len);
    }
}

static void insert_char(editor_t *ed, char ch) {
    vector_reserve(&ed->line, ed->line.count + 1);
    char *buf = ed->line.data;
    size_t tail = ed->line.count - ed->cursor;
    if (tail > 0) {
        memmove(&buf[ed->cursor + 1], &buf[ed->cursor], tail);
    }
    buf[ed->cursor] = ch;
    ed->line.count++;
    ed->cursor++;
    if (tail == 0) {
        (void)fd_write_all(ed->out_fd, &ch, 1);
    } else {
        (void)fd_write_all(ed->out_fd, &buf[ed->cursor - 1], tail + 1);
        move_cursor_left(ed->out_fd, tail);
    }
}

static void delete_range(editor_t *ed, size_t start, size_t end) {
    if (start >= end || end > ed->line.count) {
        return;
    }
    char *buf = ed->line.data;
    size_t move_left = ed->cursor - start;
    size_t tail = ed->line.count - end;
    if (tail > 0) {
        memmove(&buf[start], &buf[end], tail);
    }
    ed->line.count -= (end - start);
    ed->cursor = start;
    if (move_left == 1 && tail == 0) {
        // быстрый Backspace в конце строки: назад, пробел, назад
        (void)fd_write_all(ed->out_fd, "\b \b", 3);
        return;
    }
    move_cursor_left(ed->out_fd, move_left);
    if (tail > 0) {
        (void)fd_write_all(ed->out_fd, &buf[start], tail);
    }
    (void)fd_write_all(ed->out_fd, "\x1b[K", 3);
    move_cursor_left(ed->out_fd, tail);
}

static void delete_prev_word(editor_t *ed) {
    if (ed->cursor == 0) {
        return;
    }
    char *buf = ed->line.data;
    size_t start = ed->cursor;
    while (start > 0 && (buf[start - 1] == ' ' || buf[start - 1] == '\t')) {
        start--;
    }
    while (start > 0 && buf[start - 1] != ' ' && buf[start - 1] != '\t') {
        start--;
    }
    delete_range(ed, start, ed->cursor);
}

static void history_step(editor_t *ed, int delta) {
    size_t total = history_count();
    if (total == 0) {
        return;
    }
    if (delta < 0) {
        if (ed->hist_pos == 0) {
            return;
        }
        if (ed->hist_pos == total) {
            free(ed->saved_draft);
            ed->saved_draft = copy_line_text(ed);
        }
        ed->hist_pos--;
        set_line_text(ed, history_get(ed->hist_pos));
        redraw_line(ed);
    } else if (delta > 0) {
        if (ed->hist_pos >= total) {
            return;
        }
        ed->hist_pos++;
        if (ed->hist_pos == total) {
            set_line_text(ed, ed->saved_draft ? ed->saved_draft : "");
        } else {
            set_line_text(ed, history_get(ed->hist_pos));
        }
        redraw_line(ed);
    }
}

static void handle_escape(editor_t *ed) {
    if (!byte_ready_soon(ed->in_fd, 50)) {
        return;
    }
    unsigned char seq1 = 0;
    if (read_byte(ed->in_fd, &seq1) != INPUT_LINE) {
        return;
    }
    // поддерживаем стандартные CSI ('[') и SS3 ('O' в некоторых режимах xterm)
    if (seq1 != '[' && seq1 != 'O') {
        return;
    }
    unsigned char seq2 = 0;
    if (read_byte(ed->in_fd, &seq2) != INPUT_LINE) {
        return;
    }
    if (seq2 == 'A') {
        history_step(ed, -1);
        return;
    }
    if (seq2 == 'B') {
        history_step(ed, 1);
        return;
    }
    if (seq2 == 'D') {
        if (ed->cursor > 0) {
            ed->cursor--;
            (void)fd_write_all(ed->out_fd, "\x1b[D", 3);
        }
        return;
    }
    if (seq2 == 'C') {
        if (ed->cursor < ed->line.count) {
            ed->cursor++;
            (void)fd_write_all(ed->out_fd, "\x1b[C", 3);
        }
        return;
    }
    if (seq2 == 'H') {
        move_cursor_left(ed->out_fd, ed->cursor);
        ed->cursor = 0;
        return;
    }
    if (seq2 == 'F') {
        move_cursor_right(ed->out_fd, ed->line.count - ed->cursor);
        ed->cursor = ed->line.count;
        return;
    }
    if (seq1 == '[' && seq2 >= '0' && seq2 <= '9') {
        unsigned char code = seq2;
        unsigned char final = 0;
        // дочитываем до финального байта CSI (0x40..0x7e), чтобы хвост неизвестных клавиш не печатался в строку
        while (read_byte(ed->in_fd, &final) == INPUT_LINE) {
            if (final >= 0x40 && final <= 0x7e) {
                break;
            }
        }
        if (final == '~') {
            if (code == '3') {
                delete_range(ed, ed->cursor, ed->cursor + 1);
            } else if (code == '1' || code == '7') {
                move_cursor_left(ed->out_fd, ed->cursor);
                ed->cursor = 0;
            } else if (code == '4' || code == '8') {
                move_cursor_right(ed->out_fd, ed->line.count - ed->cursor);
                ed->cursor = ed->line.count;
            }
        }
    }
}

static void replace_word_range(editor_t *ed, size_t start, size_t end, const char *replacement, char suffix) {
    size_t base_len = strlen(replacement);
    size_t rep_len = base_len + (suffix ? 1 : 0);
    size_t old_len = end - start;
    size_t tail_len = ed->line.count - end;
    size_t new_total = start + rep_len + tail_len;
    vector_reserve(&ed->line, new_total);
    char *buf = ed->line.data;
    if (tail_len > 0 && rep_len != old_len) {
        memmove(&buf[start + rep_len], &buf[end], tail_len);
    }
    memcpy(&buf[start], replacement, base_len);
    if (suffix) {
        buf[start + base_len] = suffix;
    }
    ed->line.count = new_total;
    ed->cursor = start + rep_len;
    redraw_line(ed);
}

static void handle_tab(editor_t *ed) {
    char *snapshot = copy_line_text(ed);

    completion_result_t res = completion_find(snapshot, ed->cursor);
    free(snapshot);

    if (res.items.count == 0) {
        completion_free(&res);
        ed->prev_tab = false;
        return;
    }

    const completion_item_t *items = res.items.data;
    if (res.items.count == 1) {
        char suffix = items[0].is_dir ? '/' : ' ';
        replace_word_range(ed, res.word_start, ed->cursor, items[0].text, suffix);
        ed->prev_tab = false;
        completion_free(&res);
        return;
    }

    size_t cur_len = ed->cursor - res.word_start;
    size_t lcp_len = res.common_prefix ? strlen(res.common_prefix) : 0;
    if (lcp_len > cur_len) {
        // несколько совпадений: сначала дописываем общий префикс
        replace_word_range(ed, res.word_start, ed->cursor, res.common_prefix, '\0');
        ed->prev_tab = true;
    } else if (ed->prev_tab) {
        // второй Tab подряд без удлинения: печатаем все варианты и перерисовываем строку
        vector_t listing = vector_init(sizeof(char));
        string_append(&listing, "\n", 1);
        for (size_t i = 0; i < res.items.count; ++i) {
            if (i > 0) {
                string_append(&listing, "  ", 2);
            }
            string_append(&listing, items[i].display, strlen(items[i].display));
            if (items[i].is_dir) {
                string_append(&listing, "/", 1);
            }
        }
        string_append(&listing, "\n", 1);
        (void)fd_write_all(ed->out_fd, listing.data, listing.count - 1);
        vector_destroy(&listing, nullptr);
        redraw_line(ed);
        ed->prev_tab = false;
    } else {
        ed->prev_tab = true;
    }
    completion_free(&res);
}

static void redraw_search(int out_fd, const char *query, ssize_t match_idx) {
    const char *matched = match_idx >= 0 ? history_get((size_t)match_idx) : "";
    vector_t frame = vector_init(sizeof(char));
    string_append(&frame, "\r(reverse-i-search)'", 20);
    string_append(&frame, query, strlen(query));
    string_append(&frame, "': ", 3);
    if (matched) {
        string_append(&frame, matched, strlen(matched));
    }
    string_append(&frame, "\x1b[K", 3);
    (void)fd_write_all(out_fd, frame.data, frame.count - 1);
    vector_destroy(&frame, nullptr);
}

static int handle_reverse_search(editor_t *ed) {
    char *saved_line = copy_line_text(ed);
    size_t saved_cursor = ed->cursor;

    vector_t query = vector_init(sizeof(char));
    string_append(&query, "", 0);
    ssize_t match_idx = history_count() > 0 ? (ssize_t)(history_count() - 1) : -1;
    redraw_search(ed->out_fd, query.data, match_idx);

    int outcome = SEARCH_CANCEL;
    while (true) {
        unsigned char ch = 0;
        int status = read_byte(ed->in_fd, &ch);
        if (status != INPUT_LINE || ch == KEY_CTRL_C) {
            set_line_text(ed, saved_line);
            ed->cursor = saved_cursor;
            redraw_line(ed);
            outcome = SEARCH_CANCEL;
            break;
        }
        if (ch == KEY_ENTER_CR || ch == KEY_ENTER_LF) {
            if (match_idx >= 0) {
                set_line_text(ed, history_get((size_t)match_idx));
            }
            redraw_line(ed);
            outcome = SEARCH_RUN;
            break;
        }
        if (ch == KEY_ESC) {
            if (match_idx >= 0) {
                set_line_text(ed, history_get((size_t)match_idx));
            }
            if (byte_ready_soon(ed->in_fd, 25)) {
                unsigned char s1 = 0;
                unsigned char s2 = 0;
                if (read_byte(ed->in_fd, &s1) == INPUT_LINE &&
                    (s1 == '[' || s1 == 'O') &&
                    read_byte(ed->in_fd, &s2) == INPUT_LINE) {
                    if (s2 == 'D' && ed->cursor > 0) {
                        ed->cursor--;
                    } else if (s2 == 'C' && ed->cursor < ed->line.count) {
                        ed->cursor++;
                    }
                }
            }
            redraw_line(ed);
            outcome = SEARCH_EDIT;
            break;
        }
        if (ch == KEY_CTRL_R) {
            // повторный Ctrl-R ищет более старое совпадение выше в истории
            if (match_idx > 0) {
                ssize_t earlier = history_search_backward(query.data, (size_t)(match_idx - 1));
                if (earlier >= 0) {
                    match_idx = earlier;
                }
            }
            redraw_search(ed->out_fd, query.data, match_idx);
            continue;
        }
        if (ch == KEY_BACKSPACE_DEL || ch == KEY_BACKSPACE_BS) {
            if (query.count > 1) {
                ((char *)query.data)[query.count - 2] = '\0';
                query.count--;
                if (history_count() > 0) {
                    match_idx = history_search_backward(query.data, history_count() - 1);
                } else {
                    match_idx = -1;
                }
            }
            redraw_search(ed->out_fd, query.data, match_idx);
            continue;
        }
        if (ch >= KEY_PRINTABLE_MIN && ch <= KEY_PRINTABLE_MAX) {
            char c = (char)ch;
            string_append(&query, &c, 1);
            if (history_count() > 0) {
                size_t start = match_idx >= 0 ? (size_t)match_idx : history_count() - 1;
                match_idx = history_search_backward(query.data, start);
            } else {
                match_idx = -1;
            }
            redraw_search(ed->out_fd, query.data, match_idx);
        }
    }

    free(saved_line);
    vector_destroy(&query, nullptr);
    return outcome;
}
