/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The running program: what its parts share. Each part keeps its own state in
 * its own struct; app.c holds what joins them, drawing and the terminals'
 * programs. */
#ifndef TAM_BALM_APP_H
#define TAM_BALM_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include <tam.h>

#include "tam-balm/cover.h"
#include "tam-balm/desk.h"
#include "tam-balm/gesture.h"
#include "tam-balm/go.h"
#include "tam-balm/handoff.h"
#include "tam-balm/keyboard.h"
#include "tam-balm/macros.h"
#include "tam-balm/seat.h"
#include "tam-balm/sleep.h"

struct tb_app;

/* What the event loop knows about one of the desk's terminals. */
struct tb_slot {
    struct tb_app *app;
    size_t index;
    int sync_timer; /* while its program asks us to hold the picture */
};

/* An in-flight screenshot child writing a PNG file. */
struct tb_shot_job {
    pid_t pid;
    char path[TB_VIEW_NOTICE_MAX];
    bool dismissed;
};

struct tb_app {
    tam_loop_t *loop;
    struct tb_seat seat;
    struct tb_desk desk;
    struct tb_slot slots[TB_WS_TERMINALS];
    struct tb_keyboard keyboard;
    struct tb_macros macros;
    struct tb_gesture gesture;
    struct tb_go_menu go;
    struct tb_handoff handoff;
    struct tb_cover cover;
    struct tb_sleep sleep;
    struct tb_shot_job shot;
    int clock_timer;
    int exit_status;
    bool program; /* -e PROGRAM, whose exit status is ours */
    bool unwatched; /* a terminal we could not listen to */
};

/* No loop, displays or terminals yet. argv is the program to run in each
 * terminal, or NULL for the shell; it stays the caller's. a must stay at the
 * same address. */
void tb_app_init(struct tb_app *a, char *const *argv);
/* Hang up every terminal. */
void tb_app_free(struct tb_app *a);

/* Leave the event loop, for the program to end with this status. */
void tb_app_end(struct tb_app *a, int status);

/* Draw what has changed: now, or when the loop next has nothing to read. */
void tb_app_draw(struct tb_app *a);
void tb_app_request_draw(struct tb_app *a);

/* Send what is queued for a terminal's program, and ask to be woken when it
 * is not reading. Does nothing for NULL or a closed one. */
void tb_app_flush(struct tb_app *a, struct tb_console *c);
/* Close a terminal. Closing the last one ends the program with status. */
void tb_app_close_terminal(struct tb_app *a, size_t index, int status);
/* Save what the focused display shows as a PNG in a child process. */
void tb_app_screenshot(struct tb_app *a);
/* Toggle, close, or activate an entry in the Go menu. */
void tb_app_go_toggle(struct tb_app *a);
void tb_app_go_close(struct tb_app *a);
void tb_app_go_activate(struct tb_app *a, size_t index);
/* Defer starting or switching to the desktop past the current input event. */
void tb_app_request_desktop(struct tb_app *a);
/* Start (or refresh) the minute-boundary clock timer, or stop it while away. */
void tb_app_clock_start(struct tb_app *a);
void tb_app_clock_stop(struct tb_app *a);

#endif
