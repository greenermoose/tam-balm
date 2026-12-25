/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/console.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
    if (tam_vte_pty_spawn(&c->pty, "tam-balm", cfg->argv, NULL, cfg->cols,
            cfg->rows, cfg->width, cfg->height, err, errlen) < 0) {
        c->pty.master = -1;
        tb_console_close(c);
        return -1;
    }
    return 0;
}

void tb_console_close(struct tb_console *c) {
    tam_vte_pty_close(&c->pty); /* does nothing at -1 */
    if (c->term.cells != NULL) {
        tam_vte_term_free(&c->term);
    }
    free(c->row_serial);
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

bool tb_console_key(struct tb_console *c, const struct tam_vte_kbd *kbd,
    uint32_t code, enum tam_vte_key_event ev) {
    struct tam_vte_key_modes modes = key_modes(c, kbd);
    unsigned mods = tam_vte_kbd_mods(kbd);
    bool scrolled = c->term.view_offset != 0;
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
        }
        if (ev == TAM_VTE_KEY_PRESS && compose_key(c, code, mods, &modes)) {
            return scrolled;
        }
    }
    char seq[TAM_VTE_KEY_SEQ_MAX];
    size_t n = tam_vte_key_encode_event(code, mods, ev, &modes, seq);
    if (n > 0) {
        (void)tam_vte_pty_queue(&c->pty, seq, n);
    }
    return scrolled && c->term.view_offset == 0;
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
