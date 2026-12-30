/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Three displays of two sizes, with real programs and no graphics card. */
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "check.h"
#include "tam-balm/desk.h"

static int opened;

static void on_opened(void *ctx, size_t index) {
    (void)ctx;
    (void)index;
    opened++;
}

/* The terminal each display shows, numbered from 1; 0 for an empty one. */
static unsigned shows(struct tb_desk *d) {
    unsigned all = 0;
    for (size_t i = 0; i < d->count; i++) {
        struct tb_console *c = d->view[i].console;
        all = all * 10 + (c != NULL ? (unsigned)(c - d->term) + 1 : 0);
    }
    return all;
}

static void reap(struct tb_desk *d, size_t index) {
    pid_t pid = d->term[index].pty.pid;
    size_t left = tb_desk_close(d, index);
    (void)left;
    CHECK(waitpid(pid, NULL, 0) == pid);
}

static const int widths[3] = {320, 640, 480}, heights[3] = {200, 400, 300};

/* Plug in the displays named by their digits, left to right: "13". */
static int plug(struct tb_desk *d, const char *which, char *err,
    size_t errlen) {
    struct tb_desk_display list[3];
    size_t n = 0;
    for (; *which != '\0'; which++, n++) {
        int i = *which - '1';
        list[n] = (struct tb_desk_display){.id = (uint32_t)(30 + i),
            .generation = 1, .cfg = {.font_pt = 10, .dpi = 96,
            .width = widths[i], .height = heights[i]}};
    }
    return tb_desk_set_displays(d, list, n, err, errlen);
}

/* The pointer comes and goes and leaves the picture as it was. */
static void check_pointer(struct tb_view *v) {
    static uint32_t plain[480 * 300], pointed[480 * 300];
    size_t pitch = 480 * sizeof(plain[0]);
    v->stale_all[0] = true;
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, plain, pitch);
    memcpy(pointed, plain, sizeof(plain));
    /* Over the status line, the middle and past the corner. */
    static const int at[][2] = {{2, 2}, {240, 140}, {470, 295}, {100, 9}};
    for (size_t i = 0; i < sizeof(at) / sizeof(at[0]); i++) {
        tb_view_pointer(v, at[i][0], at[i][1]);
        CHECK(tb_view_stale(v, 0));
        tb_view_draw(v, 0, pointed, pitch);
        CHECK(!tb_view_stale(v, 0));
        CHECK(pointed[at[i][1] * 480 + at[i][0]] == 0xff000000u);
        CHECK(memcmp(plain, pointed, sizeof(plain)) != 0);
    }
    tb_view_pointer(v, -1, -1);
    CHECK(tb_view_stale(v, 0));
    tb_view_draw(v, 0, pointed, pitch);
    CHECK(memcmp(plain, pointed, sizeof(plain)) == 0);

    /* The pointer goes back to where the hidden buffer still has it. That
     * buffer must be shown all the same. */
    tb_view_draw(v, 1, pointed, pitch);
    tb_view_pointer(v, 2, 2);
    tb_view_draw(v, 0, pointed, pitch);
    tb_view_pointer(v, -1, -1);
    CHECK(tb_view_stale(v, 1));
    tb_view_draw(v, 1, pointed, pitch);
    CHECK(!tb_view_stale(v, 1));
}

/* What a click would act on stands out under the pointer, and only while it
 * is there. */
static void check_hover(struct tb_view *v) {
    static uint32_t plain[480 * 300], over[480 * 300];
    size_t pitch = 480 * sizeof(plain[0]);
    /* The second number's left edge, which the arrow at the right of the
     * same number does not cover. */
    int left = v->pad + (TB_VIEW_WS_COL + 3) * v->font.cell_w;
    int y = v->status_h / 2;
    int x = left + 2 * v->font.cell_w;
    CHECK(tb_view_on_go(v, v->pad, y));
    CHECK(tb_view_on_workspace(v, left, y) == 2);
    CHECK(tb_view_on_workspace(v, left - 1, y) == 1);
    CHECK(tb_view_on_workspace(v, left, v->status_h) == 0);
    CHECK(tb_view_on_workspace(v,
        v->pad + (TB_VIEW_WS_COL + 3 * (int)v->workspaces) * v->font.cell_w,
        y) == 0);
    v->stale_all[0] = true;
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, plain, pitch);
    memcpy(over, plain, sizeof(plain)); /* only what changes is drawn */
    tb_view_pointer(v, x, y);
    tb_view_draw(v, 0, over, pitch);
    CHECK(over[left] != plain[left]);
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, over, pitch);
    CHECK(memcmp(plain, over, sizeof(plain)) == 0);

    /* The mode's name too: its first letter's cell, the pointer further
     * along it. */
    left = v->pad + (TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2) *
        v->font.cell_w;
    CHECK(tb_view_on_mode(v, left, y));
    tb_view_pointer(v, left + 2 * v->font.cell_w, y);
    tb_view_draw(v, 0, over, pitch);
    CHECK(over[left] != plain[left]);
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, over, pitch);
    CHECK(memcmp(plain, over, sizeof(plain)) == 0);
}

/* The X at the right of the status line: three columns, only over a
 * terminal, lighter under the pointer, and kept when the name no longer
 * fits. */
static void check_close(struct tb_view *v) {
    static uint32_t plain[640 * 400], over[640 * 400];
    size_t pitch = (size_t)v->width * sizeof(plain[0]);
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int left = v->pad + (cols - 3) * v->font.cell_w;
    int end = v->pad + cols * v->font.cell_w, y = v->status_h / 2;
    CHECK(tb_view_on_close(v, left, y) && tb_view_on_close(v, end - 1, y));
    CHECK(!tb_view_on_close(v, left - 1, y) && !tb_view_on_close(v, end, y));
    CHECK(!tb_view_on_close(v, left, v->status_h));

    v->stale_all[0] = true;
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, plain, pitch);
    memcpy(over, plain, (size_t)v->height * pitch);
    tb_view_pointer(v, left + 2 * v->font.cell_w, y);
    tb_view_draw(v, 0, over, pitch);
    CHECK(over[left] != plain[left]);
    tb_view_pointer(v, -1, -1);
    tb_view_draw(v, 0, over, pitch);
    CHECK(memcmp(plain, over, (size_t)v->height * pitch) == 0);

    tb_view_ask(v, "?");
    CHECK(!tb_view_on_close(v, left, y));
    tb_view_ask(v, "");

    /* Room for the X and not the name. */
    int width = v->width;
    int narrow = TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2 +
        (int)strlen(v->mode) + 3;
    v->width = 2 * v->pad + narrow * v->font.cell_w;
    CHECK(tb_view_on_close(v, v->pad + (narrow - 1) * v->font.cell_w, y));
    v->width -= v->font.cell_w; /* nor for the X */
    CHECK(!tb_view_on_close(v, v->pad + (narrow - 2) * v->font.cell_w, y));
    v->width = width;

    struct tb_console *c = v->console;
    tb_view_attach(v, NULL);
    CHECK(!tb_view_on_close(v, left, y));
    tb_view_attach(v, c);
}

/* The tags each display's line stands for, and the help box. */
static void check_tags(struct tb_desk *d) {
    for (unsigned i = 0; i < 3; i++) {
        struct tb_view *v = &d->view[i];
        CHECK(v->first_tag == i + 1 && v->tag_step == 3);
        CHECK(v->open_tags == 7u);
    }

    static uint32_t plain[640 * 400], over[640 * 400];
    struct tb_view *v = &d->view[1];
    size_t pitch = (size_t)v->width * sizeof(plain[0]);
    size_t size = (size_t)v->height * pitch;
    int cw = v->font.cell_w, y = v->status_h / 2;
    v->stale_all[0] = true;
    tb_view_pointer(v, -1, -1);
    tb_desk_tips(d);
    tb_view_draw(v, 0, plain, pitch);

    /* Hovering Go shows its help box. */
    tb_view_pointer(v, v->pad + cw, y);
    tb_desk_tips(d);
    CHECK(strncmp(v->tip[0], "Go menu:", 8) == 0);
    CHECK(strstr(v->tip[1], "Meta+Space") != NULL);

    /* The second number here is tag 5, which no terminal has yet. */
    tb_view_pointer(v, v->pad + (TB_VIEW_WS_COL + 4) * cw, y);
    tb_desk_tips(d);
    CHECK(strcmp(v->tip[0], "Tag 5: no terminal") == 0);
    CHECK(strcmp(v->tip[1], "Not shown on a display") == 0);
    CHECK(strcmp(v->tip[2], "Click or Meta+2 shows tags 4, 5, 6") == 0);
    CHECK(d->view[0].tip[0][0] == '\0');
    memcpy(over, plain, size);
    tb_view_draw(v, 0, over, pitch);
    size_t under = (size_t)(v->status_h * 2) * (size_t)v->width +
        (size_t)(v->pad + (TB_VIEW_WS_COL + 4) * cw);
    CHECK(over[under] != plain[under]);

    /* The first is the tag it shows now. */
    tb_view_pointer(v, v->pad + (TB_VIEW_WS_COL + 1) * cw, y);
    tb_desk_tips(d);
    CHECK(strncmp(v->tip[0], "Tag 2: ", 7) == 0);
    CHECK(strncmp(v->tip[1], "Shown on: center", 16) == 0);

    tb_view_pointer(v, v->pad + (TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2) *
        cw, y);
    tb_desk_tips(d);
    CHECK(strncmp(v->tip[0], "Tuple:", 4) == 0);
    CHECK(strcmp(v->tip[1], "Click or Meta+Shift+M changes to Mirror") == 0);

    /* Gone with the pointer, leaving the picture as it was. */
    tb_view_pointer(v, -1, -1);
    tb_desk_tips(d);
    CHECK(v->tip[0][0] == '\0');
    tb_view_draw(v, 0, over, pitch);
    CHECK(memcmp(plain, over, size) == 0);
}

/* Centered clock on the status line, calendar hover popup, format cycling,
 * and narrow-display collision priority (title drops before clock, clock
 * drops before X). */
static void check_clock(struct tb_desk *d) {
    static uint32_t plain[640 * 400], over[640 * 400];
    struct tb_view *v = &d->view[1];
    size_t pitch = (size_t)v->width * sizeof(plain[0]);
    size_t size = (size_t)v->height * pitch;
    int cw = v->font.cell_w, y = v->status_h / 2;

    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11;
    tm.tm_mday = 29;
    tm.tm_wday = 2;
    tm.tm_hour = 13;
    tm.tm_min = 2;
    tm.tm_yday = 362;
    tb_desk_clock(d, &tm);
    CHECK(strcmp(v->clock, "Tue 29 Dec 13:02") == 0);

    int cols = (v->width - 2 * v->pad) / cw;
    int clen = (int)strlen(v->clock);
    int ccol = (cols - clen) / 2;
    int cx = v->pad + ccol * cw;
    CHECK(tb_view_on_clock(v, cx, y));
    CHECK(tb_view_on_clock(v, cx + clen * cw - 1, y));
    CHECK(!tb_view_on_clock(v, cx - 1, y));
    CHECK(!tb_view_on_clock(v, cx + clen * cw, y));

    v->stale_all[0] = true;
    tb_view_pointer(v, -1, -1);
    tb_desk_tips(d);
    tb_view_draw(v, 0, plain, pitch);

    /* Hovering the clock highlights it and opens the month calendar popup. */
    tb_view_pointer(v, cx + 2 * cw, y);
    tb_desk_tips(d);
    CHECK(strstr(v->tip[0], "December 2026") != NULL);
    CHECK(strcmp(v->tip[1], "Su Mo Tu We Th Fr Sa") == 0);
    CHECK(strstr(v->tip[6], "\033[1;30;46m29\033[22;97;48;5;238m") != NULL);
    CHECK(strcmp(v->tip[7], "Right-click: format") == 0);
    memcpy(over, plain, size);
    tb_view_draw(v, 0, over, pitch);
    CHECK(over[cx] != plain[cx]);
    size_t under = (size_t)(v->status_h * 3) * (size_t)v->width +
        (size_t)(cx + 2 * cw);
    CHECK(over[under] != plain[under]);

    /* Leaving the clock clears the popup and restores the frame. */
    tb_view_pointer(v, -1, -1);
    tb_desk_tips(d);
    CHECK(v->tip[0][0] == '\0');
    tb_view_draw(v, 0, over, pitch);
    CHECK(memcmp(plain, over, size) == 0);

    /* Cycling formats updates the status-line clock text. */
    tb_desk_cycle_clock_format(d);
    CHECK(strcmp(v->clock, "Tue 29 Dec 1:02 PM") == 0);
    for (int i = 1; i < TB_CLOCK_FORMAT_COUNT; i++) {
        tb_desk_cycle_clock_format(d);
    }
    CHECK(strcmp(v->clock, "Tue 29 Dec 13:02") == 0);

    /* Narrow display: clock stays when title no longer fits, and drops
     * before X when even narrower. */
    int saved_w = v->width;
    int left = TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2 +
        (int)strlen(v->mode);
    int mid_cols = 2 * (left + 2) + clen;
    v->width = 2 * v->pad + mid_cols * cw;
    int mid_x = v->pad + ((mid_cols - clen) / 2) * cw;
    CHECK(tb_view_on_clock(v, mid_x, y));
    CHECK(tb_view_on_close(v, v->pad + (mid_cols - 1) * cw, y));

    int tight_cols = left + 5;
    v->width = 2 * v->pad + tight_cols * cw;
    CHECK(!tb_view_on_clock(v, v->pad + (tight_cols / 2) * cw, y));
    CHECK(tb_view_on_close(v, v->pad + (tight_cols - 1) * cw, y));
    v->width = saved_w;

    tb_desk_clock(d, NULL);
}

int main(void) {
    char err[256] = "";
    if (tam_vte_font_find(NULL) == NULL) {
        puts("test_desk: skipped, no font installed");
        return 0;
    }
    char *const argv[] = {"/bin/cat", NULL};
    static struct tb_desk d;
    tb_desk_init(&d, argv, on_opened, NULL);
    CHECK(plug(&d, "123", err, sizeof(err)) == 0);
    CHECK(opened == 0);
    /* Tuple mode: one terminal each, started as they are shown. */
    CHECK(tb_desk_start(&d, 1, err, sizeof(err)) == 0);
    CHECK(opened == 3 && shows(&d) == 123);
    CHECK(tb_desk_focused(&d) == &d.term[1]);
    CHECK(d.view[1].focused && !d.view[0].focused && !d.view[2].focused);
    check_tags(&d);
    check_clock(&d);
    /* Each takes its own display's size. */
    CHECK(d.term[0].term.cols < d.term[2].term.cols &&
        d.term[2].term.cols < d.term[1].term.cols);
    CHECK(d.term[0].term.rows < d.term[1].term.rows);

    tb_desk_focus(&d, 1);
    CHECK(tb_desk_focused(&d) == &d.term[2] && d.view[2].focused);
    tb_desk_focus(&d, 1);
    CHECK(tb_desk_focused(&d) == &d.term[0]);
    tb_desk_focus(&d, -1);
    CHECK(tb_desk_focused(&d) == &d.term[2]);

    tb_desk_workspace(&d, 2);
    CHECK(opened == 6 && shows(&d) == 456);
    tb_desk_back(&d);
    CHECK(opened == 6 && shows(&d) == 123);
    tb_desk_workspace(&d, 4); /* three displays have three workspaces */
    CHECK(shows(&d) == 123);

    /* Closing leaves the display empty until its number is chosen. */
    reap(&d, 2);
    CHECK(shows(&d) == 120 && tb_desk_focused(&d) == NULL && opened == 6);
    /* The empty display says how to go on. */
    CHECK(strcmp(d.view[2].note[1], "Meta+1 opens one.") == 0);
    CHECK(strstr(d.view[2].note[2], "Meta+period") != NULL);
    CHECK(d.view[0].note[0][0] == '\0');
    /* The question is on every display, and goes away again. */
    tb_desk_ask(&d, true);
    CHECK(d.view[0].ask[0] != '\0' &&
        strcmp(d.view[0].ask, d.view[2].ask) == 0);
    CHECK(strstr(d.view[0].ask, "Enter quits") != NULL);
    tb_desk_ask(&d, false);
    CHECK(d.view[0].ask[0] == '\0' && d.view[2].ask[0] == '\0');
    static uint32_t pixels[480 * 300];
    tb_view_draw(&d.view[2], 0, pixels, 480 * sizeof(pixels[0]));
    size_t ink = 0, leaf_px = 0, trunk_px = 0;
    for (size_t i = 0; i < 480 * 300; i++) {
        uint32_t px = pixels[i];
        ink += px != pixels[0];
        unsigned r = (px >> 16) & 0xffu;
        unsigned g = (px >> 8) & 0xffu;
        unsigned b = px & 0xffu;
        if (i >= (size_t)d.view[2].status_h * 480 && px != pixels[0]) {
            if (g > r + 10 && g > b + 10 && g < 128) {
                leaf_px++;
            } else if (r > g + 5 && g > b + 5 && r < 128) {
                trunk_px++;
            }
        }
    }
    CHECK(ink > 0 && leaf_px > 0 && trunk_px > 0 && !d.view[2].stale_all[0]);
    check_pointer(&d.view[2]);
    tb_desk_focus(&d, 1);
    CHECK(shows(&d) == 120 && opened == 6);
    CHECK(strstr(d.view[2].note[2], "another display") != NULL &&
        d.view[2].stale_all[0]);
    tb_desk_workspace(&d, 1);
    CHECK(shows(&d) == 123 && opened == 7);
    check_pointer(&d.view[2]); /* over a terminal too */
    check_hover(&d.view[2]);
    check_close(&d.view[2]);
    tb_desk_focus_on(&d, 0);
    CHECK(tb_desk_focused(&d) == &d.term[0] && d.view[0].focused);
    tb_desk_focus_on(&d, 9);
    CHECK(tb_desk_focused(&d) == &d.term[0]);

    /* A terminal shown everywhere fits the smallest display. */
    int small_cols = d.term[0].term.cols, small_rows = d.term[0].term.rows;
    tb_ws_set_mode(&d.ws, TB_WS_MIRROR);
    tb_desk_workspace(&d, 2);
    CHECK(shows(&d) == 222);
    CHECK(d.term[1].term.cols == small_cols &&
        d.term[1].term.rows == small_rows);
    /* Back on its own display it grows again. */
    tb_ws_set_mode(&d.ws, TB_WS_TUPLE);
    tb_desk_workspace(&d, 1);
    CHECK(shows(&d) == 123 && d.term[1].term.cols > small_cols);

    /* A program that asks for a footer gives up rows for it. */
    struct tb_console *c = tb_desk_focused(&d);
    int rows = c->term.rows;
    static const char ask[] = "\033]7777;footer;R;L\007\n";
    CHECK(tam_vte_pty_queue(&c->pty, ask, sizeof(ask) - 1) == 0);
    CHECK(tb_console_flush(c) == 0);
    while (!c->term.footer_on && !c->closed) {
        struct pollfd p = {.fd = c->pty.master, .events = POLLIN};
        if (poll(&p, 1, 10000) <= 0) {
            break;
        }
        (void)tb_console_read(c);
    }
    CHECK(c->term.footer_on && !c->footer_fitted);
    tb_desk_refit(&d);
    CHECK(c->footer_fitted && c->term.rows < rows);

    /* The status line: one row the terminal does not get. */
    for (size_t i = 0; i < d.count; i++) {
        struct tb_view *v = &d.view[i];
        int cols, fitted;
        CHECK(v->status_h == v->font.cell_h && v->workspaces == 3 &&
            v->workspace == 1 && strcmp(v->mode, "Tuple") == 0);
        CHECK(tb_view_fit(v, false, &cols, &fitted) == 0);
        CHECK(fitted == (v->height - v->status_h - 2 * v->pad) /
            v->font.cell_h);
    }
    tb_desk_refit(&d);

    CHECK(tb_desk_sharing(&d, 1) == 2u && tb_desk_sharing(&d, 9) == 0);

    /* The mode key: tuple, mirror, wend and round again. */
    int before = opened;
    CHECK(tb_desk_cycle(&d));
    CHECK(shows(&d) == 222 && opened == before); /* where it was left */
    CHECK(d.view[2].workspaces == 9 && d.view[2].workspace == 2 &&
        strcmp(d.view[2].mode, "Mirror") == 0 && d.view[2].stale_all[0]);
    for (size_t i = 0; i < 3; i++) {
        CHECK(d.term[1].term.cols <=
            (d.view[i].width - 2 * d.view[i].pad) / d.view[i].font.cell_w);
    }
    CHECK(tb_desk_sharing(&d, 1) == 7u); /* all show one terminal */
    tb_desk_workspace(&d, 8);
    CHECK(shows(&d) == 888 && opened == before + 1);
    reap(&d, 7);
    CHECK(shows(&d) == 0 && d.view[0].workspace == 8);
    CHECK(tb_desk_cycle(&d)); /* wend: each chooses its own */
    CHECK(strcmp(d.view[0].mode, "Wend") == 0);
    tb_desk_workspace(&d, 2);
    CHECK(d.view[d.focus].workspace == 2 &&
        d.view[(d.focus + 1) % 3].workspace == 1);
    CHECK(tb_desk_cycle(&d));
    CHECK(strcmp(d.view[0].mode, "Tuple") == 0 && shows(&d) == 123);

    /* Unplugging closes no terminal. Two displays show two each. */
    CHECK(tb_desk_focused(&d) == &d.term[0]);
    tb_desk_focus(&d, 1);
    int had = opened;
    CHECK(plug(&d, "13", err, sizeof(err)) == 0);
    /* The keyboard was on the middle one: it goes left. */
    CHECK(shows(&d) == 12 && d.focus == 0 && opened == had);
    CHECK(d.open[2]);
    CHECK(plug(&d, "123", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 123 && d.focus == 0 && opened == had);
    /* The right one, then the left one. */
    CHECK(plug(&d, "12", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 12 && d.focus == 0);
    CHECK(plug(&d, "2", err, sizeof(err)) == 0);
    CHECK(!tb_desk_cycle(&d) && d.ws.mode == TB_WS_TUPLE);
    CHECK(d.view[0].workspaces == 9);
    /* One display has no mode to choose: none shown, nothing to click. */
    CHECK(d.view[0].mode == NULL && !tb_view_on_mode(&d.view[0],
        d.view[0].pad + (TB_VIEW_WS_COL + 29) * d.view[0].font.cell_w, 0));
    CHECK(shows(&d) == 2 && d.focus == 0 && d.view[0].focused);
    CHECK(plug(&d, "123", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 123 && d.focus == 1); /* still on the same display */

    /* A closed terminal stays closed where nothing else changes. */
    reap(&d, 0);
    had = opened;
    CHECK(plug(&d, "12", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 2 && opened == had);
    tb_desk_workspace(&d, 1);
    CHECK(shows(&d) == 12 && opened == had + 1);

    /* No display at all: programs keep running, keys go nowhere. */
    had = opened;
    CHECK(plug(&d, "", err, sizeof(err)) == 0);
    CHECK(d.count == 0 && tb_desk_focused(&d) == NULL);
    CHECK(d.open[0] && d.open[1] && d.open[2]);
    tb_desk_workspace(&d, 2);
    tb_desk_back(&d);
    tb_desk_focus(&d, 1);
    tb_desk_refit(&d);
    CHECK(opened == had);
    CHECK(plug(&d, "12", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 12 && d.focus == 1 && opened == had);
    CHECK(plug(&d, "123", err, sizeof(err)) == 0);
    CHECK(shows(&d) == 123);

    /* The cover is on every display, also one plugged in meanwhile, and has
     * the keyboard; closing it brings the terminals back. */
    char *const cover_argv[] = {"/bin/cat", NULL};
    CHECK(tb_desk_open_cover(&d, cover_argv, err, sizeof(err)) == 0);
    CHECK(shows(&d) == 123 && tb_desk_focused(&d) == &d.cover);
    CHECK(plug(&d, "2", err, sizeof(err)) == 0);
    int alone = d.cover.term.cols;
    tb_desk_cover(&d);
    CHECK(plug(&d, "123", err, sizeof(err)) == 0);
    CHECK(d.cover.term.cols < alone); /* it fits the smallest */
    for (size_t i = 0; i < d.count; i++) {
        CHECK(d.view[i].console == &d.cover && d.view[i].bare);
        CHECK(!tb_view_on_go(&d.view[i], 5, 2));
    }
    CHECK(tb_desk_sharing(&d, 0) == 7);
    uint64_t drawn = d.cover.serial;
    pid_t covers[2] = {d.cover.pty.pid, 0};
    CHECK(tb_desk_open_cover(&d, cover_argv, err, sizeof(err)) == 0);
    covers[1] = d.cover.pty.pid;
    CHECK(d.cover.all_serial > drawn); /* so it is drawn */
    tb_desk_uncover(&d);
    CHECK(shows(&d) == 123 && !d.view[0].bare && d.cover.pty.master < 0);
    CHECK(tb_desk_focused(&d) == d.view[d.focus].console);
    for (size_t i = 0; i < 2; i++) {
        CHECK(waitpid(covers[i], NULL, 0) == covers[i]);
    }

    /* Launching a command from Go opens in an unused tag, or focused if empty. */
    char *const launch_argv[] = {"/bin/cat", NULL};
    /* Close tags 3..8 so only 0..2 are open before testing launch. */
    for (size_t n = 3; n < TB_WS_TERMINALS; n++) {
        if (d.open[n]) {
            reap(&d, n);
        }
    }
    CHECK(tb_desk_launch(&d, launch_argv, err, sizeof(err)) == 0);
    CHECK(d.open[3] && d.open[4] && d.open[5]);
    /* Fill remaining tags, then confirm all-9-in-use returns an error. */
    tb_desk_workspace(&d, 3);
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        CHECK(d.open[n]);
    }
    err[0] = '\0';
    CHECK(tb_desk_launch(&d, launch_argv, err, sizeof(err)) < 0);
    CHECK(strstr(err, "All 9 workspaces") != NULL);
    /* Closing the focused terminal lets tb_desk_launch reuse it directly. */
    size_t focused_tag = tb_ws_terminal(&d.ws, d.focus) - 1;
    reap(&d, focused_tag);
    CHECK(!d.open[focused_tag]);
    CHECK(tb_desk_launch(&d, launch_argv, err, sizeof(err)) == 0);
    CHECK(d.open[focused_tag]);

    size_t left = 0;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        if (d.open[n]) {
            left = tb_desk_close(&d, n);
        }
    }
    CHECK(left == 0 && shows(&d) == 0);

    /* A display too small for text is left out; the others go on. */
    struct tb_desk_display list[2] = {
        {.id = 40, .generation = 1, .cfg = {.font_pt = 10, .dpi = 96,
            .width = 4, .height = 4}},
        {.id = 41, .generation = 1, .cfg = {.font_pt = 10, .dpi = 96,
            .width = 640, .height = 400}},
    };
    err[0] = '\0';
    CHECK(tb_desk_set_displays(&d, list, 2, err, sizeof(err)) == -1);
    CHECK(err[0] != '\0' && d.count == 1 && d.id[0] == 41);
    tb_desk_free(&d);
    while (waitpid(-1, NULL, 0) > 0) {
    }
    CHECK_DONE("test_desk");
}
