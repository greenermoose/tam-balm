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

    /* The program gets everything else. */
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, TAM_VTE_MOD_CTRL).kind ==
        TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_Q, TAM_VTE_MOD_META |
        TAM_VTE_MOD_SHIFT).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_F1, 0).kind == TB_ACTION_NONE);
    CHECK(tb_keys_action(TAM_VTE_KEY_F1, TAM_VTE_MOD_ALT).kind ==
        TB_ACTION_NONE);
    CHECK_DONE("test_keys");
}
