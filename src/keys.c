/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/keys.h"

#include <stddef.h>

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

#define META TAM_VTE_MOD_META
#define SHIFT TAM_VTE_MOD_SHIFT
#define CTRL TAM_VTE_MOD_CTRL

static const struct {
    unsigned mods; /* exactly these */
    uint32_t code;
    enum tb_action_kind kind;
} bindings[] = {
    {META, TAM_VTE_KEY_Q, TB_ACTION_CLOSE},
    {META, TAM_VTE_KEY_TAB, TB_ACTION_BACK},
    {META, TAM_VTE_KEY_COMMA, TB_ACTION_FOCUS_PREV},
    {META, TAM_VTE_KEY_DOT, TB_ACTION_FOCUS_NEXT},
    {META, TAM_VTE_KEY_LEFT, TB_ACTION_FOCUS_PREV},
    {META, TAM_VTE_KEY_RIGHT, TB_ACTION_FOCUS_NEXT},
    {META | SHIFT, TAM_VTE_KEY_M, TB_ACTION_MODE},
    {META | SHIFT, TAM_VTE_KEY_Q, TB_ACTION_QUIT},
    {META, TAM_VTE_KEY_SPACE, TB_ACTION_GO_MENU},
    {META, TAM_VTE_KEY_G, TB_ACTION_GUIDE},
    {META, TAM_VTE_KEY_GRAVE, TB_ACTION_DESKTOP},
    {META | CTRL, TAM_VTE_KEY_L, TB_ACTION_LOCK},
    {CTRL | SHIFT, TAM_VTE_KEY_V, TB_ACTION_PASTE},
    {0, TAM_VTE_KEY_SYSRQ, TB_ACTION_SCREENSHOT},
};

struct tb_action tb_keys_action(uint32_t code, unsigned mods) {
    unsigned fn = function_key(code);
    /* AltGr counts as Alt here, so no layout can take away the way out. */
    unsigned alt = TAM_VTE_MOD_ALT | TAM_VTE_MOD_ALTGR;
    if (fn != 0 && (mods & CTRL) != 0 && (mods & alt) != 0) {
        return (struct tb_action){TB_ACTION_SWITCH_VT, fn};
    }
    if (mods == META && code >= TAM_VTE_KEY_1 && code <= TAM_VTE_KEY_9) {
        return (struct tb_action){TB_ACTION_WORKSPACE,
            code - TAM_VTE_KEY_1 + 1};
    }
    for (size_t i = 0; i < sizeof(bindings) / sizeof(bindings[0]); i++) {
        if (bindings[i].mods == mods && bindings[i].code == code) {
            return (struct tb_action){bindings[i].kind, 0};
        }
    }
    return (struct tb_action){TB_ACTION_NONE, 0};
}

enum tb_answer tb_keys_answer(uint32_t code) {
    if (code == TAM_VTE_KEY_ENTER || code == TAM_VTE_KEY_KPENTER) {
        return TB_ANSWER_YES;
    }
    return tam_vte_key_is_modifier(code) ? TB_ANSWER_NONE : TB_ANSWER_NO;
}
