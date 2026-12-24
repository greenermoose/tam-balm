/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One full-screen terminal: a program on a pseudo-terminal, its screen, and
 * drawing that into a display's buffers. Knows nothing about displays or
 * input devices, so it is tested with plain memory. */
#ifndef TAM_BALM_CONSOLE_H
#define TAM_BALM_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam_vte_font.h>
#include <tam_vte_keys.h>
#include <tam_vte_pty.h>
#include <tam_vte_term.h>

struct tb_console_config {
    char *const *argv;      /* the program; NULL runs the shell */
    const char *font_path;  /* NULL: the first usable monospace font */
    float font_pt;
    int dpi;
    int width, height;      /* in pixels */
    const struct tam_vte_layout *layout; /* NULL: US */
};

struct tb_console {
    struct tam_vte_term term;
    struct tam_vte_pty pty;
    struct tam_vte_font font;
    struct tam_vte_kbd kbd;
    struct tam_vte_compose compose;
    int width, height, pad;
    int footer_h;      /* 0 without a footer */
    uint32_t *strip;   /* one row, or the footer, being drawn */
    int strip_h;
    /* What each of the display's two buffers still lacks. */
    bool *stale_rows[2];
    bool stale_all[2];
    bool stale_footer[2];
    int cursor_x, cursor_y;
    bool focused, drawn_focused;
    bool closed;       /* the program closed its terminal */
};

int tb_console_open(struct tb_console *c, const struct tb_console_config *cfg,
    char *err, size_t errlen);
/* Hangs up the program. Safe when open failed, or when pty.master is -1 and
 * the rest is zero. */
void tb_console_close(struct tb_console *c);

/* Read what the program wrote. Returns true when there is something new to
 * draw. Sets closed at the end. */
bool tb_console_read(struct tb_console *c);
/* Send queued keys and answers. Returns 1 while more is waiting for the
 * program to read, 0 when done, -1 on error. */
int tb_console_flush(struct tb_console *c);

/* A key the program should get. Returns true when the screen changed. */
bool tb_console_key(struct tb_console *c, uint32_t code,
    enum tam_vte_key_event ev);

/* Is there anything to draw into buffer index (0 or 1)? */
bool tb_console_stale(struct tb_console *c, int index);
/* Bring buffer index up to date. map holds height rows of pitch bytes. */
void tb_console_draw(struct tb_console *c, int index, void *map,
    size_t pitch);

#endif
