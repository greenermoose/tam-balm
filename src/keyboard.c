/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/keyboard.h"
#include <tam_tty.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tam-balm/app.h"
#include "tam-balm/clock.h"
#include "tam-balm/config.h"
#include "tam-balm/mode.h"

void tb_keyboard_init(struct tb_keyboard *k, const char *layout) {
    memset(k, 0, sizeof(*k));
    tam_vte_kbd_init(&k->kbd);
    k->repeat.delay = TB_REPEAT_DELAY_DEFAULT;
    k->repeat.rate = TB_REPEAT_RATE_DEFAULT;
    const struct tam_vte_layout *found =
        layout != NULL ? tam_vte_layout_find(layout) : NULL;
    if (found != NULL) {
        tam_vte_kbd_set_layout(&k->kbd, found);
    }
}

void tb_keyboard_stop_repeat(struct tb_app *a) {
    struct tb_keyboard *k = &a->keyboard;
    tam_loop_timer_cancel(a->loop, k->repeat_timer);
    k->repeat_timer = 0;
    k->repeat_code = 0;
}

void tb_keyboard_leave(struct tb_app *a) {
    struct tb_keyboard *k = &a->keyboard;
    tb_keyboard_stop_repeat(a);
    tb_go_close(&a->go);
    tam_vte_kbd_leave(&k->kbd);
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        tam_vte_compose_reset(&a->desk.term[n].compose);
    }
    tam_vte_compose_reset(&a->desk.cover.compose);
    memset(k->ours, 0, sizeof(k->ours));
}

/* Give a key to the terminal that has the keyboard. */
static void send_key(struct tb_app *a, uint32_t code,
    enum tam_vte_key_event ev) {
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (c != NULL && tb_console_key(c, &a->keyboard.kbd, code, ev)) {
        tb_app_request_draw(a);
    }
    tb_app_flush(a, c);
}

static bool on_repeat(void *data) {
    struct tb_app *a = data;
    send_key(a, a->keyboard.repeat_code, TAM_VTE_KEY_REPEAT);
    return true;
}

static bool on_repeat_start(void *data) {
    struct tb_app *a = data;
    a->keyboard.repeat_timer = tam_loop_timer(a->loop,
        1000 / a->keyboard.repeat.rate, on_repeat, a);
    (void)on_repeat(a);
    return false;
}

static void save_mode(const struct tb_app *a) {
    char *path = tb_path(TAM_XDG_STATE, "mode");
    if (tb_mode_save(path, a->desk.ws.mode) < 0) {
        fprintf(stderr, "tam-balm: cannot save the mode: %s\n",
            strerror(errno));
    }
    free(path);
}

static void save_clock_format(const struct tb_app *a) {
    char *path = tb_path(TAM_XDG_STATE, "clock-format");
    if (tb_clock_save(path, a->desk.clock_format) < 0) {
        fprintf(stderr, "tam-balm: cannot save the clock format: %s\n",
            strerror(errno));
    }
    free(path);
}

void tb_keyboard_paste(struct tb_app *a) {
    bool woke = tb_seat_only_wakes(a, a->desk.focus);
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (woke || c == NULL || c->closed || a->desk.asking ||
        a->gesture.copied == NULL) {
        return;
    }
    if (tb_console_paste(c, a->gesture.copied)) {
        tb_app_request_draw(a);
    }
    tb_app_flush(a, c);
}

#define NOT_LOADED "Macros not loaded: "

void tb_keyboard_macros_changed(void *ctx) {
    struct tb_app *a = ctx;
    if (a->macros.error[0] != '\0') {
        char text[TB_VIEW_NOTICE_MAX];
        snprintf(text, sizeof(text), NOT_LOADED "%s", a->macros.error);
        tb_desk_notice(&a->desk, text);
    } else if (strncmp(a->desk.notice, NOT_LOADED,
            sizeof(NOT_LOADED) - 1) == 0) {
        tb_desk_notice(&a->desk, ""); /* put right */
    } else {
        return;
    }
    tb_app_request_draw(a);
}

/* Type the macro on this key, if there is one. Returns true when the key was
 * used up. */
static bool run_macro(struct tb_app *a, uint32_t code) {
    const struct tam_action_entry *e =
        tb_macros_find(&a->macros, &a->keyboard.kbd, code);
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (e == NULL || c == NULL || c->closed ||
        (e->kind != TAM_ACTION_TEXT && e->kind != TAM_ACTION_TEMPLATE)) {
        return false;
    }
    const char *why = NULL;
    if (e->kind == TAM_ACTION_TEMPLATE) {
        why = "Macro not typed: tam-balm does not fill in templates";
    } else {
        switch (tb_console_insert(c, e->text, e->text_len)) {
        case TB_INSERT_DONE:
            break;
        case TB_INSERT_PASSWORD:
            why = "Macro not typed: the program is asking for a password";
            break;
        case TB_INSERT_WOULD_RUN:
            why = "Macro not typed: here each of its lines would run";
            break;
        case TB_INSERT_FULL:
            why = "Macro not typed: the program is not reading";
            break;
        }
    }
    if (why != NULL) {
        tb_desk_notice(&a->desk, why);
    }
    tb_app_request_draw(a);
    tb_app_flush(a, c);
    return true;
}

void tb_keyboard_run(struct tb_app *a, struct tb_action action) {
    /* What the action changes, the user is looking at. */
    struct tb_console *was[TB_WS_MAX_OUTPUTS];
    for (size_t i = 0; i < a->desk.count; i++) {
        was[i] = a->desk.view[i].console;
    }
    enum tb_ws_mode mode = a->desk.ws.mode;
    switch (action.kind) {
    case TB_ACTION_SWITCH_VT:
        (void)tb_session_switch_vt(&a->seat.session, action.arg);
        break;
    case TB_ACTION_CLOSE: {
        struct tb_console *c = tb_desk_focused(&a->desk);
        if (c != NULL) {
            tb_app_close_terminal(a, (size_t)(c - a->desk.term), 0);
        }
        break;
    }
    case TB_ACTION_WORKSPACE:
        tb_desk_workspace(&a->desk, action.arg);
        break;
    case TB_ACTION_BACK:
        tb_desk_back(&a->desk);
        break;
    case TB_ACTION_FOCUS_PREV:
        tb_desk_focus(&a->desk, -1);
        break;
    case TB_ACTION_FOCUS_NEXT:
        tb_desk_focus(&a->desk, 1);
        break;
    case TB_ACTION_MODE:
        if (tb_desk_cycle(&a->desk)) {
            save_mode(a);
        }
        break;
    case TB_ACTION_QUIT:
        tb_go_close(&a->go);
        tb_desk_ask(&a->desk, TB_ASK_QUIT);
        break;
    case TB_ACTION_GO_MENU:
        tb_app_go_toggle(a);
        break;
    case TB_ACTION_GUIDE: {
        struct tb_console *c = tb_desk_focused(&a->desk);
        if (!a->go.open && c && tam_tty_guide_request(c->pty.master)) return;
        tb_go_close(&a->go);
        char *const argv[] = {"tam", "show", "--tui", "help/programs/tam-balm.html", NULL};
        char err[TB_VIEW_NOTICE_MAX];
        if (tb_desk_launch(&a->desk, argv, err, sizeof(err)) < 0) {
            tb_desk_notice(&a->desk, err);
        }
        break;
    }
    case TB_ACTION_DESKTOP:
        tb_app_request_desktop(a);
        return;
    case TB_ACTION_LOCK:
        tb_cover_start(a);
        break;
    case TB_ACTION_PASTE:
        tb_keyboard_paste(a);
        return;
    case TB_ACTION_SCREENSHOT:
        if (!tb_seat_only_wakes(a, a->desk.focus)) {
            tb_app_screenshot(a);
        }
        return;
    case TB_ACTION_CLOCK_FORMAT:
        tb_desk_cycle_clock_format(&a->desk);
        save_clock_format(a);
        break;
    case TB_ACTION_NONE:
        break;
    }
    if (action.kind != TB_ACTION_SWITCH_VT) {
        unsigned used = tb_desk_sharing(&a->desk, a->desk.focus);
        for (size_t i = 0; i < a->desk.count; i++) {
            if (a->desk.view[i].console != was[i] ||
                a->desk.ws.mode != mode) {
                used |= 1u << i;
            }
        }
        tb_seat_use(a, used);
    }
    tb_app_request_draw(a);
}

void tb_keyboard_key(void *ctx, uint32_t code, bool pressed) {
    struct tb_app *a = ctx;
    struct tb_keyboard *k = &a->keyboard;
    struct tam_vte_kbd *kbd = &k->kbd;
    if (code >= TAM_VTE_KEY_COUNT) {
        return; /* media keys and buttons mean nothing to a terminal */
    }
    unsigned char bit = (unsigned char)(1u << (code % 8));
    /* A modifier's own release still carries its state, so note it after. */
    if (!pressed) {
        if (code == k->repeat_code) {
            tb_keyboard_stop_repeat(a);
        }
        tam_vte_kbd_key(kbd, code, false);
        if ((k->ours[code / 8] & bit) != 0) {
            k->ours[code / 8] &= (unsigned char)~bit;
            return;
        }
        send_key(a, code, TAM_VTE_KEY_RELEASE);
        return;
    }
    tam_vte_kbd_key(kbd, code, true);
    tb_keyboard_stop_repeat(a);
    /* Typing puts the pointer out of the way until the mouse moves, and
     * clears any status-line notice. */
    if (!tam_vte_key_is_modifier(code)) {
        if (a->gesture.pointer.shown) {
            a->gesture.pointer.shown = false;
            tb_app_request_draw(a);
        }
        if (a->shot.pid > 0) {
            a->shot.dismissed = true;
        }
        if (a->desk.notice[0] != '\0') {
            tb_desk_notice(&a->desk, "");
            tb_app_request_draw(a);
        }
    }
    struct tb_action action = tb_keys_action(code, tam_vte_kbd_mods(kbd));
    bool covered = tb_cover_asks(a);
    if (action.kind != TB_ACTION_NONE &&
        (!covered || action.kind == TB_ACTION_SWITCH_VT) &&
        (!a->desk.asking || action.kind == TB_ACTION_SWITCH_VT) &&
        (!a->go.open || action.kind == TB_ACTION_SWITCH_VT ||
            action.kind == TB_ACTION_GO_MENU || action.kind == TB_ACTION_GUIDE)) {
        k->ours[code / 8] |= bit;
        tb_keyboard_run(a, action);
        return;
    }
    if (tb_seat_only_wakes(a, a->desk.focus)) {
        k->ours[code / 8] |= bit;
        return;
    }
    if (a->go.open) {
        if (!tam_vte_key_is_modifier(code)) {
            k->ours[code / 8] |= bit;
            if (code == TAM_VTE_KEY_ESC || code == TAM_VTE_KEY_Q) {
                tb_app_go_close(a);
            } else if (code == TAM_VTE_KEY_UP || code == TAM_VTE_KEY_K) {
                tb_go_move(&a->go, -1);
                tb_app_request_draw(a);
            } else if (code == TAM_VTE_KEY_DOWN || code == TAM_VTE_KEY_J) {
                tb_go_move(&a->go, 1);
                tb_app_request_draw(a);
            } else if (code == TAM_VTE_KEY_HOME) {
                tb_go_select(&a->go, 0);
                tb_app_request_draw(a);
            } else if (code == TAM_VTE_KEY_END && a->go.count > 0) {
                tb_go_select(&a->go, a->go.count - 1);
                tb_app_request_draw(a);
            } else if (code == TAM_VTE_KEY_ENTER ||
                code == TAM_VTE_KEY_KPENTER) {
                tb_app_go_activate(a, a->go.selected);
            }
        }
        return;
    }
    enum tb_answer answer =
        a->desk.asking ? tb_keys_answer(code) : TB_ANSWER_NONE;
    if (answer != TB_ANSWER_NONE) {
        /* The answer is for us, not for the program. */
        k->ours[code / 8] |= bit;
        static char *const restart[] = {"tam-system-reboot", NULL};
        static char *const shut_down[] = {"tam-system-shutdown", NULL};
        enum tb_ask what = a->desk.asking;
        tb_desk_ask(&a->desk, TB_ASK_NOTHING);
        tb_app_request_draw(a);
        if (answer == TB_ANSWER_YES && what == TB_ASK_QUIT) {
            tb_app_end(a, 0);
        } else if (answer == TB_ANSWER_YES) {
            bool again = what == TB_ASK_RESTART;
            tb_sleep_run(a, again ? "Restart" : "Shut Down",
                again ? restart : shut_down);
        }
        return;
    }
    if (covered && (tam_vte_kbd_mods(kbd) & TAM_VTE_MOD_META) != 0 &&
        !tam_vte_key_is_modifier(code)) {
        /* A shortcut out of habit must not end up in the password. */
        k->ours[code / 8] |= bit;
        return;
    }
    if (!covered && run_macro(a, code)) {
        k->ours[code / 8] |= bit;
        return;
    }
    if (code == TAM_VTE_KEY_CAPSLOCK || code == TAM_VTE_KEY_NUMLOCK) {
        bool *lock = code == TAM_VTE_KEY_CAPSLOCK ? &kbd->caps : &kbd->num;
        *lock = !*lock;
        tb_input_set_leds(&a->seat.input, kbd->caps, kbd->num);
    }
    send_key(a, code, TAM_VTE_KEY_PRESS);
    if (!tam_vte_key_is_modifier(code)) {
        k->repeat_code = code;
        k->repeat_timer = tam_loop_timer(a->loop, k->repeat.delay,
            on_repeat_start, a);
    }
}
