/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/console.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define READ_CHUNK 16384
/* Per wake-up, so one busy program cannot hold up the keyboard. */
#define READ_BUDGET (READ_CHUNK * 16)
#define WHEEL_NOTCH 120
#define WHEEL_LINES 3

/* Room for one change number per row. The numbers kept do not matter: a
 * resize marks everything. */
static int alloc_rows(struct tb_console *c, int rows) {
    if (rows <= c->row_cap) {
        return 0;
    }
    uint64_t *next = calloc((size_t)rows, sizeof(*next));
    if (next == NULL) {
        return -1;
    }
    free(c->row_serial);
    c->row_serial = next;
    c->row_cap = rows;
    return 0;
}

int tb_console_open(struct tb_console *c, const struct tb_console_config *cfg,
    char *err, size_t errlen) {
    memset(c, 0, sizeof(*c));
    c->pty.master = -1;
    if (tam_vte_term_init(&c->term, cfg->cols, cfg->rows) < 0) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    tam_vte_term_set_identity(&c->term, "tam-balm", TB_VERSION);
    if (alloc_rows(c, cfg->rows) < 0) {
        snprintf(err, errlen, "out of memory");
        tb_console_close(c);
        return -1;
    }
    c->serial = c->all_serial = 1;
    tam_vte_compose_init(&c->compose);
    if (cfg->socket_path != NULL) {
        setenv("TAM_BALM_SOCKET", cfg->socket_path, 1);
    } else {
        unsetenv("TAM_BALM_SOCKET");
    }
    int spawned = tam_vte_pty_spawn(&c->pty, "tam-balm", cfg->argv, NULL,
        cfg->cols, cfg->rows, cfg->width, cfg->height, err, errlen);
    unsetenv("TAM_BALM_SOCKET");
    if (spawned < 0) {
        c->pty.master = -1;
        tb_console_close(c);
        return -1;
    }
    return 0;
}

void tb_console_hangup(struct tb_console *c) {
    tam_vte_pty_close(&c->pty);
    c->pty.master = -1;
}

void tb_console_close(struct tb_console *c) {
    tam_vte_pty_close(&c->pty); /* does nothing at -1 */
    if (c->term.cells != NULL) {
        tam_vte_term_free(&c->term);
    }
    free(c->row_serial);
    free(c->sel_text);
    memset(c, 0, sizeof(*c));
    c->pty.master = -1;
}

void tb_console_resize(struct tb_console *c, int cols, int rows, int width,
    int height) {
    if (cols == c->term.cols && rows == c->term.rows) {
        return;
    }
    if (alloc_rows(c, rows) < 0 ||
        tam_vte_term_resize(&c->term, cols, rows) != 0) {
        return;
    }
    /* Lines may have been cut differently. */
    (void)tb_console_unmark(c);
    c->pressed = false;
    c->all_serial = ++c->serial;
    tam_vte_pty_resize(&c->pty, cols, rows, width, height);
}

/* Requests the terminal records for its owner. We have no clipboard or
 * notifications yet, so take them off the queue. */
static void drop_requests(struct tb_console *c) {
    if (c->term.osc52_write_pending) {
        tam_vte_term_osc52_clear_write(&c->term);
    }
    c->term.osc52_read_pending = false;
    if (c->term.notify.pending) {
        tam_vte_term_notify_clear(&c->term);
    }
}

static void redraw(struct tb_console *c) {
    c->all_serial = ++c->serial;
}

bool tb_console_unmark(struct tb_console *c) {
    bool was = c->sel.active;
    tam_vte_sel_clear(&c->sel);
    free(c->sel_text);
    c->sel_text = NULL;
    if (was) {
        redraw(c);
    }
    return was;
}

/* Keep what is under the mark, to compare with after the program writes. */
static void remember(struct tb_console *c) {
    free(c->sel_text);
    c->sel_text = tam_vte_sel_extract(&c->term, &c->sel, NULL);
}

/* A mark stays on lines that scroll away. When the text under it is no longer
 * what was marked, because it was written over, the screen was cleared or the
 * oldest lines were dropped, the mark would be wrong: take it away. */
static void check_mark(struct tb_console *c) {
    if (!c->sel.active) {
        return;
    }
    char *now = tam_vte_sel_extract(&c->term, &c->sel, NULL);
    if (now == NULL || c->sel_text == NULL || strcmp(now, c->sel_text) != 0) {
        (void)tb_console_unmark(c);
        c->pressed = false;
    }
    free(now);
}

/* The line, counted from the oldest kept, shown in row y of the screen. */
static int line_of(const struct tb_console *c, int y) {
    const struct tam_vte_term *t = &c->term;
    return t->alt_screen ? y : t->sb_len - t->view_offset + y;
}

bool tb_console_press(struct tb_console *c, int x, int y,
    enum tam_vte_sel_kind kind) {
    bool changed = tb_console_unmark(c);
    c->pressed = true;
    c->press_x = x;
    c->press_y = line_of(c, y);
    if (kind != TAM_VTE_SEL_CHAR) {
        tam_vte_sel_start(&c->sel, &c->term, x, c->press_y, kind);
        remember(c);
        redraw(c);
        changed = true;
    }
    return changed;
}

bool tb_console_drag(struct tb_console *c, int x, int y) {
    if (!c->pressed) {
        return false;
    }
    int line = line_of(c, y);
    if (!c->sel.active) {
        if (x == c->press_x && line == c->press_y) {
            return false;
        }
        tam_vte_sel_start(&c->sel, &c->term, c->press_x, c->press_y,
            TAM_VTE_SEL_CHAR);
    } else if (x == c->sel.bx && line == c->sel.by) {
        return false;
    }
    tam_vte_sel_update(&c->sel, &c->term, x, line);
    remember(c);
    redraw(c);
    return true;
}

char *tb_console_release(struct tb_console *c) {
    if (!c->pressed) {
        return NULL;
    }
    c->pressed = false;
    tam_vte_sel_end(&c->sel);
    size_t len = 0;
    char *text = tam_vte_sel_extract(&c->term, &c->sel, &len);
    if (len == 0) {
        free(text);
        return NULL;
    }
    return text;
}

bool tb_console_read(struct tb_console *c) {
    char buf[READ_CHUNK];
    size_t total = 0;
    while (!c->closed && total < READ_BUDGET) {
        ssize_t n = read(c->pty.master, buf, sizeof(buf));
        if (n > 0) {
            tam_vte_term_feed(&c->term, buf, (size_t)n);
            total += (size_t)n;
            /* Answer each chunk: the reply buffer is small. */
            if (c->term.reply_len > 0) {
                (void)tam_vte_pty_queue(&c->pty, c->term.reply,
                    c->term.reply_len);
                c->term.reply_len = 0;
            }
            drop_requests(c);
            check_mark(c);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            break;
        } else {
            /* EIO is how Linux says the last program has gone. */
            c->closed = true;
        }
    }
    return total > 0;
}

int tb_console_flush(struct tb_console *c) {
    return tam_vte_pty_flush(&c->pty);
}

static struct tam_vte_key_modes key_modes(const struct tb_console *c,
    const struct tam_vte_kbd *kbd) {
    return (struct tam_vte_key_modes){
        .app_cursor = c->term.app_cursor,
        .app_keypad = c->term.app_keypad,
        .num_lock = kbd->num,
        .caps_lock = kbd->caps,
        .kitty_flags = tam_vte_term_kitty_kbd_flags(&c->term),
        .layout = kbd->layout,
    };
}

/* Dead keys and Compose. Returns true when the key was used up. */
static bool compose_key(struct tb_console *c, uint32_t code, unsigned mods,
    const struct tam_vte_key_modes *modes) {
    uint32_t cp = 0;
    if ((mods & (TAM_VTE_MOD_CTRL | TAM_VTE_MOD_ALT | TAM_VTE_MOD_META)) !=
            0 || tam_vte_key_is_modifier(code)) {
        return false;
    }
    if (code == TAM_VTE_KEY_COMPOSE) {
        (void)tam_vte_compose_feed(&c->compose, TAM_VTE_COMPOSE_START, &cp);
        return true;
    }
    if (!tam_vte_compose_active(&c->compose) &&
        (tam_vte_key_char(code, mods, modes) & TAM_VTE_KEY_DEAD_BIT) == 0) {
        return false;
    }
    if (code == TAM_VTE_KEY_ESC) {
        tam_vte_compose_reset(&c->compose);
        return true;
    }
    uint32_t sym = tam_vte_key_char(code, mods, modes);
    if (sym == 0) {
        return false;
    }
    enum tam_vte_compose_status st =
        tam_vte_compose_feed(&c->compose, sym, &cp);
    if (st == TAM_VTE_COMPOSE_CANCELLED) {
        /* No rule takes this key: treat it as the start of something new. */
        st = tam_vte_compose_feed(&c->compose, sym, &cp);
    }
    if (st == TAM_VTE_COMPOSE_DONE) {
        char seq[TAM_VTE_KEY_SEQ_MAX];
        size_t n = tam_vte_key_encode_text(cp, seq);
        if (n > 0) {
            (void)tam_vte_pty_queue(&c->pty, seq, n);
        }
    }
    return st == TAM_VTE_COMPOSE_DONE || st == TAM_VTE_COMPOSE_PENDING;
}

/* Is what has scrolled off ours to show? A program with the whole screen,
 * or one that asks for the mouse, does its own scrolling. */
static bool can_scroll(const struct tb_console *c) {
    return !c->term.alt_screen && c->term.mouse_mode == TAM_VTE_MOUSE_NONE;
}

/* Returns true when the view moved. */
static bool scroll(struct tb_console *c, int lines) {
    int was = c->term.view_offset;
    tam_vte_term_scroll_view(&c->term, lines);
    return c->term.view_offset != was;
}

bool tb_console_markable(const struct tb_console *c) {
    return can_scroll(c);
}

/* Queue text in paste brackets, all of it or none. */
static bool queue_bracketed(struct tb_console *c, const char *text,
    size_t len) {
    char *out = malloc(len + 12);
    if (out == NULL) {
        return false;
    }
    memcpy(out, "\033[200~", 6);
    /* As in tam-last: nothing in the text may end the brackets early. */
    for (size_t i = 0; i < len; i++) {
        out[6 + i] = text[i] == '\033' ? ' ' : text[i];
    }
    memcpy(out + 6 + len, "\033[201~", 6);
    bool queued = tam_vte_pty_queue(&c->pty, out, len + 12) == 0;
    free(out);
    return queued;
}

bool tb_console_paste(struct tb_console *c, const char *text) {
    size_t len = strlen(text);
    bool scrolled = c->term.view_offset != 0;
    if (len == 0) {
        return false;
    }
    tam_vte_term_reset_view(&c->term);
    if (c->term.bracketed_paste) {
        (void)queue_bracketed(c, text, len);
    } else {
        (void)tam_vte_pty_queue(&c->pty, text, len);
    }
    return scrolled;
}

/* Programs that ask for a password hide what is typed but still take it a
 * line at a time. A shell's prompt or an editor turns both off. */
static bool asks_password(const struct tb_console *c) {
    struct termios t;
    return tcgetattr(c->pty.master, &t) == 0 && (t.c_lflag & ECHO) == 0 &&
        (t.c_lflag & ICANON) != 0;
}

/* As in tam-last: C0, DEL and C1 could act as keys, such as Enter. */
static bool has_control(const char *text, size_t len) {
    const unsigned char *p = (const unsigned char *)text;
    for (size_t i = 0; i < len; i++) {
        if (p[i] < 0x20 || p[i] == 0x7f || (p[i] == 0xc2 && i + 1 < len &&
                p[i + 1] >= 0x80 && p[i + 1] <= 0x9f)) {
            return true;
        }
    }
    return false;
}

enum tb_insert tb_console_insert(struct tb_console *c, const char *text,
    size_t len) {
    if (asks_password(c)) {
        return TB_INSERT_PASSWORD;
    }
    bool paste = has_control(text, len);
    if (paste && !c->term.bracketed_paste) {
        return TB_INSERT_WOULD_RUN;
    }
    if (paste ? !queue_bracketed(c, text, len) :
            tam_vte_pty_queue(&c->pty, text, len) != 0) {
        return TB_INSERT_FULL;
    }
    /* As typing does. */
    tam_vte_compose_reset(&c->compose);
    tam_vte_term_reset_view(&c->term);
    (void)tb_console_unmark(c);
    c->pressed = false;
    return TB_INSERT_DONE;
}

int tb_console_notches(struct tb_console *c, int v120) {
    c->notch_rest += v120;
    int notches = c->notch_rest / WHEEL_NOTCH;
    c->notch_rest -= notches * WHEEL_NOTCH;
    return notches;
}

bool tb_console_mouse(struct tb_console *c, const struct tb_mouse_event *e) {
    char seq[TB_MOUSE_SEQ_MAX];
    size_t n = tb_mouse_encode(&c->term, e, seq);
    if (n == 0) {
        return false;
    }
    /* The cells the program hears of are those of the bottom screen. */
    bool scrolled = e->kind == TB_MOUSE_PRESS && c->term.view_offset != 0;
    if (scrolled) {
        tam_vte_term_reset_view(&c->term);
    }
    (void)tam_vte_pty_queue(&c->pty, seq, n);
    return scrolled;
}

bool tb_console_wheel(struct tb_console *c, int v120) {
    if (!can_scroll(c)) {
        c->wheel_rest = 0;
        return false;
    }
    /* A fine wheel reports less than a notch at a time. */
    c->wheel_rest -= v120 * WHEEL_LINES;
    int lines = c->wheel_rest / WHEEL_NOTCH;
    c->wheel_rest -= lines * WHEEL_NOTCH;
    return lines != 0 && scroll(c, lines);
}

bool tb_console_scroll(struct tb_console *c, int lines) {
    if (!can_scroll(c) || lines == 0) {
        return false;
    }
    return scroll(c, lines);
}

bool tb_console_key(struct tb_console *c, const struct tam_vte_kbd *kbd,
    uint32_t code, enum tam_vte_key_event ev) {
    struct tam_vte_key_modes modes = key_modes(c, kbd);
    unsigned mods = tam_vte_kbd_mods(kbd);
    bool scrolled = c->term.view_offset != 0;
    bool marked = false;
    if ((code == TAM_VTE_KEY_PAGEUP || code == TAM_VTE_KEY_PAGEDOWN) &&
        (mods == 0 || mods == TAM_VTE_MOD_SHIFT) && can_scroll(c)) {
        /* Half a screen, as in tam-last. The release is ours too. */
        int page = c->term.rows / 2 > 0 ? c->term.rows / 2 : 1;
        return ev != TAM_VTE_KEY_RELEASE &&
            scroll(c, code == TAM_VTE_KEY_PAGEUP ? page : -page);
    }
    if (ev == TAM_VTE_KEY_RELEASE) {
        if ((modes.kitty_flags & TAM_VTE_KITTY_EVENTS) == 0) {
            return false;
        }
    } else {
        if (!tam_vte_key_is_modifier(code)) {
            tam_vte_term_reset_view(&c->term);
            /* Typing takes the mark away. */
            marked = tb_console_unmark(c);
            c->pressed = false;
        }
        if (ev == TAM_VTE_KEY_PRESS && compose_key(c, code, mods, &modes)) {
            return scrolled || marked;
        }
    }
    char seq[TAM_VTE_KEY_SEQ_MAX];
    size_t n = tam_vte_key_encode_event(code, mods, ev, &modes, seq);
    if (n > 0) {
        (void)tam_vte_pty_queue(&c->pty, seq, n);
    }
    return marked || (scrolled && c->term.view_offset == 0);
}

void tb_console_sync(struct tb_console *c) {
    struct tam_vte_term *t = &c->term;
    uint64_t next = c->serial + 1;
    bool any = false;
    if (t->footer_dirty) {
        t->footer_dirty = false;
        c->footer_serial = next;
        any = true;
    }
    if (t->full_dirty) {
        t->full_dirty = false;
        c->all_serial = next;
        any = true;
    }
    t->progress_dirty = false;
    bool moved = c->cursor_x != t->cx || c->cursor_y != t->cy;
    for (int y = 0; y < t->rows; y++) {
        if (t->dirty_rows[y] ||
            (moved && (y == c->cursor_y || y == t->cy))) {
            t->dirty_rows[y] = false;
            c->row_serial[y] = next;
            any = true;
        }
    }
    c->cursor_x = t->cx;
    c->cursor_y = t->cy;
    if (any) {
        c->serial = next;
    }
}
