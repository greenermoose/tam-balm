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
            size->height = d->view[i].height - d->view[i].status_h -
                d->view[i].footer_h;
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

/* Set each status line, and tell each empty display's reader what to do. */
static void notes(struct tb_desk *d) {
    char ask[TB_VIEW_ASK_MAX] = "";
    if (d->asking) {
        unsigned open = 0;
        for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
            open += d->open[n];
        }
        snprintf(ask, sizeof(ask), "Quit and close %u %s? Enter quits, "
            "any other key stays.", open,
            open == 1 ? "terminal" : "terminals");
    }
    for (size_t i = 0; i < d->count; i++) {
        char note[TB_VIEW_NOTE_LINES][TB_VIEW_NOTE_MAX] = {{0}};
        if (d->view[i].console == NULL) {
            snprintf(note[0], sizeof(note[0]), "No terminal here.");
            snprintf(note[1], sizeof(note[1]), "Meta+%u opens one.",
                tb_ws_selected(&d->ws, i));
            if (d->count > 1) {
                snprintf(note[2], sizeof(note[2]), "%s", i == d->focus
                    ? "Meta+period moves to the next display."
                    : "The keyboard is on another display.");
            }
            snprintf(note[d->count > 1 ? 3 : 2], sizeof(note[0]),
                "Meta+Shift+Q quits tam-balm.");
        }
        tb_view_note(&d->view[i], note);
        tb_view_ask(&d->view[i], ask);
        tb_view_notice(&d->view[i], d->notice);
        /* One display has no mode to choose, so none is shown. */
        tb_view_status(&d->view[i], tb_ws_count(&d->ws),
            tb_ws_selected(&d->ws, i),
            d->count > 1 ? tb_ws_mode_name(d->ws.mode) : NULL);
    }
}

/* Put the right terminal on every display. Open the empty ones for the
 * displays whose bit is set in start. */
static int show(struct tb_desk *d, unsigned start, char *err, size_t errlen) {
    int result = 0;
    for (size_t i = 0; i < d->count; i++) {
        size_t n = shown(d, i);
        struct tb_console_config size = {
            .argv = d->argv,
            .socket_path = d->socket_path,
        };
        if ((start & (1u << i)) != 0 && !d->open[n] && fit(d, n, false, &size)) {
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
    notes(d);
    return result;
}

void tb_desk_ask(struct tb_desk *d, bool asking) {
    d->asking = asking;
    notes(d);
}

void tb_desk_notice(struct tb_desk *d, const char *text) {
    snprintf(d->notice, sizeof(d->notice), "%s", text != NULL ? text : "");
    notes(d);
}

static void show_started(struct tb_desk *d) {
    char err[256];
    if (show(d, ~0u, err, sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
    }
}

int tb_desk_start(struct tb_desk *d, size_t focus, char *err, size_t errlen) {
    d->focus = focus < d->count ? focus : 0;
    d->started = true;
    return show(d, ~0u, err, errlen);
}

/* Where the keyboard goes among the displays there are now. */
static size_t follow(const struct tb_desk *d) {
    for (size_t j = d->was_focus + 1; j-- > 0 && j < d->was_count;) {
        size_t i = tb_desk_index(d, d->was_id[j]);
        if (i < d->count) {
            return i;
        }
    }
    return 0;
}

int tb_desk_set_displays(struct tb_desk *d,
    const struct tb_desk_display *list, size_t count, char *err,
    size_t errlen) {
    if (d->count > 0) {
        d->was_count = d->count;
        d->was_focus = d->focus;
        for (size_t i = 0; i < d->count; i++) {
            d->was_id[i] = d->id[i];
            d->was_term[i] = shown(d, i);
        }
    }

    struct tb_view next[TB_WS_MAX_OUTPUTS];
    uint32_t id[TB_WS_MAX_OUTPUTS], generation[TB_WS_MAX_OUTPUTS];
    bool moved[TB_WS_MAX_OUTPUTS] = {false};
    size_t n = 0;
    int result = 0;
    for (size_t i = 0; i < count && n < TB_WS_MAX_OUTPUTS; i++) {
        size_t old = 0;
        while (old < d->count && (moved[old] || d->id[old] != list[i].id ||
                   d->generation[old] != list[i].generation)) {
            old++;
        }
        if (old < d->count) {
            next[n] = d->view[old];
            moved[old] = true;
        } else if (tb_view_open(&next[n], &list[i].cfg, err, errlen) < 0) {
            result = -1;
            continue;
        }
        id[n] = list[i].id;
        generation[n] = list[i].generation;
        n++;
    }
    for (size_t i = 0; i < d->count; i++) {
        if (!moved[i]) {
            tb_view_close(&d->view[i]);
        }
    }
    memcpy(d->view, next, n * sizeof(next[0]));
    memcpy(d->id, id, n * sizeof(id[0]));
    memcpy(d->generation, generation, n * sizeof(generation[0]));
    d->count = n;
    if (n == 0) {
        /* Keep the arrangement for when one comes back. */
        d->focus = 0;
        return result;
    }
    (void)tb_ws_set_outputs(&d->ws, d->id, n);
    d->focus = follow(d);
    if (!d->started) {
        return result;
    }

    unsigned start = 0;
    for (size_t i = 0; i < n; i++) {
        size_t j = 0;
        while (j < d->was_count && d->was_id[j] != d->id[i]) {
            j++;
        }
        if (j == d->was_count || d->was_term[j] != shown(d, i)) {
            start |= 1u << i;
        }
    }
    return show(d, start, err, errlen) < 0 ? -1 : result;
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
    if (d->count == 0 || number < 1 || number > tb_ws_count(&d->ws)) {
        return;
    }
    (void)tb_ws_select(&d->ws, d->focus, number);
    show_started(d);
}

void tb_desk_back(struct tb_desk *d) {
    if (d->count > 0 && tb_ws_back(&d->ws, d->focus)) {
        show_started(d);
    }
}

bool tb_desk_cycle(struct tb_desk *d) {
    if (d->count < 2 || !tb_ws_cycle(&d->ws)) {
        return false;
    }
    show_started(d);
    return true;
}

void tb_desk_focus(struct tb_desk *d, int step) {
    if (d->count < 2) {
        return;
    }
    tb_desk_focus_on(d,
        (d->focus + (step < 0 ? d->count - 1 : 1)) % d->count);
}

void tb_desk_focus_on(struct tb_desk *d, size_t index) {
    if (index >= d->count || index == d->focus) {
        return;
    }
    d->focus = index;
    for (size_t i = 0; i < d->count; i++) {
        tb_view_focus(&d->view[i], i == d->focus);
    }
    notes(d);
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
        notes(d);
    }
    size_t left = 0;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        left += d->open[n];
    }
    return left;
}

unsigned tb_desk_sharing(const struct tb_desk *d, size_t index) {
    if (index >= d->count) {
        return 0;
    }
    unsigned mask = 1u << index;
    for (size_t i = 0; i < d->count; i++) {
        if (d->view[index].console != NULL &&
            d->view[i].console == d->view[index].console) {
            mask |= 1u << i;
        }
    }
    return mask;
}

size_t tb_desk_index(const struct tb_desk *d, uint32_t id) {
    size_t i = 0;
    while (i < d->count && d->id[i] != id) {
        i++;
    }
    return i;
}

struct tb_console *tb_desk_focused(struct tb_desk *d) {
    return d->focus < d->count ? d->view[d->focus].console : NULL;
}
