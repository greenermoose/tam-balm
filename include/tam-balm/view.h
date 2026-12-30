/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One display's picture of a terminal: the font at that display's resolution,
 * and what each of its two buffers still lacks. Knows nothing about the
 * graphics card, so it is tested with plain memory. */
#ifndef TAM_BALM_VIEW_H
#define TAM_BALM_VIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam_vte_font.h>

#include "tam-balm/go.h"

struct tb_console;

#define TB_VIEW_GO_COLS 4 /* " Go " at the far left of the status line */
#define TB_VIEW_WS_COL 5  /* " Go " plus one separator column */
#define TB_VIEW_NOTE_LINES 4
#define TB_VIEW_NOTE_MAX 64
#define TB_VIEW_ASK_MAX 96
#define TB_VIEW_NOTICE_MAX 256
#define TB_VIEW_TIP_LINES 10
#define TB_VIEW_TIP_MAX 96
#define TB_VIEW_CLOCK_MAX 48

struct tb_view_config {
    const char *font_path; /* NULL: the first usable monospace font */
    float font_pt;
    int dpi;
    int width, height;     /* in pixels */
};

struct tb_view {
    struct tam_vte_font font;
    int width, height, pad;
    int status_h;          /* the status line, at the top */
    unsigned workspaces, workspace; /* what it says */
    unsigned first_tag, tag_step;   /* the tags its numbers stand for */
    unsigned open_tags;             /* bit n: tag n + 1 has a terminal */
    /* The help box under the status line; an empty first line: none. */
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX];
    /* The Go dropdown menu under the status line; menu_open: shown. */
    char menu_labels[TB_GO_MAX][TB_GO_LABEL_MAX];
    size_t menu_count, menu_selected;
    bool menu_open;
    const char *mode;      /* NULL: none shown */
    int footer_h;          /* 0 without a footer */
    uint32_t *strip;       /* one row, or the footer, being drawn */
    int strip_h;
    struct tb_console *console; /* NULL: an empty display */
    bool focused;
    bool bare;             /* nothing on the status line */
    char ask[TB_VIEW_ASK_MAX]; /* a question; empty: none */
    char notice[TB_VIEW_NOTICE_MAX]; /* a one-key status notice; empty: none */
    char clock[TB_VIEW_CLOCK_MAX]; /* centered date and time; empty: none */
    /* What an empty display says, one line each. */
    char note[TB_VIEW_NOTE_LINES][TB_VIEW_NOTE_MAX];
    int scale;             /* of the pointer's picture */
    int ptr_x, ptr_y;      /* the pointer's tip; -1: not here */
    int ptr_drawn_x[2], ptr_drawn_y[2]; /* where each buffer has it */
    int ptr_shown_x, ptr_shown_y; /* where the last one drawn has it */
    uint64_t drawn[2];     /* the terminal's serial in each buffer */
    bool stale_all[2];
};

int tb_view_open(struct tb_view *v, const struct tb_view_config *cfg,
    char *err, size_t errlen);
void tb_view_close(struct tb_view *v);

/* Show console, or nothing when NULL. */
void tb_view_attach(struct tb_view *v, struct tb_console *console);
void tb_view_focus(struct tb_view *v, bool focused);
/* Leave the status line empty, and nothing on it to click. */
void tb_view_bare(struct tb_view *v, bool bare);
/* What the status line says: how many workspaces there are, the one shown
 * and the mode's name, which must stay valid; NULL shows no mode. Workspace
 * n is written as tag first_tag + (n - 1) * tag_step, and marked when that
 * tag's bit is set in open_tags. */
void tb_view_status(struct tb_view *v, unsigned workspaces,
    unsigned workspace, const char *mode, unsigned first_tag,
    unsigned tag_step, unsigned open_tags);
/* The help box for what the pointer is on; an empty first line takes it
 * away. */
void tb_view_tip(struct tb_view *v,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]);
/* The Go dropdown menu under "Go"; count == 0 or labels == NULL closes it. */
void tb_view_menu(struct tb_view *v, const char *const *labels, size_t count,
    size_t selected);
/* A question to put where the status line is; empty takes it away. */
void tb_view_ask(struct tb_view *v, const char *question);
/* A short notice on the status line; empty takes it away. */
void tb_view_notice(struct tb_view *v, const char *text);
/* The centered date and time on the status line; empty takes it away. */
void tb_view_clock(struct tb_view *v, const char *text);
/* Where the mouse pointer's tip is on this display; negative: not here. */
void tb_view_pointer(struct tb_view *v, int x, int y);
/* What to say while empty; lines too long for the display are cut. */
void tb_view_note(struct tb_view *v,
    char note[TB_VIEW_NOTE_LINES][TB_VIEW_NOTE_MAX]);
/* The columns and rows that fit, with or without a footer. Returns -1 when
 * not even one cell does. */
int tb_view_fit(struct tb_view *v, bool footer, int *cols, int *rows);

/* The terminal's cell at pixel x, y of the display, or the nearest one.
 * Returns true when the pixel is level with one of its rows; false, leaving
 * col and row alone, on an empty display. */
bool tb_view_cell(const struct tb_view *v, int x, int y, int *col, int *row);

/* Is there anything to draw into buffer index (0 or 1)? */
bool tb_view_stale(struct tb_view *v, int index);
/* Is pixel x, y of the display on the Go button at the far left of the
 * status line? */
bool tb_view_on_go(const struct tb_view *v, int x, int y);
/* The Go menu row (0-based) at pixel x, y when the menu is open; -1 when
 * closed or outside the menu. */
int tb_view_on_menu(const struct tb_view *v, int x, int y);
/* The workspace whose number in the status line is at pixel x, y of the
 * display; 0 for none. The number under the pointer stands out. */
unsigned tb_view_on_workspace(const struct tb_view *v, int x, int y);
/* Is pixel x, y of the display on the mode's name in the status line? The
 * name under the pointer stands out. */
bool tb_view_on_mode(const struct tb_view *v, int x, int y);
/* Is pixel x, y of the display on the centered clock in the status line? It
 * stands out under the pointer. */
bool tb_view_on_clock(const struct tb_view *v, int x, int y);
/* Is pixel x, y of the display on the X at the right of the status line,
 * which closes the terminal shown there? It stands out under the pointer. */
bool tb_view_on_close(const struct tb_view *v, int x, int y);
/* Bring buffer index up to date. map holds height rows of pitch bytes. */
void tb_view_draw(struct tb_view *v, int index, void *map, size_t pitch);

#endif
