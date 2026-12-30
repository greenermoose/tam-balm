/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/gesture.h"

#include <linux/input-event-codes.h>
#include <stdlib.h>

#include "tam-balm/app.h"

/* The displays as the pointer sees them, in the desk's order. */
static size_t areas(const struct tb_app *a,
    struct tb_pointer_area out[TB_WS_MAX_OUTPUTS]) {
    for (size_t i = 0; i < a->desk.count; i++) {
        out[i] = (struct tb_pointer_area){.id = a->desk.id[i],
            .width = a->desk.view[i].width,
            .height = a->desk.view[i].height};
    }
    return a->desk.count;
}

void tb_gesture_place_pointer(struct tb_app *a) {
    struct tb_gesture *g = &a->gesture;
    for (size_t i = 0; i < a->desk.count; i++) {
        bool here = g->pointer.shown && a->desk.id[i] == g->pointer.id;
        tb_view_pointer(&a->desk.view[i], here ? (int)g->pointer.x : -1,
            here ? (int)g->pointer.y : -1);
    }
}

/* The keyboard goes with the pointer when it crosses to another display.
 * Only then: the keys that move the keyboard are not undone by a nudge of
 * the mouse. While marking text, or while a program has a button down, it
 * stays until the button goes up. */
static void follow(struct tb_app *a, uint32_t was) {
    struct tb_gesture *g = &a->gesture;
    if (g->marking != NULL || g->reporting != NULL || g->pointer.id == was) {
        return;
    }
    size_t at = tb_desk_index(&a->desk, g->pointer.id);
    if (at == a->desk.count || at == a->desk.focus) {
        return;
    }
    /* A held key must not go on repeating into another terminal. */
    tb_keyboard_stop_repeat(a);
    tb_desk_focus_on(&a->desk, at);
    tb_app_request_draw(a);
}

/* The cell of c the pointer is over, or nearest to, for a button that went
 * down on the display id. False when that display went, or shows something
 * else now. */
static bool cell_of(struct tb_app *a, const struct tb_console *c, uint32_t id,
    int *col, int *row) {
    struct tb_gesture *g = &a->gesture;
    size_t from = tb_desk_index(&a->desk, id);
    size_t at = tb_desk_index(&a->desk, g->pointer.id);
    if (from == a->desk.count || at == a->desk.count ||
        a->desk.view[from].console != c) {
        return false;
    }
    int x = (int)g->pointer.x, y = (int)g->pointer.y;
    struct tb_view *v = &a->desk.view[at];
    if (v->console != c) {
        /* Past the side it left by, as high above the bottom edge. */
        y += a->desk.view[from].height - v->height;
        v = &a->desk.view[from];
        x = at < from ? 0 : v->width - 1;
    }
    (void)tb_view_cell(v, x, y, col, row);
    return true;
}

/* Follow the mouse while the left button marks text. */
static void drag(struct tb_app *a) {
    struct tb_gesture *g = &a->gesture;
    struct tb_console *c = g->marking;
    int col = 0, row = 0;
    if (c != NULL && cell_of(a, c, g->marking_id, &col, &row) &&
        tb_console_drag(c, col, row)) {
        tb_app_request_draw(a);
    }
}

static bool shift_held(const struct tb_app *a) {
    return (tam_vte_kbd_mods(&a->keyboard.kbd) & TAM_VTE_MOD_SHIFT) != 0;
}

/* Does the program hear the mouse? Not while Shift keeps it for us. */
static bool hears_mouse(const struct tb_app *a, const struct tb_console *c) {
    return c != NULL && !c->closed &&
        c->term.mouse_mode != TAM_VTE_MOUSE_NONE && !shift_held(a);
}

/* Is the pointer on one of the rows of the display at index? Sets the cell
 * when it is. */
static bool over_cell(struct tb_app *a, size_t index, int *col, int *row) {
    struct tb_gesture *g = &a->gesture;
    return index < a->desk.count && a->desk.id[index] == g->pointer.id &&
        tb_view_cell(&a->desk.view[index], (int)g->pointer.x,
            (int)g->pointer.y, col, row);
}

static void report(struct tb_app *a, struct tb_console *c,
    enum tb_mouse_kind kind, enum tb_mouse_button button, int col, int row) {
    struct tb_gesture *g = &a->gesture;
    struct tb_mouse_event e = {.kind = kind, .button = button, .col = col,
        .row = row, .mods = tam_vte_kbd_mods(&a->keyboard.kbd)};
    g->told = c;
    g->told_col = col;
    g->told_row = row;
    if (tb_console_mouse(c, &e)) {
        tb_app_request_draw(a);
    }
    tb_app_flush(a, c);
}

/* The button a drag is reported with: the first of those held. */
static enum tb_mouse_button held_button(const struct tb_app *a) {
    for (int b = TB_MOUSE_LEFT; b <= TB_MOUSE_RIGHT; b++) {
        if ((a->gesture.held_buttons & (1u << b)) != 0) {
            return (enum tb_mouse_button)b;
        }
    }
    return TB_MOUSE_NO_BUTTON;
}

/* The pointer moved: tell the program that asked. */
static void motion(struct tb_app *a) {
    struct tb_gesture *g = &a->gesture;
    struct tb_console *c = g->reporting;
    int col = 0, row = 0;
    if (c != NULL) {
        if (!cell_of(a, c, g->report_id, &col, &row)) {
            return;
        }
    } else {
        size_t at = tb_desk_index(&a->desk, g->pointer.id);
        if (g->marking != NULL || a->desk.asking || a->go.open ||
            at == a->desk.count ||
            !hears_mouse(a, a->desk.view[at].console) ||
            !over_cell(a, at, &col, &row)) {
            return;
        }
        c = a->desk.view[at].console;
    }
    if (c != g->told || col != g->told_col || row != g->told_row) {
        report(a, c, TB_MOUSE_MOTION, held_button(a), col, row);
    }
}

/* The mouse moved by x and y, or jumped to a place given as fractions of the
 * whole row. */
static void point(struct tb_app *a, bool jump, double x, double y) {
    struct tb_gesture *g = &a->gesture;
    struct tb_pointer_area row[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, row);
    int index = tb_pointer_place(&g->pointer, row, count, a->desk.focus);
    if (index < 0) {
        return;
    }
    uint32_t was = g->pointer.id;
    index = jump ? tb_pointer_jump(&g->pointer, row, count, x, y)
        : tb_pointer_move(&g->pointer, row, count, a->desk.focus, x, y);
    tb_seat_use(a, tb_desk_sharing(&a->desk, (size_t)index));
    if (a->go.open && (size_t)index == a->go.display) {
        int row_hit = tb_view_on_menu(&a->desk.view[index],
            (int)g->pointer.x, (int)g->pointer.y);
        if (row_hit >= 0) {
            tb_go_select(&a->go, (size_t)row_hit);
        }
    }
    tb_app_request_draw(a);
    follow(a, was);
    drag(a);
    motion(a);
}

void tb_gesture_motion(void *ctx, double dx, double dy) {
    point(ctx, false, dx, dy);
}

void tb_gesture_jump(void *ctx, double fx, double fy) {
    point(ctx, true, fx, fy);
}

/* A button went down on the display at index. Returns true when a program
 * was told, so that it is not ours. */
static bool report_press(struct tb_app *a, size_t index,
    enum tb_mouse_button button) {
    struct tb_gesture *g = &a->gesture;
    struct tb_console *c = g->reporting;
    int col = 0, row = 0;
    if (c != NULL) {
        /* Another button while one is down goes where that one went. */
        if (a->desk.asking || !cell_of(a, c, g->report_id, &col, &row)) {
            return true;
        }
    } else {
        if (g->marking != NULL || a->desk.asking || index >= a->desk.count ||
            !hears_mouse(a, a->desk.view[index].console) ||
            !over_cell(a, index, &col, &row)) {
            return false;
        }
        c = a->desk.view[index].console;
        g->reporting = c;
        g->report_id = a->desk.id[index];
    }
    g->held_buttons |= 1u << button;
    report(a, c, TB_MOUSE_PRESS, button, col, row);
    return true;
}

/* A button a program heard go down went up. */
static void report_release(struct tb_app *a, enum tb_mouse_button button) {
    struct tb_gesture *g = &a->gesture;
    struct tb_console *c = g->reporting;
    int col = 0, row = 0;
    if (!cell_of(a, c, g->report_id, &col, &row)) {
        col = g->told_col;
        row = g->told_row;
    }
    g->held_buttons &= ~(1u << button);
    report(a, c, TB_MOUSE_RELEASE, button, col, row);
    if (g->held_buttons == 0) {
        g->reporting = NULL;
        follow(a, g->report_id);
    }
}

void tb_gesture_leave(struct tb_app *a) {
    struct tb_gesture *g = &a->gesture;
    for (int b = TB_MOUSE_LEFT; b <= TB_MOUSE_RIGHT; b++) {
        if (g->reporting != NULL && (g->held_buttons & (1u << b)) != 0) {
            g->held_buttons &= ~(1u << b);
            report(a, g->reporting, TB_MOUSE_RELEASE,
                (enum tb_mouse_button)b, g->told_col, g->told_row);
        }
    }
    g->reporting = NULL;
    g->held_buttons = 0;
    g->marking = NULL;
    g->pointer.shown = false;
    g->scroll_rest = 0.0;
    tb_go_close(&a->go);
}

/* The left button went down on the display at index. */
static void press(struct tb_app *a, size_t index, uint32_t time) {
    struct tb_gesture *g = &a->gesture;
    struct tb_view *v = &a->desk.view[index];
    struct tb_console *c = v->console;
    int col, row;
    if (!tb_view_cell(v, (int)g->pointer.x, (int)g->pointer.y, &col, &row)) {
        return;
    }
    int clicks = tb_clicks_count(&g->clicks, time, a->desk.id[index], col,
        row);
    if (!tb_console_markable(c) && !shift_held(a)) {
        if (tb_console_unmark(c)) {
            tb_app_request_draw(a);
        }
        return;
    }
    static const enum tam_vte_sel_kind kinds[] = {
        TAM_VTE_SEL_CHAR, TAM_VTE_SEL_WORD, TAM_VTE_SEL_LINE,
    };
    g->marking = c;
    g->marking_id = a->desk.id[index];
    if (tb_console_press(c, col, row, kinds[clicks - 1])) {
        tb_app_request_draw(a);
    }
}

/* The left button went up: keep what it marked. */
static void release(struct tb_app *a) {
    struct tb_gesture *g = &a->gesture;
    if (g->marking == NULL) {
        return;
    }
    char *text = tb_console_release(g->marking);
    g->marking = NULL;
    follow(a, g->marking_id);
    if (text != NULL) {
        free(g->copied);
        g->copied = text;
    }
}

/* A left click gives the keyboard to the display under the pointer, and
 * there chooses a workspace, changes the mode or closes the terminal on the
 * status line, goes to
 * the program that asks for the mouse, or starts marking text. A right click goes to such a program or pastes. The
 * middle button only goes to one: many mice make it hard to press, so
 * nothing of ours depends on it. */
void tb_gesture_button(void *ctx, uint32_t button, bool pressed,
    uint32_t time) {
    struct tb_app *a = ctx;
    struct tb_gesture *g = &a->gesture;
    struct tb_pointer_area row[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, row);
    enum tb_mouse_button which = button == BTN_LEFT ? TB_MOUSE_LEFT
        : button == BTN_MIDDLE ? TB_MOUSE_MIDDLE
        : button == BTN_RIGHT ? TB_MOUSE_RIGHT : TB_MOUSE_NO_BUTTON;
    if (!pressed) {
        if (which != TB_MOUSE_NO_BUTTON &&
            (g->held_buttons & (1u << which)) != 0) {
            report_release(a, which);
        } else if (button == BTN_LEFT) {
            release(a);
        }
        return;
    }
    int index = tb_pointer_place(&g->pointer, row, count, a->desk.focus);
    if (index < 0) {
        return;
    }
    g->pointer.shown = true;
    tb_app_request_draw(a);
    if (tb_seat_only_wakes(a, (size_t)index) || tb_cover_asks(a)) {
        return;
    }
    if (button == BTN_LEFT) {
        /* A new click takes away any mark, wherever it was. */
        for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
            if (a->desk.open[n]) {
                (void)tb_console_unmark(&a->desk.term[n]);
            }
        }
        /* Not while a program has a button down: the keyboard stays. */
        if (g->reporting == NULL) {
            tb_desk_focus_on(&a->desk, (size_t)index);
        }
    }
    if (which == TB_MOUSE_NO_BUTTON) {
        return;
    }
    if (a->go.open && g->reporting == NULL) {
        if (button == BTN_LEFT && (size_t)index < a->desk.count) {
            const struct tb_view *v = &a->desk.view[index];
            int x = (int)g->pointer.x, y = (int)g->pointer.y;
            if ((size_t)index == a->go.display) {
                int row_hit = tb_view_on_menu(v, x, y);
                if (row_hit >= 0) {
                    tb_app_go_activate(a, (size_t)row_hit);
                    return;
                }
            }
            if (tb_view_on_go(v, x, y)) {
                tb_app_go_toggle(a);
                return;
            }
        }
        tb_app_go_close(a);
        return;
    }
    if (button == BTN_LEFT && g->reporting == NULL &&
        (size_t)index < a->desk.count) {
        const struct tb_view *v = &a->desk.view[index];
        int x = (int)g->pointer.x, y = (int)g->pointer.y;
        if (tb_view_on_go(v, x, y)) {
            tb_app_go_toggle(a);
            return;
        }
        unsigned number = tb_view_on_workspace(v, x, y);
        if (number != 0) {
            tb_keyboard_run(a, (struct tb_action){
                .kind = TB_ACTION_WORKSPACE, .arg = number});
            return;
        }
        if (tb_view_on_mode(v, x, y)) {
            tb_keyboard_run(a, (struct tb_action){.kind = TB_ACTION_MODE});
            return;
        }
        /* The click has moved the keyboard here, so this is Meta+Q. */
        if (tb_view_on_close(v, x, y)) {
            tb_keyboard_run(a, (struct tb_action){.kind = TB_ACTION_CLOSE});
            return;
        }
    }
    if (button == BTN_RIGHT && g->reporting == NULL &&
        (size_t)index < a->desk.count) {
        const struct tb_view *v = &a->desk.view[index];
        int x = (int)g->pointer.x, y = (int)g->pointer.y;
        if (tb_view_on_clock(v, x, y)) {
            tb_keyboard_run(a, (struct tb_action){
                .kind = TB_ACTION_CLOCK_FORMAT});
            return;
        }
    }
    if (report_press(a, (size_t)index, which)) {
        return;
    }
    if (button == BTN_LEFT) {
        press(a, (size_t)index, time);
    } else if (button == BTN_RIGHT) {
        tb_keyboard_paste(a);
    }
}

/* Tell a program of the wheel, once a notch, when the pointer is on one of
 * its rows on the display with the keyboard. */
static void report_notches(struct tb_app *a, struct tb_console *c,
    int notches) {
    if (notches == 0) {
        return;
    }
    struct tb_pointer_area area[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, area);
    (void)tb_pointer_place(&a->gesture.pointer, area, count, a->desk.focus);
    int col = 0, row = 0;
    if (a->desk.asking || !over_cell(a, a->desk.focus, &col, &row)) {
        return;
    }
    enum tb_mouse_button way =
        notches < 0 ? TB_MOUSE_WHEEL_UP : TB_MOUSE_WHEEL_DOWN;
    for (int i = abs(notches); i > 0; i--) {
        report(a, c, TB_MOUSE_PRESS, way, col, row);
    }
}

static void report_wheel(struct tb_app *a, struct tb_console *c, int v120) {
    struct tb_pointer_area area[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, area);
    (void)tb_pointer_place(&a->gesture.pointer, area, count, a->desk.focus);
    int col = 0, row = 0;
    if (a->desk.asking || !over_cell(a, a->desk.focus, &col, &row)) {
        return;
    }
    report_notches(a, c, tb_console_notches(c, v120));
}

int tb_scroll_gather(double *rest, double dy, double step) {
    if (dy == 0.0) {
        *rest = 0.0;
        return 0;
    }
    if (step <= 0.0) {
        return 0;
    }
    *rest += dy;
    int steps = (int)(*rest / step);
    *rest -= (double)steps * step;
    return steps;
}

/* The wheel scrolls the terminal with the keyboard, wherever the pointer
 * is, or goes to its program when that asks for the mouse. */
void tb_gesture_wheel(void *ctx, int v120) {
    struct tb_app *a = ctx;
    if (tb_seat_only_wakes(a, a->desk.focus) || tb_cover_asks(a) ||
        a->go.open) {
        return;
    }
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (hears_mouse(a, c)) {
        report_wheel(a, c, v120);
    } else if (c != NULL && tb_console_wheel(c, v120)) {
        tb_app_request_draw(a);
        /* What is marked grows with what scrolls under the mouse. */
        drag(a);
    }
}

/* Two-finger and continuous scrolling: gather distance until it makes a row,
 * or a notch's worth (three rows) for a program that asks for the mouse. A
 * zero distance means the fingers lifted and drops what is left. */
void tb_gesture_scroll(void *ctx, double dy) {
    struct tb_app *a = ctx;
    struct tb_gesture *g = &a->gesture;
    if (dy == 0.0) {
        g->scroll_rest = 0.0;
        return;
    }
    if (tb_seat_only_wakes(a, a->desk.focus) || tb_cover_asks(a) ||
        a->go.open) {
        g->scroll_rest = 0.0;
        return;
    }
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (c == NULL) {
        g->scroll_rest = 0.0;
        return;
    }
    double row_px = 16.0;
    if (a->desk.focus < a->desk.count &&
        a->desk.view[a->desk.focus].font.cell_h > 0) {
        row_px = (double)a->desk.view[a->desk.focus].font.cell_h;
    }
    if (hears_mouse(a, c)) {
        int notches = tb_scroll_gather(&g->scroll_rest, dy, row_px * 3.0);
        if (notches != 0) {
            report_notches(a, c, notches);
        }
    } else if (tb_console_markable(c)) {
        int rows = tb_scroll_gather(&g->scroll_rest, dy, row_px);
        if (rows != 0 && tb_console_scroll(c, -rows)) {
            tb_app_request_draw(a);
            drag(a);
        }
    } else {
        g->scroll_rest = 0.0;
    }
}

void tb_gesture_forget(struct tb_app *a, const struct tb_console *c) {
    struct tb_gesture *g = &a->gesture;
    if (g->marking == c) {
        g->marking = NULL;
    }
    if (g->reporting == c) {
        g->reporting = NULL;
        g->held_buttons = 0;
    }
    if (g->told == c) {
        g->told = NULL;
    }
    if (tb_desk_focused(&a->desk) == c) {
        g->scroll_rest = 0.0;
    }
}
