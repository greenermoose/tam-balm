/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/desk.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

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
    d->cover.pty.master = -1;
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

/* The size that fits every display. */
static bool fit_cover(struct tb_desk *d, struct tb_console_config *size) {
    for (size_t i = 0; i < d->count; i++) {
        int cols, rows;
        if (tb_view_fit(&d->view[i], false, &cols, &rows) < 0) {
            continue;
        }
        if (size->cols == 0 || cols < size->cols) {
            size->cols = cols;
            size->width = d->view[i].width;
        }
        if (size->rows == 0 || rows < size->rows) {
            size->rows = rows;
            size->height = d->view[i].height - d->view[i].status_h;
        }
    }
    return size->cols > 0;
}

void tb_desk_refit(struct tb_desk *d) {
    struct tb_console_config cover = {0};
    if (d->cover.pty.master >= 0 && fit_cover(d, &cover)) {
        tb_console_resize(&d->cover, cover.cols, cover.rows, cover.width,
            cover.height);
    }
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

/* What the help box calls the display at index. */
static void place(const struct tb_desk *d, size_t index, char *out,
    size_t cap) {
    static const char *const three[] = { "left", "center", "right" };
    if (d->count == 3) {
        snprintf(out, cap, "%s", three[index]);
    } else if (d->count == 2) {
        snprintf(out, cap, "%s", index == 0 ? "left" : "right");
    } else {
        snprintf(out, cap, "display %zu", index + 1);
    }
}

/* What runs in a terminal: the title it set, or its foreground program. No
 * control characters, and cut between characters. */
static void terminal_title(const struct tb_console *c, char *out,
    size_t cap) {
    char name[64] = "";
    if (c->term.title[0] != '\0') {
        snprintf(name, sizeof(name), "%s", c->term.title);
    } else {
        pid_t group = tcgetpgrp(c->pty.master);
        char path[64];
        snprintf(path, sizeof(path), "/proc/%ld/comm", (long)group);
        FILE *f = group > 0 ? fopen(path, "re") : NULL;
        if (f != NULL) {
            if (fgets(name, sizeof(name), f) == NULL) {
                name[0] = '\0';
            }
            fclose(f);
        }
    }
    size_t n = 0;
    for (const char *s = name; *s != '\0' && n + 1 < cap; s++) {
        if ((unsigned char)*s >= 0x20 && *s != 0x7f) {
            out[n++] = *s;
        }
    }
    /* Drop a character the cuts left unfinished. */
    size_t lead = n;
    while (lead > 0 && ((unsigned char)out[lead - 1] & 0xc0) == 0x80) {
        lead--;
    }
    if (lead > 0 && (unsigned char)out[lead - 1] >= 0xc0) {
        unsigned char first = (unsigned char)out[lead - 1];
        size_t need = first >= 0xf0 ? 4 : first >= 0xe0 ? 3 : 2;
        if (n - (lead - 1) < need) {
            n = lead - 1;
        }
    }
    out[n] = '\0';
    if (n == 0) {
        snprintf(out, cap, "terminal open");
    }
}

static void tag_tip(const struct tb_desk *d, size_t view, unsigned number,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]) {
    const struct tb_view *v = &d->view[view];
    unsigned tag = v->first_tag + (number - 1) * v->tag_step;
    char title[64] = "no terminal";
    if (d->open[tag - 1]) {
        terminal_title(&d->term[tag - 1], title, sizeof(title));
    }
    snprintf(tip[0], TB_VIEW_TIP_MAX, "Tag %u: %s", tag, title);

    size_t n = 0;
    for (size_t i = 0; i < d->count; i++) {
        if (shown(d, i) != tag - 1) {
            continue;
        }
        char name[16] = "this display";
        if (d->count > 1) {
            place(d, i, name, sizeof(name));
        }
        int added = snprintf(tip[1] + n, TB_VIEW_TIP_MAX - n, "%s%s%s",
            n == 0 ? "Shown on: " : ", ", name,
            d->count > 1 && i == d->focus ? " (keyboard)" : "");
        if (added < 0 || (size_t)added >= TB_VIEW_TIP_MAX - n) {
            break;
        }
        n += (size_t)added;
    }
    if (n == 0) {
        snprintf(tip[1], TB_VIEW_TIP_MAX, "Not shown on a display");
    }

    if (v->tag_step > 1) {
        unsigned first = (number - 1) * v->tag_step + 1;
        n = (size_t)snprintf(tip[2], TB_VIEW_TIP_MAX,
            "Click or Meta+%u shows tags %u", number, first);
        for (unsigned i = 1; i < v->tag_step && n < TB_VIEW_TIP_MAX; i++) {
            n += (size_t)snprintf(tip[2] + n, TB_VIEW_TIP_MAX - n, ", %u",
                first + i);
        }
    } else {
        snprintf(tip[2], TB_VIEW_TIP_MAX, "Click or Meta+%u shows it",
            number);
    }
}

static void mode_tip(const struct tb_desk *d,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]) {
    static const char *const does[] = {
        "Tuple: each display shows its own tag of one tuple",
        "Mirror: every display shows the same tag",
        "Wend: each display chooses its own tag",
    };
    enum tb_ws_mode next = (enum tb_ws_mode)((d->ws.mode + 1) % 3);
    snprintf(tip[0], TB_VIEW_TIP_MAX, "%s", does[d->ws.mode]);
    snprintf(tip[1], TB_VIEW_TIP_MAX, "Click or Meta+Shift+M changes to %s",
        tb_ws_mode_label(next));
}

void tb_desk_tips(struct tb_desk *d) {
    for (size_t i = 0; i < d->count && !d->covered; i++) {
        struct tb_view *v = &d->view[i];
        char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX] = {{0}};
        unsigned number = tb_view_on_workspace(v, v->ptr_x, v->ptr_y);
        if (!v->menu_open && tb_view_on_go(v, v->ptr_x, v->ptr_y)) {
            snprintf(tip[0], TB_VIEW_TIP_MAX,
                "Go menu: run commands, desktop, or quit");
            snprintf(tip[1], TB_VIEW_TIP_MAX,
                "Click or Meta+Space opens it");
        } else if (number != 0) {
            tag_tip(d, i, number, tip);
        } else if (tb_view_on_mode(v, v->ptr_x, v->ptr_y)) {
            mode_tip(d, tip);
        } else if (tb_view_on_clock(v, v->ptr_x, v->ptr_y) && d->have_clock) {
            tb_clock_calendar(&d->clock_tm, tip);
        }
        tb_view_tip(v, tip);
    }
}

static void update_clock(struct tb_desk *d) {
    char text[TB_VIEW_CLOCK_MAX] = "";
    if (d->have_clock) {
        tb_clock_format(d->clock_format, &d->clock_tm, text, sizeof(text));
    }
    for (size_t i = 0; i < d->count; i++) {
        tb_view_clock(&d->view[i], text);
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
        static const char *const words[][2] = {
            [TB_ASK_QUIT] = {"Quit", "quits"},
            [TB_ASK_RESTART] = {"Restart", "restarts"},
            [TB_ASK_SHUT_DOWN] = {"Shut down", "shuts down"},
        };
        snprintf(ask, sizeof(ask), "%s and close %u %s? Enter %s, "
            "any other key stays.", words[d->asking][0], open,
            open == 1 ? "terminal" : "terminals", words[d->asking][1]);
    }
    unsigned open_tags = 0;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        open_tags |= (unsigned)d->open[n] << n;
    }
    bool sets = d->count > 1 && d->ws.mode == TB_WS_TUPLE;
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
            d->count > 1 ? tb_ws_mode_label(d->ws.mode) : NULL,
            sets ? (unsigned)i + 1 : 1, sets ? (unsigned)d->count : 1,
            open_tags);
    }
    update_clock(d);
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
        tb_view_attach(&d->view[i], d->covered ? &d->cover
            : d->open[n] ? &d->term[n] : NULL);
        tb_view_bare(&d->view[i], d->covered);
        tb_view_focus(&d->view[i], i == d->focus);
    }
    tb_desk_refit(d);
    notes(d);
    return result;
}

void tb_desk_ask(struct tb_desk *d, enum tb_ask what) {
    d->asking = what;
    notes(d);
}

void tb_desk_notice(struct tb_desk *d, const char *text) {
    snprintf(d->notice, sizeof(d->notice), "%s", text != NULL ? text : "");
    notes(d);
}

void tb_desk_set_clock_format(struct tb_desk *d, enum tb_clock_format fmt) {
    d->clock_format = (unsigned)fmt < TB_CLOCK_FORMAT_COUNT
        ? fmt : TB_CLOCK_SHORT_DATE_24;
    update_clock(d);
}

void tb_desk_cycle_clock_format(struct tb_desk *d) {
    d->clock_format = tb_clock_next(d->clock_format);
    update_clock(d);
}

void tb_desk_clock(struct tb_desk *d, const struct tm *tm) {
    if (tm != NULL) {
        d->clock_tm = *tm;
        d->have_clock = true;
    } else {
        d->have_clock = false;
    }
    update_clock(d);
}

int tb_desk_open_cover(struct tb_desk *d, char *const *argv, char *err,
    size_t errlen) {
    struct tb_console_config size = {.argv = argv};
    if (!fit_cover(d, &size)) {
        /* No display now: one that is plugged in gives it its size. */
        size.cols = 80;
        size.rows = 24;
    }
    uint64_t serial = d->cover.serial;
    tb_console_close(&d->cover);
    if (tb_console_open(&d->cover, &size, err, errlen) < 0) {
        return -1;
    }
    /* So that a display showing the one before draws this one. */
    d->cover.serial += serial;
    d->cover.all_serial = d->cover.serial;
    return 0;
}

static void show_as_is(struct tb_desk *d) {
    char err[256];
    if (d->started) {
        (void)show(d, 0, err, sizeof(err));
    }
}

void tb_desk_cover(struct tb_desk *d) {
    d->covered = true;
    for (size_t i = 0; i < d->count; i++) {
        tb_view_tip(&d->view[i],
            (char[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]){{0}});
    }
    show_as_is(d);
}

void tb_desk_uncover(struct tb_desk *d) {
    d->covered = false;
    show_as_is(d);
    tb_console_close(&d->cover);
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
    tb_console_close(&d->cover);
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

int tb_desk_launch(struct tb_desk *d, char *const *argv, char *err,
    size_t errlen) {
    if (d->count == 0) {
        snprintf(err, errlen, "No display available");
        return -1;
    }
    size_t target = shown(d, d->focus);
    bool found = !d->open[target];
    unsigned target_ws = 0;
    size_t target_disp = d->focus;

    if (!found) {
        if (d->count > 1 && d->ws.mode == TB_WS_TUPLE) {
            unsigned ws_count = tb_ws_count(&d->ws);
            for (unsigned ws = 1; ws <= ws_count && !found; ws++) {
                size_t tag = (size_t)(ws - 1) * d->count + d->focus;
                if (tag < TB_WS_TERMINALS && !d->open[tag]) {
                    target = tag;
                    target_ws = ws;
                    target_disp = d->focus;
                    found = true;
                }
            }
            for (unsigned ws = 1; ws <= ws_count && !found; ws++) {
                for (size_t disp = 0; disp < d->count; disp++) {
                    size_t tag = (size_t)(ws - 1) * d->count + disp;
                    if (tag < TB_WS_TERMINALS && !d->open[tag]) {
                        target = tag;
                        target_ws = ws;
                        target_disp = disp;
                        found = true;
                        break;
                    }
                }
            }
        } else {
            for (size_t tag = 0; tag < TB_WS_TERMINALS; tag++) {
                if (!d->open[tag]) {
                    target = tag;
                    target_ws = (unsigned)(tag + 1);
                    found = true;
                    break;
                }
            }
        }
    }

    if (!found) {
        snprintf(err, errlen, "All %d workspaces are in use", TB_WS_TERMINALS);
        return -1;
    }
    if (target_ws != 0) {
        (void)tb_ws_select(&d->ws, d->focus, target_ws);
        d->focus = target_disp;
    }

    struct tb_console_config size = {
        .argv = argv,
        .socket_path = d->socket_path,
    };
    if (!fit(d, target, false, &size)) {
        snprintf(err, errlen, "Display is too small");
        return -1;
    }
    if (tb_console_open(&d->term[target], &size, err, errlen) < 0) {
        return -1;
    }
    d->open[target] = true;
    if (d->opened != NULL) {
        d->opened(d->ctx, target);
    }
    return show(d, ~0u, err, errlen);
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
    if (d->cover.pty.master >= 0) {
        return &d->cover;
    }
    return d->focus < d->count && !d->covered ? d->view[d->focus].console
        : NULL;
}
