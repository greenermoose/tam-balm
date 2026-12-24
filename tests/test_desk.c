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

int main(void) {
    char err[256] = "";
    if (tam_vte_font_find(NULL) == NULL) {
        puts("test_desk: skipped, no font installed");
        return 0;
    }
    char *const argv[] = {"/bin/cat", NULL};
    static struct tb_desk d;
    tb_desk_init(&d, argv, on_opened, NULL);
    const int widths[3] = {320, 640, 480}, heights[3] = {200, 400, 300};
    for (int i = 0; i < 3; i++) {
        struct tb_view_config cfg = {.font_pt = 10, .dpi = 96,
            .width = widths[i], .height = heights[i]};
        CHECK(tb_desk_add_display(&d, &cfg, err, sizeof(err)) == 0);
    }
    /* Set mode: one terminal each, started as they are shown. */
    CHECK(tb_desk_start(&d, 1, err, sizeof(err)) == 0);
    CHECK(opened == 3 && shows(&d) == 123);
    CHECK(tb_desk_focused(&d) == &d.term[1]);
    CHECK(d.view[1].focused && !d.view[0].focused && !d.view[2].focused);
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
    tb_desk_focus(&d, 1);
    CHECK(shows(&d) == 120 && opened == 6);
    tb_desk_workspace(&d, 1);
    CHECK(shows(&d) == 123 && opened == 7);

    /* A terminal shown everywhere fits the smallest display. */
    int small_cols = d.term[0].term.cols, small_rows = d.term[0].term.rows;
    tb_ws_set_mode(&d.ws, TB_WS_MIRROR);
    tb_desk_workspace(&d, 2);
    CHECK(shows(&d) == 222);
    CHECK(d.term[1].term.cols == small_cols &&
        d.term[1].term.rows == small_rows);
    /* Back on its own display it grows again. */
    tb_ws_set_mode(&d.ws, TB_WS_SET);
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

    size_t left = 0;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        if (d.open[n]) {
            left = tb_desk_close(&d, n);
        }
    }
    CHECK(left == 0 && shows(&d) == 0);
    tb_desk_free(&d);
    while (waitpid(-1, NULL, 0) > 0) {
    }
    CHECK_DONE("test_desk");
}
