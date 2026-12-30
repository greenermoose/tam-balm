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
#include <tam_vte_select.h>
#include <tam_vte_term.h>

#include "tam-balm/mouse.h"

struct tb_console_config {
    char *const *argv;       /* the program; NULL runs the shell */
    const char *socket_path; /* TAM_BALM_SOCKET for the program, or NULL */
    int cols, rows;
    int width, height;       /* in pixels, as told to the program */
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
    int notch_rest;     /* and not yet worth a notch to report */
    bool footer_fitted; /* term.footer_on when the size was last chosen */
    bool closed;        /* the program closed its terminal */
    /* The text marked with the mouse, shown on every display that shows
     * this terminal, and where the button went down, in lines from the
     * oldest one kept. */
    struct tam_vte_sel sel;
    char *sel_text;     /* what was under it, to notice it changing */
    int press_x, press_y;
    bool pressed;       /* the button is still down */
};

int tb_console_open(struct tb_console *c, const struct tb_console_config *cfg,
    char *err, size_t errlen);
/* Hangs up the program. Safe when open failed, or when pty.master is -1 and
 * the rest is zero. */
void tb_console_close(struct tb_console *c);

/* Hang up the program but keep the screen, until opened or closed again. */
void tb_console_hangup(struct tb_console *c);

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
/* Scroll back (positive) or forward (negative) by that many rows, unless
 * the program has the whole screen or asks for the mouse. Returns true when
 * the screen changed. */
bool tb_console_scroll(struct tb_console *c, int lines);
/* The whole notches in that much more wheel movement, positive towards the
 * user, for a program that hears of the wheel. */
int tb_console_notches(struct tb_console *c, int v120);
/* Tell the program what the mouse did, if it asked to hear of it. A press
 * returns a scrolled view to the bottom. Returns true when the screen
 * changed. */
bool tb_console_mouse(struct tb_console *c, const struct tb_mouse_event *e);

/* The left button went down on the cell at column x of row y, both on the
 * screen. A word or a line is marked at once; characters only when the mouse
 * reaches another cell, so that a click marks nothing. Returns true when the
 * screen changed. */
bool tb_console_press(struct tb_console *c, int x, int y,
    enum tam_vte_sel_kind kind);
/* The mouse is now over that cell, the button still down. Returns as above. */
bool tb_console_drag(struct tb_console *c, int x, int y);
/* The button went up. Returns the marked text, which the caller frees, or
 * NULL when nothing is marked. */
char *tb_console_release(struct tb_console *c);
/* Take the mark away. Returns true when there was one. */
bool tb_console_unmark(struct tb_console *c);
/* May the mouse mark text without Shift? Not while the program has the whole
 * screen or asks for the mouse. */
bool tb_console_markable(const struct tb_console *c);

/* Give the program text as pasted. Returns true when the screen changed. */
bool tb_console_paste(struct tb_console *c, const char *text);

enum tb_insert {
    TB_INSERT_DONE,
    /* Nothing was sent, because: */
    TB_INSERT_PASSWORD,  /* the program hides what is typed */
    TB_INSERT_WOULD_RUN, /* it would take a line break as Enter */
    TB_INSERT_FULL,      /* it is not reading */
};

/* Type a macro's text, all of it or nothing. Text with line breaks goes as a
 * paste. The screen may have changed. */
enum tb_insert tb_console_insert(struct tb_console *c, const char *text,
    size_t len);

/* Number the changes made since the last call. */
void tb_console_sync(struct tb_console *c);

#endif
