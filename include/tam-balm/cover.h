/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Covering every display until the login password is typed. tam-hide --tui
 * asks for it, in a terminal of its own that every display shows; it gets
 * every key but Ctrl+Alt+F1 to F12, which still reach a login prompt.
 *
 * Being locked out is worse than being seen. So nothing is covered until
 * tam-hide is ready to take a password, and when it cannot start, or not
 * again after it died, the displays are shown and a notice says why. */
#ifndef TAM_BALM_COVER_H
#define TAM_BALM_COVER_H

#include <stdbool.h>
#include <sys/types.h>

struct tb_app;

#define TB_COVER_ASKED 8

struct tb_cover {
    bool starting;     /* tam-hide runs, but is not ready yet */
    bool ended;        /* the last terminal closed meanwhile */
    int end_status;
    int asked[TB_COVER_ASKED]; /* who waits to hear that it is shown */
    size_t asked_count;
};

/* Cover the displays; does nothing when they are, or are about to be. */
void tb_cover_start(struct tb_app *a);
/* The same, and answer on fd, which is closed then: "ok" once every display
 * shows the cover, or "error" and the reason. */
void tb_cover_answer(struct tb_app *a, int fd);
/* Something was drawn: answer if that was the last display. */
void tb_cover_check(struct tb_app *a);
/* Is tam-hide asking, or about to? Then it gets the keys. */
bool tb_cover_asks(const struct tb_app *a);
/* Is the cover on every lit display, so that sleeping shows nothing else on
 * waking? */
bool tb_cover_shown(const struct tb_app *a);
/* Send tam-hide what was typed. */
void tb_cover_flush(struct tb_app *a);
/* Stop watching it, when tam-balm ends. */
void tb_cover_free(struct tb_app *a);

#endif
