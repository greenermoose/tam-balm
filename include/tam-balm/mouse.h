/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Mouse reports for programs that ask for them, encoded as tam-last does.
 * No devices and no terminal I/O here. */
#ifndef TAM_BALM_MOUSE_H
#define TAM_BALM_MOUSE_H

#include <stdbool.h>
#include <stddef.h>

#include <tam_vte_term.h>

#define TB_MOUSE_SEQ_MAX 48

/* Buttons as the protocol numbers them. */
enum tb_mouse_button {
    TB_MOUSE_LEFT = 0,
    TB_MOUSE_MIDDLE = 1,
    TB_MOUSE_RIGHT = 2,
    TB_MOUSE_NO_BUTTON = 3, /* moving with nothing held */
    TB_MOUSE_WHEEL_UP = 64,
    TB_MOUSE_WHEEL_DOWN = 65,
};

enum tb_mouse_kind { TB_MOUSE_PRESS, TB_MOUSE_RELEASE, TB_MOUSE_MOTION };

struct tb_mouse_event {
    enum tb_mouse_kind kind;
    enum tb_mouse_button button;
    int col, row;  /* the cell on the screen, from 0 */
    unsigned mods; /* TAM_VTE_MOD_* */
};

/* What to send the program for e, into out. Returns its length, or 0 when
 * the program has not asked to hear of it. */
size_t tb_mouse_encode(const struct tam_vte_term *t,
    const struct tb_mouse_event *e, char out[TB_MOUSE_SEQ_MAX]);

#endif
