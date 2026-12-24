/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/console.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <tam_vte_render.h>

#define READ_CHUNK 16384
/* Per wake-up, so one busy program cannot hold up the keyboard. */
#define READ_BUDGET (READ_CHUNK * 16)

static void mark_all(struct tb_console *c) {
    c->stale_all[0] = c->stale_all[1] = true;
}

/* Fit the grid to the screen, less the footer when the program wants one. */
static int layout(struct tb_console *c, int *cols, int *rows) {
    int footer = c->term.footer_on ? tam_vte_footer_height(&c->font, c->pad)
                                   : 0;
    if (footer > 0 && c->height - footer < 2 * c->font.cell_h + 2 * c->pad) {
        footer = 0;
    }
    c->footer_h = footer;
    *cols = (c->width - 2 * c->pad) / c->font.cell_w;
    *rows = (c->height - footer - 2 * c->pad) / c->font.cell_h;
    return *cols >= 1 && *rows >= 1 ? 0 : -1;
}

static int alloc_rows(struct tb_console *c, int rows) {
    bool *next[2];
    next[0] = calloc((size_t)rows, sizeof(bool));
    next[1] = calloc((size_t)rows, sizeof(bool));
    if (next[0] == NULL || next[1] == NULL) {
        free(next[0]);
        free(next[1]);
        return -1;
    }
    for (int i = 0; i < 2; i++) {
        free(c->stale_rows[i]);
        c->stale_rows[i] = next[i];
    }
    mark_all(c);
    return 0;
}

static void relayout(struct tb_console *c) {
    int cols, rows;
    int old_footer = c->footer_h;
    if (layout(c, &cols, &rows) < 0) {
        return;
    }
    if (cols == c->term.cols && rows == c->term.rows) {
        if (old_footer != c->footer_h) {
            mark_all(c);
        }
        return;
    }
    if (alloc_rows(c, rows > c->term.rows ? rows : c->term.rows) < 0) {
        c->footer_h = old_footer;
        return;
    }
    if (tam_vte_term_resize(&c->term, cols, rows) == 0) {
        tam_vte_pty_resize(&c->pty, cols, rows, c->width,
            c->height - c->footer_h);
    } else {
        c->footer_h = old_footer;
    }
}

int tb_console_open(struct tb_console *c, const struct tb_console_config *cfg,
    char *err, size_t errlen) {
    memset(c, 0, sizeof(*c));
    c->pty.master = -1;
    c->width = cfg->width;
    c->height = cfg->height;
    c->focused = c->drawn_focused = true;

    const char *path = tam_vte_font_find(cfg->font_path);
    if (path == NULL) {
        snprintf(err, errlen, "no monospace TrueType font found; name one "
            "with --font");
        return -1;
    }
    if (tam_vte_font_open(&c->font, path, cfg->font_pt, cfg->dpi, err,
            errlen) < 0) {
        memset(&c->font, 0, sizeof(c->font));
        return -1;
    }
    tam_vte_font_load_siblings(&c->font);
    tam_vte_font_load_default_fallbacks(&c->font);
    c->pad = c->font.cell_w / 2;

    int cols, rows;
    if (layout(c, &cols, &rows) < 0) {
        snprintf(err, errlen, "the text is too large for this display");
        tb_console_close(c);
        return -1;
    }
    if (tam_vte_term_init(&c->term, cols, rows) < 0) {
        snprintf(err, errlen, "out of memory");
        tb_console_close(c);
        return -1;
    }
    tam_vte_term_set_identity(&c->term, "tam-balm", TB_VERSION);

    int bar = tam_vte_footer_height(&c->font, c->pad);
    c->strip_h = bar > c->font.cell_h ? bar : c->font.cell_h;
    c->strip = calloc((size_t)c->width * (size_t)c->strip_h,
        sizeof(*c->strip));
    if (c->strip == NULL || alloc_rows(c, rows) < 0) {
        snprintf(err, errlen, "out of memory");
        tb_console_close(c);
        return -1;
    }

    tam_vte_kbd_init(&c->kbd);
    if (cfg->layout != NULL) {
        tam_vte_kbd_set_layout(&c->kbd, cfg->layout);
    }
    tam_vte_compose_init(&c->compose);
    if (tam_vte_pty_spawn(&c->pty, "tam-balm", cfg->argv, NULL, cols, rows,
            c->width, c->height, err, errlen) < 0) {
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
    if (c->font.path[0] != '\0') {
        tam_vte_font_close(&c->font);
    }
    free(c->strip);
    free(c->stale_rows[0]);
    free(c->stale_rows[1]);
    memset(c, 0, sizeof(*c));
    c->pty.master = -1;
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

static struct tam_vte_key_modes key_modes(const struct tb_console *c) {
    return (struct tam_vte_key_modes){
        .app_cursor = c->term.app_cursor,
        .app_keypad = c->term.app_keypad,
        .num_lock = c->kbd.num,
        .caps_lock = c->kbd.caps,
        .kitty_flags = tam_vte_term_kitty_kbd_flags(&c->term),
        .layout = c->kbd.layout,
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

bool tb_console_key(struct tb_console *c, uint32_t code,
    enum tam_vte_key_event ev) {
    struct tam_vte_key_modes modes = key_modes(c);
    unsigned mods = tam_vte_kbd_mods(&c->kbd);
    bool scrolled = c->term.view_offset != 0;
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

/* Move the terminal's one set of change marks into both buffers' sets. */
static void collect(struct tb_console *c) {
    struct tam_vte_term *t = &c->term;
    if (t->footer_dirty) {
        t->footer_dirty = false;
        c->stale_footer[0] = c->stale_footer[1] = true;
        if (t->footer_on != (c->footer_h > 0)) {
            relayout(c);
        }
    }
    if (t->full_dirty) {
        t->full_dirty = false;
        mark_all(c);
    }
    t->progress_dirty = false;
    bool moved = c->cursor_x != t->cx || c->cursor_y != t->cy ||
        c->drawn_focused != c->focused;
    for (int y = 0; y < t->rows; y++) {
        if (t->dirty_rows[y] ||
            (moved && (y == c->cursor_y || y == t->cy))) {
            t->dirty_rows[y] = false;
            c->stale_rows[0][y] = c->stale_rows[1][y] = true;
        }
    }
    if (c->drawn_focused != c->focused) {
        c->stale_footer[0] = c->stale_footer[1] = true;
    }
    c->cursor_x = t->cx;
    c->cursor_y = t->cy;
    c->drawn_focused = c->focused;
}

bool tb_console_stale(struct tb_console *c, int index) {
    collect(c);
    if (c->stale_all[index] ||
        (c->stale_footer[index] && c->footer_h > 0)) {
        return true;
    }
    for (int y = 0; y < c->term.rows; y++) {
        if (c->stale_rows[index][y]) {
            return true;
        }
    }
    return false;
}

/* The display's memory is slow to read, so rows are finished in the strip
 * and then copied out whole. */
static void copy_out(const struct tb_console *c, uint8_t *map, size_t pitch,
    int y, int rows) {
    size_t line = (size_t)c->width * sizeof(*c->strip);
    for (int i = 0; i < rows && y + i < c->height; i++) {
        memcpy(map + (size_t)(y + i) * pitch,
            c->strip + (size_t)i * (size_t)c->width, line);
    }
}

static void fill(struct tb_console *c, uint8_t *map, size_t pitch, int y0,
    int y1) {
    for (int x = 0; x < c->width; x++) {
        c->strip[x] = c->term.pal.bg;
    }
    for (int y = y0; y < y1; y++) {
        copy_out(c, map, pitch, y, 1);
    }
}

void tb_console_draw(struct tb_console *c, int index, void *map,
    size_t pitch) {
    collect(c);
    bool all = c->stale_all[index];
    int cell_h = c->font.cell_h;
    int grid_end = c->pad + c->term.rows * cell_h;
    if (all) {
        fill(c, map, pitch, 0, c->pad);
        fill(c, map, pitch, grid_end, c->height - c->footer_h);
    }
    for (int y = 0; y < c->term.rows; y++) {
        if (all || c->stale_rows[index][y]) {
            tam_vte_render_row(&c->term, &c->font, &c->term.pal, c->strip,
                c->width, c->pad, y, c->focused, NULL, NULL);
            copy_out(c, map, pitch, c->pad + y * cell_h, cell_h);
            c->stale_rows[index][y] = false;
        }
    }
    if (c->footer_h > 0 && (all || c->stale_footer[index])) {
        tam_vte_render_footer(&c->font, &c->term.pal, c->strip, c->width,
            c->footer_h, c->pad, c->term.footer_left, c->term.footer_right,
            c->focused);
        copy_out(c, map, pitch, c->height - c->footer_h, c->footer_h);
    }
    c->stale_all[index] = false;
    c->stale_footer[index] = false;
}
