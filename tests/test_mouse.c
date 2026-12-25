/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>

#include <tam_vte_keys.h>

#include "check.h"
#include "tam-balm/mouse.h"

static struct tam_vte_term term;
static char out[TB_MOUSE_SEQ_MAX];

static bool says(enum tb_mouse_kind kind, enum tb_mouse_button button,
    int col, int row, unsigned mods, const char *want) {
    struct tb_mouse_event e = {.kind = kind, .button = button, .col = col,
        .row = row, .mods = mods};
    size_t n = tb_mouse_encode(&term, &e, out);
    return n == strlen(want) && memcmp(out, want, n) == 0;
}

static void feed(const char *text) {
    tam_vte_term_feed(&term, text, strlen(text));
}

int main(void) {
    CHECK(tam_vte_term_init(&term, 300, 250) == 0);
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 0, 0, 0, ""));

    feed("\033[?1000h\033[?1006h");
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 0, 0, 0, "\033[<0;1;1M"));
    CHECK(says(TB_MOUSE_RELEASE, TB_MOUSE_RIGHT, 4, 2, 0, "\033[<2;5;3m"));
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_WHEEL_UP, 1, 1, 0, "\033[<64;2;2M"));
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_MIDDLE, 0, 0,
        TAM_VTE_MOD_CTRL | TAM_VTE_MOD_ALT, "\033[<25;1;1M"));
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 0, 0, TAM_VTE_MOD_SHIFT,
        "\033[<4;1;1M"));
    CHECK(says(TB_MOUSE_MOTION, TB_MOUSE_LEFT, 1, 0, 0, ""));
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, -1, 0, 0, ""));

    feed("\033[?1002h");
    CHECK(says(TB_MOUSE_MOTION, TB_MOUSE_LEFT, 1, 0, 0, "\033[<32;2;1M"));
    CHECK(says(TB_MOUSE_MOTION, TB_MOUSE_NO_BUTTON, 1, 0, 0, ""));

    feed("\033[?1003h");
    CHECK(says(TB_MOUSE_MOTION, TB_MOUSE_NO_BUTTON, 1, 0, 0,
        "\033[<35;2;1M"));

    feed("\033[?1006l");
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 0, 1, 0, "\033[M !\""));
    CHECK(says(TB_MOUSE_RELEASE, TB_MOUSE_RIGHT, 0, 0, 0, "\033[M#!!"));
    /* Past what one byte can say, it stays at the last it can. */
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 299, 249, 0,
        "\033[M \xff\xff"));

    feed("\033[?1003l");
    CHECK(says(TB_MOUSE_PRESS, TB_MOUSE_LEFT, 0, 0, 0, ""));
    tam_vte_term_free(&term);
    CHECK_DONE("test_mouse");
}
