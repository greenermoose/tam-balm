/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the mouse does: moves the pointer and the keyboard with it, marks and
 * pastes text, or goes to a program that asks for it. */
#ifndef TAM_BALM_GESTURE_H
#define TAM_BALM_GESTURE_H

#include <stdbool.h>
#include <stdint.h>

#include "tam-balm/console.h"
#include "tam-balm/pointer.h"

struct tb_app;

struct tb_gesture {
    struct tb_pointer pointer;
    struct tb_clicks clicks;
    struct tb_console *marking; /* the left button is down on it */
    uint32_t marking_id;        /* the display it went down on */
    char *copied;               /* what was last marked, or NULL */
    /* The buttons a program has heard go down, its terminal and the display
     * they went down on. */
    unsigned held_buttons;      /* a bit for each tb_mouse_button */
    struct tb_console *reporting;
    uint32_t report_id;
    /* The cell a program last heard of, so that motion within it is not
     * said again. */
    struct tb_console *told;
    int told_col, told_row;
    /* Continuous/two-finger scroll distance not yet worth a row or notch. */
    double scroll_rest;
};

/* From the mouse. ctx is the struct tb_app; see input.h. */
void tb_gesture_motion(void *ctx, double dx, double dy);
void tb_gesture_jump(void *ctx, double fx, double fy);
void tb_gesture_button(void *ctx, uint32_t button, bool pressed,
    uint32_t time);
void tb_gesture_wheel(void *ctx, int v120);
void tb_gesture_scroll(void *ctx, double dy);

/* Gather continuous scroll distance until it reaches one step. A zero dy
 * means the fingers lifted and drops what is left. */
int tb_scroll_gather(double *rest, double dy, double step);

/* Tell every view whether it has the pointer. */
void tb_gesture_place_pointer(struct tb_app *a);
/* We will not hear the held buttons go up: end what they began, and tell a
 * program that heard them go down. */
void tb_gesture_leave(struct tb_app *a);
/* This terminal is about to close. */
void tb_gesture_forget(struct tb_app *a, const struct tb_console *c);

#endif
