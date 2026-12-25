/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/handoff.h"

#include "tam-balm/app.h"

/* What leaving the VT does, and then letting go of everything. */
static void give(struct tb_app *a) {
    tb_gesture_leave(a);
    tb_desk_ask(&a->desk, false);
    tb_keyboard_leave(a);
    tb_seat_close(a);
}

void tb_handoff_toggle(struct tb_app *a) {
    if (a->seat.have_session) {
        if (!a->seat.returning) {
            give(a);
        }
    } else {
        tb_seat_reopen(a);
    }
}
