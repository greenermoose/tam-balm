/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One terminal: a program on a pseudo-terminal and its screen. Drawing it on
 * a display is view.h's job, and one terminal may be on several. */
#ifndef TAM_BALM_CONSOLE_H
#define TAM_BALM_CONSOLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam_vte_keys.h>
#include <tam_vte_pty.h>
#include <tam_vte_term.h>

struct tb_console_config {
    char *const *argv;    /* the program; NULL runs the shell */
    int cols, rows;
    int width, height;    /* in pixels, as told to the program */
};

struct tb_console {
    struct tam_vte_term term;
    struct tam_vte_pty pty;
    struct tam_vte_compose compose;
    /* Each change gets the next serial number, so every view can tell what
     * it has not drawn yet. */
    uint64_t serial;
    uint64_t all_serial, footer_serial;
    uint64_t *row_serial;
    int row_cap;
    int cursor_x, cursor_y;
    int wheel_rest;     /* wheel movement not yet worth a line */
    bool footer_fitted; /* term.footer_on when the size was last chosen */
    bool closed;        /* the program closed its terminal */
};

int tb_console_open(struct tb_console *c, const struct tb_console_config *cfg,
    char *err, size_t errlen);
/* Hangs up the program. Safe when open failed, or when pty.master is -1 and
 * the rest is zero. */
void tb_console_close(struct tb_console *c);

/* Give the terminal and its program a new size. */
void tb_console_resize(struct tb_console *c, int cols, int rows, int width,
    int height);
/* Read what the program wrote. Returns true when there is something new to
 * draw. Sets closed at the end. */
bool tb_console_read(struct tb_console *c);
/* Send queued keys and answers. Returns 1 while more is waiting for the
 * program to read, 0 when done, -1 on error. */
int tb_console_flush(struct tb_console *c);

/* A key for the terminal, from the keyboard state kbd. PgUp and PgDn at a
 * shell prompt scroll back and forward; other keys go to the program and
 * return to the bottom. Returns true when the screen changed. */
bool tb_console_key(struct tb_console *c, const struct tam_vte_kbd *kbd,
    uint32_t code, enum tam_vte_key_event ev);

/* The mouse wheel, in libinput's units of 120 to a notch, positive towards
 * the user. Scrolls three lines a notch, unless the program has the whole
 * screen or asks for the mouse. Returns true when the screen changed. */
bool tb_console_wheel(struct tb_console *c, int v120);

/* Number the changes made since the last call. */
void tb_console_sync(struct tb_console *c);

#endif
