/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Where the mouse pointer is. The displays stand in a row, left to right,
 * with their bottom edges level. No graphics card and no libinput here. */
#ifndef TAM_BALM_POINTER_H
#define TAM_BALM_POINTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct tb_pointer_area {
    uint32_t id; /* stays the same while the display is plugged in */
    int width, height;
};

struct tb_pointer {
    uint32_t id;   /* the display it is on */
    double x, y;   /* from that display's top left */
    bool placed;   /* it has been somewhere */
    bool shown;
};

/* The display the pointer is on. One that is new to it, or whose display has
 * gone, is put in the middle of the one at fallback. -1 with no displays. */
int tb_pointer_place(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, size_t fallback);
/* Move by so many pixels and show it. Returns as tb_pointer_place(). */
int tb_pointer_move(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, size_t fallback,
    double dx, double dy);
/* Move to a place given as fractions of the whole row, from its top left. */
int tb_pointer_jump(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, double fx, double fy);

/* Double and triple clicks. */
#define TB_CLICK_MS 400 /* as in tam-last */

struct tb_clicks {
    uint32_t time, id;
    int col, row, count;
};

/* A click at time, in milliseconds, on a cell of the display id. Returns 1,
 * 2 or 3, going round, as it follows others on the same cell. */
int tb_clicks_count(struct tb_clicks *k, uint32_t time, uint32_t id, int col,
    int row);

#endif
