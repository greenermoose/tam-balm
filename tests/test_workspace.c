/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>

#include "check.h"
#include "tam-balm/workspace.h"

static void outputs(struct tb_workspaces *w, size_t n) {
    static const uint32_t ids[] = { 10, 20, 30, 40, 50, 60, 70, 80 };
    CHECK(tb_ws_set_outputs(w, ids, n) == 0);
}

/* The terminals on the first three displays, as one number. */
static unsigned shows(const struct tb_workspaces *w) {
    return tb_ws_terminal(w, 0) * 100 + tb_ws_terminal(w, 1) * 10 +
        tb_ws_terminal(w, 2);
}

static void one_display(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    CHECK(tb_ws_terminal(&w, 0) == 0);
    CHECK(!tb_ws_select(&w, 0, 2));
    outputs(&w, 1);
    CHECK(tb_ws_count(&w) == 9 && tb_ws_terminal(&w, 0) == 1);
    CHECK(!tb_ws_back(&w, 0));
    CHECK(tb_ws_select(&w, 0, 9) && tb_ws_terminal(&w, 0) == 9);
    CHECK(!tb_ws_select(&w, 0, 9));
    CHECK(!tb_ws_select(&w, 0, 0) && !tb_ws_select(&w, 0, 10));
    CHECK(!tb_ws_select(&w, 1, 2));
    CHECK(tb_ws_back(&w, 0) && tb_ws_terminal(&w, 0) == 1);
    CHECK(tb_ws_back(&w, 0) && tb_ws_terminal(&w, 0) == 9);
    CHECK(!tb_ws_cycle(&w) && w.mode == TB_WS_SET);
}

static void set_mode(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    outputs(&w, 3);
    CHECK(tb_ws_count(&w) == 3 && shows(&w) == 123);
    CHECK(tb_ws_select(&w, 2, 2) && shows(&w) == 456);
    CHECK(tb_ws_selected(&w, 0) == 2 && tb_ws_selected(&w, 2) == 2);
    CHECK(!tb_ws_select(&w, 0, 4));
    CHECK(tb_ws_back(&w, 1) && shows(&w) == 123);

    /* Two displays leave one terminal over; five leave one workspace. */
    outputs(&w, 2);
    CHECK(tb_ws_count(&w) == 4 && shows(&w) == 120);
    CHECK(tb_ws_select(&w, 0, 4) && shows(&w) == 780);
    outputs(&w, 5);
    CHECK(tb_ws_count(&w) == 1 && shows(&w) == 123);
    CHECK(!tb_ws_back(&w, 0));
    outputs(&w, 8);
    CHECK(tb_ws_count(&w) == 1 && tb_ws_terminal(&w, 7) == 8);
}

static void mirror_mode(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    outputs(&w, 3);
    CHECK(tb_ws_cycle(&w) && w.mode == TB_WS_MIRROR);
    CHECK(tb_ws_count(&w) == 9 && shows(&w) == 111);
    CHECK(tb_ws_select(&w, 1, 7) && shows(&w) == 777);
    CHECK(tb_ws_back(&w, 2) && shows(&w) == 111);
}

static void separate_mode(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    outputs(&w, 3);
    tb_ws_set_mode(&w, TB_WS_SEPARATE);
    CHECK(shows(&w) == 111);
    CHECK(tb_ws_select(&w, 1, 5) && shows(&w) == 151);
    CHECK(tb_ws_select(&w, 2, 5) && shows(&w) == 155);
    CHECK(tb_ws_back(&w, 1) && shows(&w) == 115);

    /* The choices survive a visit to the other modes. */
    CHECK(tb_ws_cycle(&w) && w.mode == TB_WS_SET && shows(&w) == 123);
    CHECK(tb_ws_cycle(&w) && tb_ws_cycle(&w) && w.mode == TB_WS_SEPARATE);
    CHECK(shows(&w) == 115);

    /* A display keeps its choice when the displays change order. */
    const uint32_t reordered[] = { 30, 10, 20 };
    CHECK(tb_ws_set_outputs(&w, reordered, 3) == 0 && shows(&w) == 511);
}

static void coming_and_going(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    outputs(&w, 2);
    CHECK(tb_ws_select(&w, 0, 2));
    /* The display that is left goes on showing its terminal. */
    const uint32_t right[] = { 20 };
    CHECK(tb_ws_set_outputs(&w, right, 1) == 0);
    CHECK(tb_ws_terminal(&w, 0) == 4 && tb_ws_count(&w) == 9);
    outputs(&w, 2);
    CHECK(tb_ws_terminal(&w, 0) == 3 && tb_ws_terminal(&w, 1) == 4);

    /* Separate mode: back from one display, each has its own again. */
    tb_ws_set_mode(&w, TB_WS_SEPARATE);
    CHECK(tb_ws_select(&w, 0, 6) && tb_ws_select(&w, 1, 8));
    CHECK(tb_ws_set_outputs(&w, right, 1) == 0);
    CHECK(tb_ws_terminal(&w, 0) == 8);
    CHECK(tb_ws_select(&w, 0, 9));
    outputs(&w, 2);
    /* As in tam-pane: what it had before, not what it chose alone. */
    CHECK(tb_ws_terminal(&w, 0) == 1 && tb_ws_terminal(&w, 1) == 8);

    outputs(&w, 0);
    CHECK(tb_ws_terminal(&w, 0) == 0);
}

static void refusals(void) {
    struct tb_workspaces w;
    tb_ws_init(&w);
    outputs(&w, 2);
    const uint32_t twice[] = { 10, 10 };
    const uint32_t many[TB_WS_MAX_OUTPUTS + 1] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    CHECK(tb_ws_set_outputs(&w, twice, 2) == -1);
    CHECK(tb_ws_set_outputs(&w, many, TB_WS_MAX_OUTPUTS + 1) == -1);
    CHECK(w.count == 2 && tb_ws_terminal(&w, 1) == 2);
    tb_ws_set_mode(&w, (enum tb_ws_mode)7);
    CHECK(w.mode == TB_WS_SET);
}

static void names(void) {
    enum tb_ws_mode mode = TB_WS_SET;
    for (int i = TB_WS_SET; i <= TB_WS_SEPARATE; i++) {
        CHECK(tb_ws_mode_parse(tb_ws_mode_name((enum tb_ws_mode)i), &mode));
        CHECK(mode == (enum tb_ws_mode)i);
    }
    CHECK(tb_ws_mode_parse("mirror\n", &mode) && mode == TB_WS_MIRROR);
    CHECK(!tb_ws_mode_parse("", &mode));
    CHECK(!tb_ws_mode_parse("mirrors", &mode));
    CHECK(!tb_ws_mode_parse("set\nmirror", &mode));
    CHECK(mode == TB_WS_MIRROR);
}

int main(void) {
    one_display();
    set_mode();
    mirror_mode();
    separate_mode();
    coming_and_going();
    refusals();
    names();
    CHECK_DONE("test_workspace");
}
