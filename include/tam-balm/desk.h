/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The nine terminals, the displays that show them and which one has the
 * keyboard. No graphics card and no event loop here. */
#ifndef TAM_BALM_DESK_H
#define TAM_BALM_DESK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "tam-balm/clock.h"
#include "tam-balm/console.h"
#include "tam-balm/view.h"
#include "tam-balm/workspace.h"

/* A display to show things on. */
struct tb_desk_display {
    uint32_t id;         /* stays the same while it is plugged in */
    uint32_t generation; /* changes when its buffers have been remade */
    struct tb_view_config cfg;
};

/* What closes every terminal, so it is asked first. */
enum tb_ask {
    TB_ASK_NOTHING = 0,
    TB_ASK_QUIT,
    TB_ASK_RESTART,
    TB_ASK_SHUT_DOWN
};

struct tb_desk {
    struct tb_workspaces ws;
    struct tb_console term[TB_WS_TERMINALS];
    bool open[TB_WS_TERMINALS];
    struct tb_console cover; /* asks for the password; every display shows it
                              * while covered */
    bool covered;
    struct tb_view view[TB_WS_MAX_OUTPUTS]; /* left to right */
    size_t count, focus;
    uint32_t id[TB_WS_MAX_OUTPUTS], generation[TB_WS_MAX_OUTPUTS];
    /* As they were when there last were displays. */
    uint32_t was_id[TB_WS_MAX_OUTPUTS];
    size_t was_term[TB_WS_MAX_OUTPUTS], was_count, was_focus;
    bool started;
    enum tb_ask asking;
    char notice[TB_VIEW_NOTICE_MAX]; /* shown on the status line until a key */
    enum tb_clock_format clock_format;
    struct tm clock_tm;
    bool have_clock;
    char *const *argv;
    const char *socket_path; /* TAM_BALM_SOCKET for each terminal, or NULL */
    /* A terminal started. */
    void (*opened)(void *ctx, size_t index);
    void *ctx;
};

/* No displays yet. opened may be NULL. */
void tb_desk_init(struct tb_desk *d, char *const *argv,
    void (*opened)(void *ctx, size_t index), void *ctx);
/* The displays there are now, left to right; there may be none. One that was
 * there keeps what it shows. After tb_desk_start(), a terminal starts on each
 * display that is new or shows another one than before. The keyboard stays on
 * its display, or goes to the nearest one left of it. A display whose view
 * cannot be made is left out: -1, with the reason in err. No terminal is
 * closed. */
int tb_desk_set_displays(struct tb_desk *d,
    const struct tb_desk_display *list, size_t count, char *err,
    size_t errlen);
/* Choose the display with the keyboard and start the terminals shown.
 * Returns -1, with the reason in err, when one could not start. */
int tb_desk_start(struct tb_desk *d, size_t focus, char *err, size_t errlen);
/* Start argv in the cover's terminal, instead of what ran there, at a size
 * that fits every display. Returns -1 with the reason in err. */
int tb_desk_open_cover(struct tb_desk *d, char *const *argv, char *err,
    size_t errlen);
/* Show the cover on every display, and nothing else there; or close it and
 * show the terminals again. */
void tb_desk_cover(struct tb_desk *d);
void tb_desk_uncover(struct tb_desk *d);
/* Hang up every terminal and drop the displays. */
void tb_desk_free(struct tb_desk *d);

/* Show workspace number, starting any empty terminal it covers. */
void tb_desk_workspace(struct tb_desk *d, unsigned number);
/* Launch argv in the focused workspace if empty, else the first unused tag.
 * Returns -1 with the reason in err if all 9 tags are open or launch fails. */
int tb_desk_launch(struct tb_desk *d, char *const *argv, char *err,
    size_t errlen);
/* The workspace shown before. */
void tb_desk_back(struct tb_desk *d);
/* The next mode, starting any empty terminal it brings into view. False,
 * changing nothing, with fewer than two displays. */
bool tb_desk_cycle(struct tb_desk *d);
/* Move the keyboard one display left (-1) or right (1), going round. */
void tb_desk_focus(struct tb_desk *d, int step);
/* Move the keyboard to the display at index. */
void tb_desk_focus_on(struct tb_desk *d, size_t index);
/* Close a terminal and leave its displays empty. Returns how many are left. */
size_t tb_desk_close(struct tb_desk *d, size_t index);
/* Ask on every display whether to do that, or stop asking. */
void tb_desk_ask(struct tb_desk *d, enum tb_ask what);
/* Show a notice on every display's status line; empty clears it. */
void tb_desk_notice(struct tb_desk *d, const char *text);
/* Set the clock's format, cycle to the next format, or update the time
 * shown on every display's status line. */
void tb_desk_set_clock_format(struct tb_desk *d, enum tb_clock_format fmt);
void tb_desk_cycle_clock_format(struct tb_desk *d);
void tb_desk_clock(struct tb_desk *d, const struct tm *tm);
/* Put the help box on each display for what its pointer is on. */
void tb_desk_tips(struct tb_desk *d);
/* Choose terminal sizes again, after a program asked for a footer. */
void tb_desk_refit(struct tb_desk *d);

/* A bit for each display showing what the one at index shows; only its own
 * when that is nothing. */
unsigned tb_desk_sharing(const struct tb_desk *d, size_t index);

/* Where the display called id is in the row; count when it is not there. */
size_t tb_desk_index(const struct tb_desk *d, uint32_t id);

/* The terminal with the keyboard, or NULL on an empty display. The cover has
 * it from when it starts. */
struct tb_console *tb_desk_focused(struct tb_desk *d);

#endif
