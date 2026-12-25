/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/keys.h"

#include <tam_vte_keys.h>

static unsigned function_key(uint32_t code) {
    if (code >= TAM_VTE_KEY_F1 && code <= TAM_VTE_KEY_F10) {
        return code - TAM_VTE_KEY_F1 + 1;
    }
    if (code == TAM_VTE_KEY_F11) {
        return 11;
    }
    return code == TAM_VTE_KEY_F12 ? 12 : 0;
}

struct tb_action tb_keys_action(uint32_t code, unsigned mods) {
    struct tb_action none = {TB_ACTION_NONE, 0};
    unsigned fn = function_key(code);
    /* AltGr counts as Alt here, so no layout can take away the way out. */
    unsigned alt = TAM_VTE_MOD_ALT | TAM_VTE_MOD_ALTGR;
    if (fn != 0 && (mods & TAM_VTE_MOD_CTRL) != 0 && (mods & alt) != 0) {
        return (struct tb_action){TB_ACTION_SWITCH_VT, fn};
    }
    if (mods == (TAM_VTE_MOD_META | TAM_VTE_MOD_SHIFT) &&
        code == TAM_VTE_KEY_M) {
        return (struct tb_action){TB_ACTION_MODE, 0};
    }
    if (mods == (TAM_VTE_MOD_META | TAM_VTE_MOD_SHIFT) &&
        code == TAM_VTE_KEY_Q) {
        return (struct tb_action){TB_ACTION_QUIT, 0};
    }
    if (mods == (TAM_VTE_MOD_CTRL | TAM_VTE_MOD_SHIFT) &&
        code == TAM_VTE_KEY_V) {
        return (struct tb_action){TB_ACTION_PASTE, 0};
    }
    if (mods != TAM_VTE_MOD_META) {
        return none;
    }
    if (code >= TAM_VTE_KEY_1 && code <= TAM_VTE_KEY_9) {
        return (struct tb_action){TB_ACTION_WORKSPACE,
            code - TAM_VTE_KEY_1 + 1};
    }
    switch (code) {
    case TAM_VTE_KEY_Q:
        return (struct tb_action){TB_ACTION_CLOSE, 0};
    case TAM_VTE_KEY_TAB:
        return (struct tb_action){TB_ACTION_BACK, 0};
    case TAM_VTE_KEY_COMMA:
        return (struct tb_action){TB_ACTION_FOCUS_PREV, 0};
    case TAM_VTE_KEY_DOT:
        return (struct tb_action){TB_ACTION_FOCUS_NEXT, 0};
    }
    return none;
}

enum tb_answer tb_keys_answer(uint32_t code) {
    if (code == TAM_VTE_KEY_ENTER || code == TAM_VTE_KEY_KPENTER) {
        return TB_ANSWER_YES;
    }
    return tam_vte_key_is_modifier(code) ? TB_ANSWER_NONE : TB_ANSWER_NO;
}
