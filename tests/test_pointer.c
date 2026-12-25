/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "check.h"
#include "tam-balm/pointer.h"

int main(void) {
    static const struct tb_pointer_area three[3] = {
        {.id = 30, .width = 320, .height = 200},
        {.id = 31, .width = 640, .height = 400},
        {.id = 32, .width = 480, .height = 300},
    };
    struct tb_pointer p = {0};
    CHECK(tb_pointer_move(&p, three, 0, 0, 1, 1) == -1 && !p.shown);

    /* It starts in the middle of the display with the keyboard. */
    CHECK(tb_pointer_place(&p, three, 3, 1) == 1);
    CHECK(p.x == 320 && p.y == 200 && !p.shown);
    CHECK(tb_pointer_move(&p, three, 3, 0, 10, -20) == 1);
    CHECK(p.x == 330 && p.y == 180 && p.shown);

    /* Crossing keeps the height above the bottom edge. */
    CHECK(tb_pointer_move(&p, three, 3, 0, 320, 0) == 2);
    CHECK(p.id == 32 && p.x == 10 && p.y == 80);
    CHECK(tb_pointer_move(&p, three, 3, 0, -20, 0) == 1);
    CHECK(p.x == 630 && p.y == 180);
    /* Too high for the lower display: it stays at its top. */
    CHECK(tb_pointer_move(&p, three, 3, 0, 0, -170) == 1 && p.y == 10);
    CHECK(tb_pointer_move(&p, three, 3, 0, 20, 0) == 2 && p.y == 0);

    /* The ends of the row and the edges stop it. */
    CHECK(tb_pointer_move(&p, three, 3, 0, -9000, -9000) == 0);
    CHECK(p.x == 0 && p.y == 0);
    CHECK(tb_pointer_move(&p, three, 3, 0, 9000, 9000) == 2);
    CHECK(p.x == 479 && p.y == 299);

    /* Its display unplugged: to the fallback. Others moving: it follows. */
    CHECK(tb_pointer_place(&p, three + 1, 2, 0) == 1 && p.x == 479);
    CHECK(tb_pointer_place(&p, three, 2, 1) == 1 && p.id == 31);
    CHECK(p.x == 320 && p.y == 200);

    CHECK(tb_pointer_jump(&p, three, 3, 0, 1) == 0);
    CHECK(p.x == 0 && p.y == 199);
    CHECK(tb_pointer_jump(&p, three, 3, 0.5, 0) == 1);
    CHECK(p.x == 400 && p.y == 0);
    CHECK(tb_pointer_jump(&p, three, 3, 1, 1) == 2 && p.x == 479);
    /* Clicks on one cell, soon after each other, count up to three. */
    struct tb_clicks k = {0};
    CHECK(tb_clicks_count(&k, 1000, 30, 4, 2) == 1);
    CHECK(tb_clicks_count(&k, 1300, 30, 4, 2) == 2);
    CHECK(tb_clicks_count(&k, 1600, 30, 4, 2) == 3);
    CHECK(tb_clicks_count(&k, 1900, 30, 4, 2) == 1);
    CHECK(tb_clicks_count(&k, 2400, 30, 4, 2) == 1); /* too late */
    CHECK(tb_clicks_count(&k, 2500, 30, 5, 2) == 1); /* elsewhere */
    CHECK(tb_clicks_count(&k, 2600, 31, 5, 2) == 1);
    CHECK_DONE("test_pointer");
}
