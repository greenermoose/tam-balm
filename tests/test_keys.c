/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <tam_vte_keys.h>

#include "check.h"
#include "tam-balm/keys.h"

int main(void) {
    const unsigned ctrl_alt = TAM_VTE_MOD_CTRL | TAM_VTE_MOD_ALT;
    struct tb_action a = tb_keys_action(TAM_VTE_KEY_F1, ctrl_alt);
    CHECK(a.kind == TB_ACTION_SWITCH_VT && a.arg == 1);
    a = tb_keys_action(TAM_VTE_KEY_F10, ctrl_alt);
    CHECK(a.kind == TB_ACTION_SWITCH_VT && a.arg == 10);
    a = tb_keys_action(TAM_VTE_KEY_F11, ctrl_alt);
    CHECK(a.kind == TB_ACTION_SWITCH_VT && a.arg == 11);
    a = tb_keys_action(TAM_VTE_KEY_F12, ctrl_alt | TAM_VTE_MOD_SHIFT);
    CHECK(a.kind == TB_ACTION_SWITCH_VT && a.arg == 12);
    /* Right Alt is AltGr on some layouts; it must still get you out. */
    a = tb_keys_action(TAM_VTE_KEY_F3, TAM_VTE_MOD_CTRL | TAM_VTE_MOD_ALTGR);
    CHECK(a.kind == TB_ACTION_SWITCH_VT && a.arg == 3);

    CHECK(tb_keys_action(TAM_VTE_KEY_Q, TAM_VTE_MOD_META).kind ==
        TB_ACTION_CLOSE);

    a = tb_keys_action(TAM_VTE_KEY_1, TAM_VTE_MOD_META);
    CHECK(a.kind == TB_ACTION_WORKSPACE && a.arg == 1);
    a = tb_keys_action(TAM_VTE_KEY_9, TAM_VTE_MOD_META);
    CHECK(a.kind == TB_ACTION_WORKSPACE && a.arg == 9);
    CHECK(tb_keys_action(TAM_VTE_KEY_TAB, TAM_VTE_MOD_META).kind ==
        TB_ACTION_BACK);
    CHECK(tb_keys_action(TAM_VTE_KEY_COMMA, TAM_VTE_MOD_META).kind ==
        TB_ACTION_FOCUS_PREV);
    CHECK(tb_keys_action(TAM_VTE_KEY_DOT, TAM_VTE_MOD_META).kind ==
        TB_ACTION_FOCUS_NEXT);
    CHECK(tb_keys_action(TAM_VTE_KEY_LEFT, TAM_VTE_MOD_META).kind ==
        TB_ACTION_FOCUS_PREV);
    CHECK(tb_keys_action(TAM_VTE_KEY_RIGHT, TAM_VTE_MOD_META).kind ==
        TB_ACTION_FOCUS_NEXT);
    CHECK(tb_keys_action(TAM_VTE_KEY_LEFT, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_RIGHT, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_LEFT, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_RIGHT, TAM_VTE_MOD_SHIFT).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_LEFT, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_RIGHT, TAM_VTE_MOD_META |
        TAM_VTE_MOD_ALT).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_M, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_MODE);
    CHECK(tb_keys_action(TAM_VTE_KEY_M, TAM_VTE_MOD_META).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_M, TAM_VTE_MOD_SHIFT).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_1, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_TAB, TAM_VTE_MOD_ALT).kind ==
        TB_ACTION_NONE);

    /* The program gets everything else. */
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_QUIT);
    CHECK(tb_keys_action(TAM_VTE_KEY_SPACE, TAM_VTE_MOD_META).kind ==
        TB_ACTION_GO_MENU);
    CHECK(tb_keys_action(TAM_VTE_KEY_G, TAM_VTE_MOD_META).kind ==
        TB_ACTION_GUIDE);
    CHECK(tb_keys_action(TAM_VTE_KEY_G, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_G, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_GRAVE, TAM_VTE_MOD_META).kind ==
        TB_ACTION_DESKTOP);
    CHECK(tb_keys_action(TAM_VTE_KEY_GRAVE, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_GRAVE, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_L,
        TAM_VTE_MOD_META | TAM_VTE_MOD_CTRL).kind == TB_ACTION_LOCK);
    CHECK(tb_keys_action(TAM_VTE_KEY_L, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_SPACE, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_SPACE, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_V, TAM_VTE_MOD_CTRL |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_PASTE);
    CHECK(tb_keys_action(TAM_VTE_KEY_V, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_SYSRQ, 0).kind == TB_ACTION_SCREENSHOT);
    CHECK(tb_keys_action(TAM_VTE_KEY_SYSRQ, TAM_VTE_MOD_ALT).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_SYSRQ, TAM_VTE_MOD_META).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_answer(TAM_VTE_KEY_ENTER) == TB_ANSWER_YES);
    CHECK(tb_keys_answer(TAM_VTE_KEY_KPENTER) == TB_ANSWER_YES);
    CHECK(tb_keys_answer(TAM_VTE_KEY_ESC) == TB_ANSWER_NO);
    CHECK(tb_keys_answer(TAM_VTE_KEY_Y) == TB_ANSWER_NO);
    CHECK(tb_keys_answer(TAM_VTE_KEY_LEFTSHIFT) == TB_ANSWER_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_F1, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_F1, TAM_VTE_MOD_ALT).kind ==
        TB_ACTION_NONE);
    CHECK_DONE("test_keys");
}
