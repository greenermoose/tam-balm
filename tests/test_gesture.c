/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The mouse's rules, on two displays of different heights, with real
 * programs and neither a graphics card nor a mouse. */
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/app.h"

enum { SMALL = 0, LARGE = 1 };
static const int widths[2] = {320, 640}, heights[2] = {200, 400};

static struct tb_app app;
static struct tb_gesture *const g = &app.gesture;
static uint32_t clock_ms;

static void click(uint32_t button, bool pressed) {
    tb_gesture_button(&app, button, pressed, clock_ms);
    clock_ms += pressed ? 0 : 1000; /* never a double click */
}

/* Put the pointer over a cell of a display, as a mouse would get there. */
static void go(size_t display, int col, int row) {
    const struct tb_view *v = &app.desk.view[display];
    double x = v->pad + (col + 0.5) * v->font.cell_w;
    double y = v->status_h + v->pad + (row + 0.5) * v->font.cell_h;
    if (display == LARGE) {
        x += widths[SMALL];
    }
    /* The rows of displays stand on one line. */
    double top = heights[LARGE] - heights[display];
    tb_gesture_jump(&app, x / (widths[SMALL] + widths[LARGE]),
        (top + y) / heights[LARGE]);
}

static void feed(size_t terminal, const char *text) {
    tam_vte_term_feed(&app.desk.term[terminal].term, text, strlen(text));
}

static void check_focus(void) {
    go(SMALL, 2, 2);
    CHECK(g->pointer.shown && app.desk.focus == SMALL);
    go(LARGE, 2, 2);
    CHECK(app.desk.focus == LARGE);
    /* A nudge does not undo the keys that move the keyboard. */
    tb_desk_focus_on(&app.desk, SMALL);
    tb_gesture_motion(&app, 1, 1);
    CHECK(app.desk.focus == SMALL);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(app.desk.focus == LARGE && g->marking == NULL &&
        g->copied == NULL);
}

static void check_marking(void) {
    struct tb_console *c = &app.desk.term[SMALL];
    feed(SMALL, "\033[H\033[2Jzero\r\none\r\ntwo\r\nthree\r\nfour");
    go(SMALL, 0, 1);
    click(BTN_LEFT, true);
    CHECK(g->marking == c);
    go(SMALL, 2, 2);
    click(BTN_LEFT, false);
    CHECK(g->marking == NULL && g->copied != NULL &&
        strcmp(g->copied, "one\ntwo") == 0);

    /* Onto the taller display, level: still the same row. The keyboard
     * waits for the button to go up. */
    go(SMALL, 0, 1);
    click(BTN_LEFT, true);
    tb_gesture_motion(&app, widths[SMALL], 0);
    CHECK(g->pointer.id == app.desk.id[LARGE] && app.desk.focus == SMALL);
    CHECK(c->sel.active && c->sel.by == 1);
    click(BTN_LEFT, false);
    CHECK(app.desk.focus == LARGE && strcmp(g->copied, "one") == 0);

    /* And from the taller one to the shorter, off its left side. */
    c = &app.desk.term[LARGE];
    int row = c->term.rows - 3;
    go(LARGE, 4, row);
    click(BTN_LEFT, true);
    tb_gesture_motion(&app, -widths[SMALL], 0);
    CHECK(g->pointer.id == app.desk.id[SMALL]);
    CHECK(c->sel.active && c->sel.by == row && c->sel.bx == 0);
    click(BTN_LEFT, false);
}

/* Read what the terminal's program sends back until it has been quiet for
 * a moment. */
static void hear_echo(struct tb_console *c) {
    struct pollfd p = {.fd = c->pty.master, .events = POLLIN};
    while (poll(&p, 1, 200) > 0 && tb_console_read(c)) {
    }
}

/* A right click pastes, once, into the terminal with the keyboard. The
 * middle button does nothing here: it is hard to press on many mice. */
static void check_paste(void) {
    struct tb_console *c = &app.desk.term[SMALL];
    feed(SMALL, "\033[H\033[2Jword");
    go(SMALL, 0, 0);
    click(BTN_LEFT, true);
    go(SMALL, 3, 0);
    click(BTN_LEFT, false);
    CHECK(strcmp(g->copied, "word") == 0);
    feed(SMALL, "\033[H\033[2J");
    click(BTN_MIDDLE, true);
    click(BTN_MIDDLE, false);
    hear_echo(c);
    CHECK(c->term.cx == 0);
    click(BTN_RIGHT, true);
    click(BTN_RIGHT, false);
    hear_echo(c);
    CHECK(c->term.cx == 4);
}

static void check_program(void) {
    struct tb_console *c = &app.desk.term[SMALL];
    feed(SMALL, "\033[?1002h\033[?1006h");
    go(SMALL, 3, 1);
    click(BTN_LEFT, true);
    CHECK(g->reporting == c && g->marking == NULL && g->told == c &&
        g->told_col == 3 && g->told_row == 1);
    /* It hears of the drag past its side, and keeps the keyboard. */
    tb_gesture_motion(&app, widths[SMALL], 0);
    CHECK(g->told_row == 1 && g->told_col == c->term.cols - 1);
    CHECK(app.desk.focus == SMALL);
    /* Another button goes where the first one went. */
    click(BTN_RIGHT, true);
    CHECK(g->reporting == c && g->held_buttons == 5u);
    click(BTN_LEFT, false);
    CHECK(g->reporting == c && app.desk.focus == SMALL);
    click(BTN_RIGHT, false);
    CHECK(g->reporting == NULL && app.desk.focus == LARGE);

    /* Shift keeps the mouse for us. */
    go(SMALL, 0, 1);
    tb_keyboard_key(&app, KEY_LEFTSHIFT, true);
    click(BTN_LEFT, true);
    CHECK(g->marking == c && g->reporting == NULL);
    click(BTN_LEFT, false);
    tb_keyboard_key(&app, KEY_LEFTSHIFT, false);

    /* Leaving lets go of the button, and hides the pointer. */
    click(BTN_LEFT, true);
    CHECK(g->reporting == c);
    tb_gesture_leave(&app);
    CHECK(g->reporting == NULL && g->held_buttons == 0 &&
        !g->pointer.shown);
    click(BTN_LEFT, false);
    /* So does the end of the program. */
    go(SMALL, 0, 1);
    click(BTN_LEFT, true);
    tb_gesture_forget(&app, c);
    CHECK(g->reporting == NULL && g->told == NULL && g->held_buttons == 0);
    click(BTN_LEFT, false);
    feed(SMALL, "\033[?1002l\033[?1006l");
}

static void check_wheel(void) {
    struct tb_console *c = &app.desk.term[SMALL];
    for (int i = 0; i < 100; i++) {
        feed(SMALL, "line\r\n");
    }
    go(SMALL, 0, 0);
    tb_gesture_wheel(&app, -120);
    CHECK(c->term.view_offset == 3);
    /* The terminal with the keyboard, wherever the pointer is. */
    tb_desk_focus_on(&app.desk, LARGE);
    tb_gesture_wheel(&app, -120);
    CHECK(c->term.view_offset == 3);
    tb_desk_focus_on(&app.desk, SMALL);
    tb_gesture_wheel(&app, 120);
    CHECK(c->term.view_offset == 0);
}

/* Read raw echoed bytes from the PTY until quiet, for inspecting mouse
 * reports sent to /bin/cat. */
static size_t read_echo(struct tb_console *c, char *buf, size_t size) {
    size_t used = 0;
    struct pollfd p = {.fd = c->pty.master, .events = POLLIN};
    while (used + 1 < size && poll(&p, 1, 100) > 0) {
        ssize_t n = read(c->pty.master, buf + used, size - 1 - used);
        if (n <= 0) {
            break;
        }
        used += (size_t)n;
    }
    buf[used] = '\0';
    return used;
}

static int count_substr(const char *haystack, const char *needle) {
    int count = 0;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; (p = strstr(p, needle)) != NULL;
        p += nlen) {
        count++;
    }
    return count;
}

static void check_scroll(void) {
    /* Pure distance gathering: both directions, reversal, lift, bad step. */
    double rest = 0.0;
    CHECK(tb_scroll_gather(&rest, -6.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, -6.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, -6.0, 16.0) == -1);
    CHECK(tb_scroll_gather(&rest, -14.0, 16.0) == -1);
    CHECK(tb_scroll_gather(&rest, 10.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, 10.0, 16.0) == 1);
    CHECK(tb_scroll_gather(&rest, 30.0, 16.0) == 2);
    /* Change of direction cancels the remainder first. */
    rest = 0.0;
    CHECK(tb_scroll_gather(&rest, -10.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, 12.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, 15.0, 16.0) == 1);
    /* Lifting the fingers (0) drops what is left. */
    rest = 0.0;
    CHECK(tb_scroll_gather(&rest, -15.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, 0.0, 16.0) == 0 && rest == 0.0);
    CHECK(tb_scroll_gather(&rest, -10.0, 16.0) == 0);
    CHECK(tb_scroll_gather(&rest, -16.0, 0.0) == 0);
    CHECK(tb_scroll_gather(&rest, -16.0, -1.0) == 0);

    /* Two-finger/continuous scroll on a terminal: one row per cell_h. */
    struct tb_console *c = &app.desk.term[SMALL];
    double row = (double)app.desk.view[SMALL].font.cell_h;
    CHECK(row > 0.0);
    tb_desk_focus_on(&app.desk, SMALL);
    go(SMALL, 1, 1);
    tb_gesture_scroll(&app, 0.0);
    CHECK(c->term.view_offset == 0);

    tb_gesture_scroll(&app, -row * 0.4);
    tb_gesture_scroll(&app, -row * 0.4);
    CHECK(c->term.view_offset == 0);
    tb_gesture_scroll(&app, -row * 0.4);
    CHECK(c->term.view_offset == 1);
    tb_gesture_scroll(&app, -row * 0.8);
    CHECK(c->term.view_offset == 2);

    /* Reversing direction scrolls back down. */
    tb_gesture_scroll(&app, row * 0.5);
    CHECK(c->term.view_offset == 2);
    tb_gesture_scroll(&app, row * 0.6);
    CHECK(c->term.view_offset == 1);

    /* Lifting drops the remainder so the next gesture starts fresh. */
    tb_gesture_scroll(&app, -row * 0.9);
    CHECK(c->term.view_offset == 1);
    tb_gesture_scroll(&app, 0.0);
    tb_gesture_scroll(&app, -row * 0.5);
    CHECK(c->term.view_offset == 1);
    tb_gesture_scroll(&app, 0.0);
    tb_gesture_scroll(&app, row * 2.0);
    tb_gesture_scroll(&app, 0.0);
    CHECK(c->term.view_offset == 0);

    /* A program that asks for the mouse gets one report per notch (3 rows). */
    char buf[256];
    (void)read_echo(c, buf, sizeof(buf));
    feed(SMALL, "\033[?1000h\033[?1006h");
    tb_gesture_scroll(&app, -row * 2.0);
    CHECK(read_echo(c, buf, sizeof(buf)) == 0);
    tb_gesture_scroll(&app, -row * 1.5);
    (void)read_echo(c, buf, sizeof(buf));
    CHECK(count_substr(buf, "[<64;") == 1);
    tb_gesture_scroll(&app, 0.0);
    tb_gesture_scroll(&app, row * 6.0);
    (void)read_echo(c, buf, sizeof(buf));
    CHECK(count_substr(buf, "[<65;") == 2);
    tb_gesture_scroll(&app, 0.0);

    /* Holding Shift withholds two-finger scroll reports from the program,
     * matching tb_gesture_wheel. */
    tb_keyboard_key(&app, KEY_LEFTSHIFT, true);
    tb_gesture_scroll(&app, -row * 3.0);
    CHECK(c->term.view_offset == 0);
    CHECK(read_echo(c, buf, sizeof(buf)) == 0);
    tb_gesture_scroll(&app, 0.0);
    tb_keyboard_key(&app, KEY_LEFTSHIFT, false);
    feed(SMALL, "\033[?1000l\033[?1006l");

    /* A lift does not wake a blank display; movement wakes without scrolling. */
    struct tb_output *o = app.seat.card.outputs;
    app.seat.card.count = 2;
    o[SMALL].blank = true;
    tb_gesture_scroll(&app, 0.0);
    CHECK(o[SMALL].blank);
    tb_gesture_scroll(&app, -row * 2.0);
    CHECK(!o[SMALL].blank && c->term.view_offset == 0);
    tb_gesture_scroll(&app, 0.0);
    app.seat.card.count = 0;
}

/* On a blank display a click or the wheel only wakes it. */
static void check_blank(void) {
    struct tb_console *c = &app.desk.term[LARGE];
    for (int i = 0; i < 100; i++) {
        feed(LARGE, "line\r\n");
    }
    go(LARGE, 0, 1);
    tb_desk_focus_on(&app.desk, SMALL);
    struct tb_output *o = app.seat.card.outputs;
    app.seat.card.count = 2; /* not ours to draw on, so nothing is */
    o[LARGE].blank = true;
    click(BTN_LEFT, true);
    CHECK(!o[LARGE].blank && app.desk.focus == SMALL && g->marking == NULL);
    click(BTN_LEFT, false);
    tb_desk_focus_on(&app.desk, LARGE);
    o[LARGE].blank = true;
    tb_gesture_wheel(&app, -120);
    CHECK(!o[LARGE].blank && c->term.view_offset == 0);
    tb_gesture_wheel(&app, -120);
    CHECK(c->term.view_offset == 3);
    app.seat.card.count = 0;
}

/* A click on a workspace's number shows it, as its key does, and leaves the
 * keyboard on the display clicked. */
static void check_workspace_click(void) {
    const struct tb_view *v = &app.desk.view[LARGE];
    for (unsigned number = 2; number >= 1; number--) {
        /* The middle of the number, on the status line. */
        go(LARGE, TB_VIEW_WS_COL + 3 * (int)number - 2, 0);
        tb_gesture_motion(&app, 0, -v->font.cell_h);
        CHECK(tb_view_on_workspace(v, (int)g->pointer.x,
            (int)g->pointer.y) == number);
        click(BTN_LEFT, true);
        click(BTN_LEFT, false);
        CHECK(tb_ws_selected(&app.desk.ws, SMALL) == number &&
            tb_ws_selected(&app.desk.ws, LARGE) == number);
        CHECK(app.desk.focus == LARGE && g->marking == NULL);
    }
}

static void check_mode_click(void) {
    char dir[] = "/tmp/tam-balm-gesture-XXXXXX", path[96];
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_STATE_HOME", dir, 1);
    const struct tb_view *v = &app.desk.view[LARGE];
    /* The mode follows Go and the workspaces: three columns each, then two. */
    int col = TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2;
    go(LARGE, col, 0);
    tb_gesture_motion(&app, 0, -v->font.cell_h);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(app.desk.ws.mode == TB_WS_MIRROR && app.desk.focus == LARGE);
    snprintf(path, sizeof(path), "%s/tam-balm/mode", dir);
    CHECK(unlink(path) == 0);
    snprintf(path, sizeof(path), "%s/tam-balm", dir);
    CHECK(rmdir(path) == 0 && rmdir(dir) == 0);
}

/* A click on the X closes the terminal of the display clicked, not the one
 * that had the keyboard. */
static void check_close_click(void) {
    const struct tb_view *v = &app.desk.view[LARGE];
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    /* The mode click left both showing one terminal. */
    tb_ws_set_mode(&app.desk.ws, TB_WS_TUPLE);
    tb_desk_workspace(&app.desk, 1);
    go(LARGE, cols - 2, 0);
    tb_gesture_motion(&app, 0, -v->font.cell_h);
    tb_desk_focus_on(&app.desk, SMALL);
    struct tb_console *keep = app.desk.view[SMALL].console;
    struct tb_console *gone = v->console;
    CHECK(gone != NULL && gone != keep);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(v->console == NULL && app.desk.view[SMALL].console == keep);
    CHECK(app.desk.focus == LARGE && g->marking == NULL);
}

/* Clicking Go opens the menu, hovering selects rows, clicking outside closes
 * without marking text, and clicking Quit to shell asks to quit. */
static void check_go_click(void) {
    CHECK(tb_go_load(&app.go, NULL, "") == 0);
    CHECK(app.go.count == 1 && app.go.entries[0].kind == TB_GO_QUIT);

    const struct tb_view *v = &app.desk.view[LARGE];
    go(LARGE, 1, 0);
    tb_gesture_motion(&app, 0, -v->font.cell_h);
    CHECK(tb_view_on_go(v, (int)g->pointer.x, (int)g->pointer.y));

    /* Click Go -> opens on LARGE. */
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(app.go.open && app.go.display == LARGE);
    tb_app_draw(&app);
    CHECK(v->menu_open && v->menu_count == 1);

    /* Click outside -> dismisses cleanly without marking. */
    go(LARGE, 20, 5);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(!app.go.open && g->marking == NULL);

    /* Reopen and click row 0 ("Quit to shell") -> asks to quit. */
    go(LARGE, 1, 0);
    tb_gesture_motion(&app, 0, -v->font.cell_h);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(app.go.open);
    tb_app_draw(&app);

    go(LARGE, 1, 0);
    /* Move pointer onto row 0 of the dropdown (just below status_h). */
    tb_gesture_motion(&app, 0, -v->pad);
    CHECK(tb_view_on_menu(v, (int)g->pointer.x, (int)g->pointer.y) == 0);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    CHECK(!app.go.open && app.desk.asking);
    tb_desk_ask(&app.desk, false);
}

int main(void) {
    char err[256] = "";
    if (tam_vte_font_find(NULL) == NULL) {
        puts("test_gesture: skipped, no font installed");
        return 0;
    }
    char *const argv[] = {"/bin/cat", NULL};
    tb_app_init(&app, argv);
    tb_keyboard_init(&app.keyboard, NULL);
    app.loop = tam_loop_new();
    CHECK(app.loop != NULL);
    /* With no display the mouse does nothing. */
    tb_gesture_motion(&app, 5, 5);
    click(BTN_LEFT, true);
    click(BTN_LEFT, false);
    tb_gesture_wheel(&app, 120);
    CHECK(!g->pointer.placed);

    struct tb_desk_display list[2];
    for (size_t i = 0; i < 2; i++) {
        list[i] = (struct tb_desk_display){.id = (uint32_t)(30 + i),
            .generation = 1, .cfg = {.font_pt = 10, .dpi = 96,
            .width = widths[i], .height = heights[i]}};
    }
    CHECK(tb_desk_set_displays(&app.desk, list, 2, err, sizeof(err)) == 0);
    CHECK(tb_desk_start(&app.desk, SMALL, err, sizeof(err)) == 0);
    CHECK(app.desk.open[SMALL] && app.desk.open[LARGE] && !app.unwatched);

    check_focus();
    check_marking();
    check_paste();
    check_program();
    check_wheel();
    check_scroll();
    check_blank();
    check_workspace_click();
    check_mode_click();
    check_go_click();
    check_close_click(); /* last: it closes a terminal */

    tb_keyboard_stop_repeat(&app);
    tb_app_free(&app);
    tb_seat_close(&app); /* nothing was taken */
    tam_loop_free(app.loop);
    while (waitpid(-1, NULL, 0) > 0) {
    }
    CHECK_DONE("test_gesture");
}
