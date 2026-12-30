/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the login session lends us, while our VT is in front: the graphics
 * card, the displays plugged into it, and the input devices. Lights, blanks
 * and follows the displays. The terminals do not depend on it: they go on
 * without a display. */
#ifndef TAM_BALM_SEAT_H
#define TAM_BALM_SEAT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tam-balm/card.h"
#include "tam-balm/input.h"
#include "tam-balm/session.h"

struct tb_app;

struct tb_seat {
    /* Set before tb_seat_open(). The strings stay the caller's. */
    const char *only;     /* the one display to use, or NULL for all */
    const char *font;     /* or NULL to find one */
    double size;          /* of the text, in points */
    uint64_t blank_after; /* idle ms before a display blanks; 0: never */
    uint64_t suspend_after; /* the same, before the computer sleeps */

    struct tb_session session;
    struct tb_card card;
    struct tb_input input;
    int card_fd;
    uint32_t card_major, card_minor;
    int uevent_fd;        /* displays plugged in and out, from the kernel */
    bool have_session, have_card, have_input;
    bool waiting_for_card;
    bool returning;       /* we have the session, and wait for the VT */
    int blank_timer;      /* for the next display due to blank, or sleep */
    bool asked_to_sleep;  /* not again until someone uses a display */
};

void tb_seat_init(struct tb_seat *s);
/* Take the session, the card, its displays and the input devices, and give
 * the desk a view for every display. Nothing is shown yet. Returns -1 with
 * the reason in err; tb_seat_close() is safe, and needed, all the same. */
int tb_seat_open(struct tb_app *a, char *err, size_t errlen);
/* Give everything back. The kernel's console and keyboard return. */
void tb_seat_close(struct tb_app *a);

/* After tb_seat_close(), with the terminals running: take the session again
 * and, as soon as our VT is in front, the rest, and show it. No display need
 * be plugged in. With fatal, ends the program when opening the session fails;
 * otherwise returns false so a crash-recovery caller can retry briefly. */
bool tb_seat_reopen(struct tb_app *a, bool fatal);

/* Draw every display and light it. Ends the program when that fails: the
 * shell on the text console is better than a dark screen. */
void tb_seat_show(struct tb_app *a);

/* The user is using the displays whose bit is set in mask. Turns on any that
 * were blank. */
void tb_seat_use(struct tb_app *a, unsigned mask);
/* The user is using what the display at index shows. Returns true when that
 * display was blank: whatever they did only wakes it, because nobody should
 * act on a screen they cannot see. */
bool tb_seat_only_wakes(struct tb_app *a, size_t index);

#endif
