#include "nano_c3.h"

typedef struct nano_state {
    rawfs_c3_t *fs;
    char        path[128];
    char        buf[NANO_C3_BUF_MAX];
    char        cut_line[256];
    bool        has_cut;
    size_t      len;
    size_t      cursor;
    bool        dirty;
    char        status[96];
} nano_state_t;

static void nano_set_status(nano_state_t *st, const char *msg) {
    elib_strncpy(st->status, msg, sizeof(st->status) - 1u);
    st->status[sizeof(st->status) - 1u] = '\0';
}

static size_t nano_line_start(const nano_state_t *st, size_t pos) {
    while (pos > 0u && st->buf[pos - 1u] != '\n') {
        pos--;
    }
    return pos;
}

static size_t nano_line_end(const nano_state_t *st, size_t pos) {
    while (pos < st->len && st->buf[pos] != '\n') {
        pos++;
    }
    return pos;
}

static void nano_row_col(const nano_state_t *st, size_t pos, size_t *out_row, size_t *out_col) {
    size_t row = 0u;
    size_t col = 0u;
    for (size_t i = 0u; i < pos && i < st->len; i++) {
        if (st->buf[i] == '\n') {
            row++;
            col = 0u;
        } else {
            col++;
        }
    }
    if (out_row) {
        *out_row = row;
    }
    if (out_col) {
        *out_col = col;
    }
}

static size_t nano_pos_from_row_col(const nano_state_t *st, size_t target_row, size_t target_col) {
    size_t row = 0u;
    size_t i = 0u;
    while (i < st->len && row < target_row) {
        if (st->buf[i] == '\n') {
            row++;
        }
        i++;
    }
    size_t col = 0u;
    while (i < st->len && st->buf[i] != '\n' && col < target_col) {
        i++;
        col++;
    }
    return i;
}

static void nano_redraw(nano_state_t *st) {
    elib_puts("\x1b[2J\x1b[H");
    elib_printf(" ELIB NANO  |  File: %s%s\n", st->path, st->dirty ? " [modified]" : "");
    elib_puts("------------------------------------------------------------\n");

    for (size_t i = 0u; i < st->len; i++) {
        if (i == st->cursor) {
            elib_puts("\x1b[7m");
        }
        if (st->buf[i] == '\n') {
            if (i == st->cursor) {
                elib_putc(' ');
                elib_puts("\x1b[27m");
            }
            elib_putc('\n');
        } else {
            elib_putc(st->buf[i]);
            if (i == st->cursor) {
                elib_puts("\x1b[27m");
            }
        }
    }
    if (st->cursor == st->len) {
        elib_puts("\x1b[7m \x1b[27m");
    }

    elib_puts("\n------------------------------------------------------------\n");
    if (st->status[0] != '\0') {
        elib_printf("[%s]\n", st->status);
    }
    elib_puts("^O Save   ^K Cut Line   ^U Paste Line   ^X Exit\n");
}

static int nano_load(nano_state_t *st) {
    rawfs_c3_file_t f;
    st->len = 0u;
    st->cursor = 0u;
    st->dirty = false;
    elib_memset(st->buf, 0, sizeof(st->buf));

    int fd = rawfs_c3_open(st->fs, &f, st->path, ELIB_O_RDONLY);
    if (fd < 0) {
        nano_set_status(st, "New buffer (will create on ^O)");
        return 0;
    }

    elib_ssize_t n = elib_read(fd, st->buf, NANO_C3_BUF_MAX - 1u);
    (void)elib_close(fd);
    if (n > 0) {
        st->len = (size_t)n;
        st->cursor = st->len;
        st->buf[st->len] = '\0';
        elib_snprintf(st->status, sizeof(st->status), "Loaded %d bytes", (int)n);
    } else {
        nano_set_status(st, "Empty file");
    }
    return 0;
}

static int nano_save(nano_state_t *st) {
    rawfs_c3_file_t f;
    int fd = rawfs_c3_open(st->fs, &f, st->path, ELIB_O_CREAT | ELIB_O_WRONLY | ELIB_O_TRUNC);
    if (fd < 0) {
        elib_snprintf(st->status, sizeof(st->status), "Save failed: errno=%d", elib_errno());
        return -1;
    }
    elib_ssize_t w = elib_write(fd, st->buf, st->len);
    int crc = elib_close(fd);
    if (w < 0 || crc < 0) {
        elib_snprintf(st->status, sizeof(st->status), "Write failed: errno=%d", elib_errno());
        return -1;
    }
    st->dirty = false;
    elib_snprintf(st->status, sizeof(st->status), "Wrote %d bytes to %s", (int)w, st->path);
    return 0;
}

static void nano_insert_char(nano_state_t *st, char ch) {
    if (st->len + 1u >= NANO_C3_BUF_MAX) {
        nano_set_status(st, "Buffer full");
        return;
    }
    elib_memmove(&st->buf[st->cursor + 1u], &st->buf[st->cursor], st->len - st->cursor);
    st->buf[st->cursor] = ch;
    st->len++;
    st->cursor++;
    st->buf[st->len] = '\0';
    st->dirty = true;
}

static void nano_backspace(nano_state_t *st) {
    if (st->cursor == 0u || st->len == 0u) {
        return;
    }
    elib_memmove(&st->buf[st->cursor - 1u], &st->buf[st->cursor], st->len - st->cursor);
    st->len--;
    st->cursor--;
    st->buf[st->len] = '\0';
    st->dirty = true;
}

static void nano_cut_line(nano_state_t *st) {
    if (st->len == 0u) {
        return;
    }
    size_t start = nano_line_start(st, st->cursor);
    size_t end   = nano_line_end(st, st->cursor);
    size_t cut_end = (end < st->len && st->buf[end] == '\n') ? (end + 1u) : end;
    size_t cut_len = cut_end - start;

    if (cut_len >= sizeof(st->cut_line)) {
        cut_len = sizeof(st->cut_line) - 1u;
    }
    elib_memcpy(st->cut_line, &st->buf[start], cut_len);
    st->cut_line[cut_len] = '\0';
    st->has_cut = true;

    elib_memmove(&st->buf[start], &st->buf[cut_end], st->len - cut_end);
    st->len -= cut_len;
    st->buf[st->len] = '\0';
    st->cursor = (start <= st->len) ? start : st->len;
    st->dirty = true;
    nano_set_status(st, "Cut 1 line");
}

static void nano_paste_line(nano_state_t *st) {
    if (!st->has_cut) {
        nano_set_status(st, "Cut buffer empty");
        return;
    }
    size_t clen = elib_strlen(st->cut_line);
    if (st->len + clen >= NANO_C3_BUF_MAX) {
        nano_set_status(st, "Not enough space to paste");
        return;
    }
    size_t start = nano_line_start(st, st->cursor);
    elib_memmove(&st->buf[start + clen], &st->buf[start], st->len - start);
    elib_memcpy(&st->buf[start], st->cut_line, clen);
    st->len += clen;
    st->buf[st->len] = '\0';
    st->cursor = start + clen;
    st->dirty = true;
    nano_set_status(st, "Pasted line");
}

int nano_c3_edit_file(rawfs_c3_t *fs, const char *path) {
    nano_state_t st;
    if (!fs || !fs->mounted || !path || path[0] == '\0') {
        elib_set_errno(ELIB_EINVAL);
        return -1;
    }

    elib_memset(&st, 0, sizeof(st));
    st.fs = fs;
    elib_strncpy(st.path, path, sizeof(st.path) - 1u);
    nano_load(&st);

    for (;;) {
        nano_redraw(&st);
        char ch = elib_getc();

        if (ch == 0x18) { /* Ctrl+X */
            if (st.dirty) {
                elib_puts("Save modified buffer before exit? (y/n): ");
                char ans = elib_getc();
                elib_putc(ans);
                elib_putc('\n');
                if (ans == 'y' || ans == 'Y') {
                    (void)nano_save(&st);
                }
            }
            elib_puts("\x1b[2J\x1b[H");
            return 0;
        } else if (ch == 0x0F) { /* Ctrl+O */
            (void)nano_save(&st);
        } else if (ch == 0x0B) { /* Ctrl+K */
            nano_cut_line(&st);
        } else if (ch == 0x15) { /* Ctrl+U */
            nano_paste_line(&st);
        } else if (ch == 0x02) { /* Ctrl+B */
            if (st.cursor > 0u) st.cursor--;
        } else if (ch == 0x06) { /* Ctrl+F */
            if (st.cursor < st.len) st.cursor++;
        } else if (ch == 0x08 || ch == 0x7F) { /* Backspace */
            nano_backspace(&st);
        } else if (ch == '\r' || ch == '\n') {
            nano_insert_char(&st, '\n');
        } else if (ch == 0x1B) { /* ESC sequence */
            int c1 = elib_getc_nonblock();
            if (c1 == '[') {
                int c2 = elib_getc_nonblock();
                size_t r = 0u, c = 0u;
                nano_row_col(&st, st.cursor, &r, &c);
                if (c2 == 'A' && r > 0u) {
                    st.cursor = nano_pos_from_row_col(&st, r - 1u, c);
                } else if (c2 == 'B') {
                    st.cursor = nano_pos_from_row_col(&st, r + 1u, c);
                } else if (c2 == 'C' && st.cursor < st.len) {
                    st.cursor++;
                } else if (c2 == 'D' && st.cursor > 0u) {
                    st.cursor--;
                }
            }
        } else if ((uint8_t)ch >= 0x20u && (uint8_t)ch < 0x7Fu) {
            nano_insert_char(&st, ch);
        }
    }
}
