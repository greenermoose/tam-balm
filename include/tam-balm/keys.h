/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The keys tam-balm keeps for itself. Everything else goes to the program. */
#ifndef TAM_BALM_KEYS_H
#define TAM_BALM_KEYS_H

#include <stdint.h>

enum tb_action_kind {
    TB_ACTION_NONE = 0,
    TB_ACTION_SWITCH_VT, /* arg: the VT number, 1 to 12 */
    TB_ACTION_CLOSE,
    TB_ACTION_WORKSPACE, /* arg: its number, 1 to 9 */
    TB_ACTION_BACK,      /* the workspace shown before */
    TB_ACTION_FOCUS_PREV,
    TB_ACTION_FOCUS_NEXT,
    TB_ACTION_MODE,      /* the next of Tuple, Mirror and Wend */
    TB_ACTION_QUIT,      /* ask first, then close every terminal */
    TB_ACTION_PASTE,     /* what was last marked with the mouse */
    TB_ACTION_SCREENSHOT, /* save what the focused display shows as a PNG */
    TB_ACTION_CLOCK_FORMAT, /* cycle the status-line clock format */
    TB_ACTION_LOCK,      /* cover the displays */
    TB_ACTION_GO_MENU,   /* toggle the top-bar Go menu */
    TB_ACTION_GUIDE,     /* open the offline Guide */
    TB_ACTION_DESKTOP    /* start or switch to the graphical desktop */
};

struct tb_action {
    enum tb_action_kind kind;
    unsigned arg;
};

/* What a key press does under the held modifiers (TAM_VTE_MOD_*). */
struct tb_action tb_keys_action(uint32_t code, unsigned mods);

/* What a key press means while tam-balm asks whether to quit. */
enum tb_answer {
    TB_ANSWER_NONE = 0, /* a modifier: still asking */
    TB_ANSWER_YES,      /* Enter */
    TB_ANSWER_NO        /* any other key */
};
enum tb_answer tb_keys_answer(uint32_t code);

#endif
