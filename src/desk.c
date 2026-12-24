/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/desk.h"

#include <stdio.h>
#include <string.h>

void tb_desk_init(struct tb_desk *d, char *const *argv,
    void (*opened)(void *ctx, size_t index), void *ctx) {
    memset(d, 0, sizeof(*d));
    tb_ws_init(&d->ws);
    d->argv = argv;
    d->opened = opened;
    d->ctx = ctx;
    for (size_t i = 0; i < TB_WS_TERMINALS; i++) {
        d->term[i].pty.master = -1;
    }
}

int tb_desk_add_display(struct tb_desk *d, const struct tb_view_config *cfg,
    char *err, size_t errlen) {
    if (d->count >= TB_WS_MAX_OUTPUTS) {
        snprintf(err, errlen, "too many displays");
        return -1;
    }
    if (tb_view_open(&d->view[d->count], cfg, err, errlen) < 0) {
        return -1;
    }
    d->count++;
    uint32_t ids[TB_WS_MAX_OUTPUTS];
    for (size_t i = 0; i < d->count; i++) {
        ids[i] = (uint32_t)(i + 1);
    }
    (void)tb_ws_set_outputs(&d->ws, ids, d->count);
    return 0;
}

/* The terminal each display should show, numbered from 0. */
static size_t shown(const struct tb_desk *d, size_t view) {
    return tb_ws_terminal(&d->ws, view) - 1;
}

/* The size that fits every display showing this terminal. */
static bool fit(struct tb_desk *d, size_t index, bool footer,
    struct tb_console_config *size) {
    size->cols = size->rows = 0;
    for (size_t i = 0; i < d->count; i++) {
        int cols, rows;
        if (shown(d, i) != index ||
            tb_view_fit(&d->view[i], footer, &cols, &rows) < 0) {
            continue;
        }
        if (size->cols == 0 || cols < size->cols) {
            size->cols = cols;
            size->width = d->view[i].width;
        }
        if (size->rows == 0 || rows < size->rows) {
            size->rows = rows;
            size->height = d->view[i].height - d->view[i].footer_h;
        }
    }
    return size->cols > 0;
}

void tb_desk_refit(struct tb_desk *d) {
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        struct tb_console *c = &d->term[n];
        struct tb_console_config size = {0};
        if (d->open[n] && fit(d, n, c->term.footer_on, &size)) {
            c->footer_fitted = c->term.footer_on;
            tb_console_resize(c, size.cols, size.rows, size.width,
                size.height);
        }
    }
}

/* Put the right terminal on every display. With start, open the empty ones. */
static int show(struct tb_desk *d, bool start, char *err, size_t errlen) {
    int result = 0;
    for (size_t i = 0; i < d->count; i++) {
        size_t n = shown(d, i);
        struct tb_console_config size = {.argv = d->argv};
        if (start && !d->open[n] && fit(d, n, false, &size)) {
            if (tb_console_open(&d->term[n], &size, err, errlen) == 0) {
                d->open[n] = true;
                if (d->opened != NULL) {
                    d->opened(d->ctx, n);
                }
            } else {
                result = -1;
            }
        }
        tb_view_attach(&d->view[i], d->open[n] ? &d->term[n] : NULL);
        tb_view_focus(&d->view[i], i == d->focus);
    }
    tb_desk_refit(d);
    return result;
}

static void show_started(struct tb_desk *d) {
    char err[256];
    if (show(d, true, err, sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
    }
}

int tb_desk_start(struct tb_desk *d, size_t focus, char *err, size_t errlen) {
    d->focus = focus < d->count ? focus : 0;
    return show(d, true, err, errlen);
}

void tb_desk_free(struct tb_desk *d) {
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        tb_console_close(&d->term[n]);
        d->open[n] = false;
    }
    for (size_t i = 0; i < d->count; i++) {
        tb_view_close(&d->view[i]);
    }
    d->count = 0;
}

void tb_desk_workspace(struct tb_desk *d, unsigned number) {
    if (number < 1 || number > tb_ws_count(&d->ws)) {
        return;
    }
    (void)tb_ws_select(&d->ws, d->focus, number);
    show_started(d);
}

void tb_desk_back(struct tb_desk *d) {
    if (tb_ws_back(&d->ws, d->focus)) {
        show_started(d);
    }
}

void tb_desk_focus(struct tb_desk *d, int step) {
    if (d->count < 2) {
        return;
    }
    d->focus = (d->focus + (step < 0 ? d->count - 1 : 1)) % d->count;
    for (size_t i = 0; i < d->count; i++) {
        tb_view_focus(&d->view[i], i == d->focus);
    }
}

size_t tb_desk_close(struct tb_desk *d, size_t index) {
    if (index < TB_WS_TERMINALS && d->open[index]) {
        for (size_t i = 0; i < d->count; i++) {
            if (d->view[i].console == &d->term[index]) {
                tb_view_attach(&d->view[i], NULL);
            }
        }
        tb_console_close(&d->term[index]);
        d->open[index] = false;
    }
    size_t left = 0;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        left += d->open[n];
    }
    return left;
}

struct tb_console *tb_desk_focused(struct tb_desk *d) {
    return d->focus < d->count ? d->view[d->focus].console : NULL;
}
