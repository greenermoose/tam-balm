/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/view.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tam_vte_render.h>

#include "tam-balm/console.h"

/* The pointer: X is its black edge, a dot its white inside. */
#define ARROW_W 12
#define ARROW_H 19
static const char arrow[ARROW_H][ARROW_W + 1] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X......XXXXX",
    "X...X..X    ",
    "X..XX..X    ",
    "X.X  X..X   ",
    "XX   X..X   ",
    "X     X..X  ",
    "      X..X  ",
    "       XX   ",
};

static void mark_all(struct tb_view *v) {
    v->stale_all[0] = v->stale_all[1] = true;
}

int tb_view_open(struct tb_view *v, const struct tb_view_config *cfg,
    char *err, size_t errlen) {
    memset(v, 0, sizeof(*v));
    v->width = cfg->width;
    v->height = cfg->height;
    v->scale = cfg->dpi >= 144 ? (cfg->dpi + 48) / 96 : 1;
    v->ptr_x = v->ptr_y = -1;
    v->ptr_shown_x = v->ptr_shown_y = -1;
    v->ptr_drawn_x[0] = v->ptr_drawn_x[1] = -1;
    v->ptr_drawn_y[0] = v->ptr_drawn_y[1] = -1;
    mark_all(v);

    const char *path = tam_vte_font_find(cfg->font_path);
    if (path == NULL) {
        snprintf(err, errlen, "no monospace TrueType font found; name one "
            "with --font");
        return -1;
    }
    if (tam_vte_font_open(&v->font, path, cfg->font_pt, cfg->dpi, err,
            errlen) < 0) {
        memset(&v->font, 0, sizeof(v->font));
        return -1;
    }
    tam_vte_font_load_siblings(&v->font);
    tam_vte_font_load_default_fallbacks(&v->font);
    v->pad = v->font.cell_w / 2;
    v->status_h = v->font.cell_h;

    int cols, rows;
    if (tb_view_fit(v, false, &cols, &rows) < 0) {
        snprintf(err, errlen, "the text is too large for this display");
        tb_view_close(v);
        return -1;
    }
    int bar = tam_vte_footer_height(&v->font, v->pad);
    v->strip_h = bar > v->font.cell_h ? bar : v->font.cell_h;
    v->strip = calloc((size_t)v->width * (size_t)v->strip_h,
        sizeof(*v->strip));
    if (v->strip == NULL) {
        snprintf(err, errlen, "out of memory");
        tb_view_close(v);
        return -1;
    }
    return 0;
}

void tb_view_close(struct tb_view *v) {
    if (v->font.path[0] != '\0') {
        tam_vte_font_close(&v->font);
    }
    free(v->strip);
    memset(v, 0, sizeof(*v));
}

void tb_view_attach(struct tb_view *v, struct tb_console *console) {
    if (v->console != console) {
        v->console = console;
        v->footer_h = 0;
        mark_all(v);
    }
}

void tb_view_focus(struct tb_view *v, bool focused) {
    if (v->focused != focused) {
        v->focused = focused;
        mark_all(v);
    }
}

void tb_view_status(struct tb_view *v, unsigned workspaces,
    unsigned workspace, const char *mode) {
    if (v->workspaces != workspaces || v->workspace != workspace ||
        v->mode != mode) {
        v->workspaces = workspaces;
        v->workspace = workspace;
        v->mode = mode;
        mark_all(v);
    }
}

void tb_view_ask(struct tb_view *v, const char *question) {
    if (strncmp(v->ask, question, sizeof(v->ask) - 1) != 0) {
        snprintf(v->ask, sizeof(v->ask), "%s", question);
        mark_all(v);
    }
}

void tb_view_notice(struct tb_view *v, const char *text) {
    if (strncmp(v->notice, text, sizeof(v->notice) - 1) != 0) {
        snprintf(v->notice, sizeof(v->notice), "%s", text);
        mark_all(v);
    }
}

void tb_view_pointer(struct tb_view *v, int x, int y) {
    bool here = x >= 0 && y >= 0;
    v->ptr_x = here ? x : -1;
    v->ptr_y = here ? y : -1;
}

static bool pointer_moved(const struct tb_view *v, int index) {
    return v->ptr_x != v->ptr_drawn_x[index] ||
        v->ptr_y != v->ptr_drawn_y[index];
}

/* Must this buffer go to the screen for the pointer's sake? It may have the
 * pointer right already while the one on screen does not. */
static bool pointer_stale(const struct tb_view *v, int index) {
    return pointer_moved(v, index) || v->ptr_x != v->ptr_shown_x ||
        v->ptr_y != v->ptr_shown_y;
}

static bool covers(const struct tb_view *v, int top, int y0, int y1) {
    return top >= 0 && top < y1 && top + ARROW_H * v->scale > y0;
}

/* Must the lines from y0 to y1 be drawn again because the pointer left them
 * or came to them? */
static bool pointer_dirty(const struct tb_view *v, int index, int y0,
    int y1) {
    return pointer_moved(v, index) &&
        (covers(v, v->ptr_drawn_y[index], y0, y1) ||
            covers(v, v->ptr_y, y0, y1));
}

void tb_view_note(struct tb_view *v,
    char note[TB_VIEW_NOTE_LINES][TB_VIEW_NOTE_MAX]) {
    if (memcmp(v->note, note, sizeof(v->note)) != 0) {
        memcpy(v->note, note, sizeof(v->note));
        if (v->console == NULL) {
            mark_all(v);
        }
    }
}

int tb_view_fit(struct tb_view *v, bool footer, int *cols, int *rows) {
    int bar = footer ? tam_vte_footer_height(&v->font, v->pad) : 0;
    int room = v->height - v->status_h;
    if (bar > 0 && room - bar < 2 * v->font.cell_h + 2 * v->pad) {
        bar = 0;
    }
    if (v->footer_h != bar) {
        v->footer_h = bar;
        mark_all(v);
    }
    *cols = (v->width - 2 * v->pad) / v->font.cell_w;
    *rows = (room - bar - 2 * v->pad) / v->font.cell_h;
    return *cols >= 1 && *rows >= 1 ? 0 : -1;
}

bool tb_view_cell(const struct tb_view *v, int x, int y, int *col, int *row) {
    if (v->console == NULL) {
        return false;
    }
    const struct tam_vte_term *t = &v->console->term;
    int left = x - v->pad, top = y - v->status_h - v->pad;
    /* The margins at the sides belong to their row, so that a drag can
     * start there. */
    bool inside = top >= 0 && top < t->rows * v->font.cell_h;
    int c = left < 0 ? 0 : left / v->font.cell_w;
    int r = top < 0 ? 0 : top / v->font.cell_h;
    *col = c < t->cols ? c : t->cols - 1;
    *row = r < t->rows ? r : t->rows - 1;
    return inside;
}

/* The column of the status line at pixel x, y; -1 when that is not on it, or
 * a question is there instead. draw_status() lays the line out: three
 * columns a workspace, two spaces, the mode. */
static int status_col(const struct tb_view *v, int x, int y) {
    if (v->ask[0] != '\0' || v->notice[0] != '\0' || y < 0 ||
        y >= v->status_h || x < v->pad) {
        return -1;
    }
    int col = (x - v->pad) / v->font.cell_w;
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    return col < cols ? col : -1;
}

unsigned tb_view_on_workspace(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y);
    return col >= 0 && col < 3 * (int)v->workspaces ? (unsigned)col / 3 + 1
        : 0;
}

bool tb_view_on_mode(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y);
    if (v->mode == NULL || col < 0) {
        return false;
    }
    int first = 3 * (int)v->workspaces + 2;
    return col >= first && col < first + (int)strlen(v->mode);
}

static bool row_stale(const struct tb_view *v, int index, int y) {
    return v->console->row_serial[y] > v->drawn[index];
}

bool tb_view_stale(struct tb_view *v, int index) {
    struct tb_console *c = v->console;
    if (c == NULL) {
        return v->stale_all[index] || pointer_stale(v, index);
    }
    tb_console_sync(c);
    if (v->stale_all[index] || pointer_stale(v, index) ||
        c->all_serial > v->drawn[index] ||
        (v->footer_h > 0 && c->footer_serial > v->drawn[index])) {
        return true;
    }
    for (int y = 0; y < c->term.rows; y++) {
        if (row_stale(v, index, y)) {
            return true;
        }
    }
    return false;
}

/* The part of the pointer on one line of the display. */
static void draw_pointer_line(const struct tb_view *v, uint32_t *line,
    int y) {
    if (v->ptr_x < 0 || y < v->ptr_y || y >= v->ptr_y + ARROW_H * v->scale) {
        return;
    }
    const char *row = arrow[(y - v->ptr_y) / v->scale];
    for (int i = 0; i < ARROW_W * v->scale && v->ptr_x + i < v->width; i++) {
        char dot = row[i / v->scale];
        if (dot != ' ') {
            line[v->ptr_x + i] = dot == 'X' ? 0xff000000u : 0xffffffffu;
        }
    }
}

/* The display's memory is slow to read, so rows are finished in the strip
 * and then copied out whole. The pointer is written over them on the way, so
 * whatever is drawn again keeps it. */
static void copy_out(const struct tb_view *v, uint8_t *map, size_t pitch,
    int y, int rows) {
    size_t line = (size_t)v->width * sizeof(*v->strip);
    for (int i = 0; i < rows && y + i < v->height; i++) {
        memcpy(map + (size_t)(y + i) * pitch,
            v->strip + (size_t)i * (size_t)v->width, line);
        draw_pointer_line(v, (uint32_t *)(void *)(map +
            (size_t)(y + i) * pitch), y + i);
    }
}

static void fill(struct tb_view *v, uint32_t color, uint8_t *map,
    size_t pitch, int y0, int y1) {
    for (int x = 0; x < v->width; x++) {
        v->strip[x] = color;
    }
    for (int y = y0; y < y1; y++) {
        copy_out(v, map, pitch, y, 1);
    }
}

/* Write on a small screen of our own, so it looks like any other text. */
static void say(struct tam_vte_term *t, const char *format, ...) {
    char text[TB_VIEW_NOTICE_MAX + 32];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (n > 0) {
        tam_vte_term_feed(t, text,
            (size_t)n < sizeof(text) ? (size_t)n : sizeof(text) - 1);
    }
}

/* The workspaces, the one shown standing out and the one under the pointer
 * lighter, the mode, lighter too under the pointer, and how far back a scrolled screen is; or the
 * question. */
static void draw_status(struct tb_view *v, uint8_t *map, size_t pitch) {
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    struct tam_vte_term t;
    if (tam_vte_term_init(&t, cols, 1) < 0) {
        return;
    }
    say(&t, "\033[?25l\033[?7l"); /* no cursor, no wrapping */
    if (v->ask[0] != '\0') {
        /* Black on yellow across the line, so it is not missed. */
        say(&t, "\033[30;43m\033[2K %s", v->ask);
    } else if (v->notice[0] != '\0') {
        say(&t, "\033[100m\033[2K %s", v->notice);
    } else {
        say(&t, "\033[100m\033[2K"); /* the whole row gray */
        /* Moving the pointer on or off the line draws it again. */
        unsigned over = tb_view_on_workspace(v, v->ptr_x, v->ptr_y);
        for (unsigned i = 1; i <= v->workspaces; i++) {
            const char *look = i == v->workspace ? "\033[7m"
                : i == over ? "\033[97;48;5;243m" : "";
            say(&t, "%s %u \033[27;39;100m", look, i);
        }
        if (v->mode != NULL) {
            say(&t, "  %s%s\033[39;100m",
                tb_view_on_mode(v, v->ptr_x, v->ptr_y)
                    ? "\033[97;48;5;243m" : "", v->mode);
        }
        /* So a screen that is scrolled back does not look hung. Every change
         * of the distance redraws the whole display, and this with it. */
        const struct tam_vte_term *shown =
            v->console != NULL ? &v->console->term : NULL;
        if (shown != NULL && !shown->alt_screen && shown->view_offset > 0) {
            say(&t, "  %d %s back", shown->view_offset,
                shown->view_offset == 1 ? "line" : "lines");
        }
    }
    tam_vte_render_row(&t, &v->font, &t.pal, v->strip, v->width, v->pad, 0,
        false, NULL, NULL);
    copy_out(v, map, pitch, 0, v->status_h);
    tam_vte_term_free(&t);
}

/* The note, centered, over an empty display already filled. */
static void draw_note(struct tb_view *v, int index, bool all, uint8_t *map,
    size_t pitch) {
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int cell_h = v->font.cell_h;
    struct tam_vte_term t;
    if (tam_vte_term_init(&t, cols, TB_VIEW_NOTE_LINES) < 0) {
        return;
    }
    say(&t, "\033[?25l");
    for (int i = 0; i < TB_VIEW_NOTE_LINES; i++) {
        int len = (int)strlen(v->note[i]);
        len = len > cols ? cols : len;
        say(&t, "\033[%d;%dH%.*s", i + 1, (cols - len) / 2 + 1, len,
            v->note[i]);
    }
    int top = (v->height - TB_VIEW_NOTE_LINES * cell_h) / 2;
    top = top < 0 ? 0 : top;
    for (int y = 0; y < TB_VIEW_NOTE_LINES; y++) {
        int at = top + y * cell_h;
        if (!all && !pointer_dirty(v, index, at, at + cell_h)) {
            continue;
        }
        tam_vte_render_row(&t, &v->font, &t.pal, v->strip, v->width, v->pad,
            y, false, NULL, NULL);
        copy_out(v, map, pitch, at, cell_h);
    }
    tam_vte_term_free(&t);
}

/* An empty display: all of it, or what the pointer left and came to. */
static void draw_empty(struct tb_view *v, int index, uint8_t *map,
    size_t pitch) {
    bool all = v->stale_all[index];
    struct tam_vte_palette pal;
    tam_vte_palette_default(&pal);
    if (all) {
        fill(v, pal.bg, map, pitch, 0, v->height);
    } else {
        int tops[2] = {v->ptr_drawn_y[index], v->ptr_y};
        for (int i = 0; i < 2; i++) {
            if (tops[i] >= 0) {
                int end = tops[i] + ARROW_H * v->scale;
                fill(v, pal.bg, map, pitch, tops[i],
                    end < v->height ? end : v->height);
            }
        }
    }
    if (v->note[0][0] != '\0') {
        draw_note(v, index, all, map, pitch);
    }
    if (all || pointer_dirty(v, index, 0, v->status_h)) {
        draw_status(v, map, pitch);
    }
}

static void draw_console(struct tb_view *v, int index, uint8_t *map,
    size_t pitch) {
    struct tb_console *c = v->console;
    tb_console_sync(c);
    struct tam_vte_term *t = &c->term;
    bool all = v->stale_all[index] || c->all_serial > v->drawn[index];
    int cell_h = v->font.cell_h;
    int grid_top = v->status_h + v->pad;
    int grid_end = grid_top + t->rows * cell_h;
    int foot_top = v->height - v->footer_h;
    if (all || pointer_dirty(v, index, 0, v->status_h)) {
        draw_status(v, map, pitch);
    }
    if (all || pointer_dirty(v, index, v->status_h, grid_top)) {
        fill(v, t->pal.bg, map, pitch, v->status_h, grid_top);
    }
    if (all || pointer_dirty(v, index, grid_end, foot_top)) {
        fill(v, t->pal.bg, map, pitch, grid_end, foot_top);
    }
    for (int y = 0; y < t->rows; y++) {
        int at = grid_top + y * cell_h;
        if (all || row_stale(v, index, y) ||
            pointer_dirty(v, index, at, at + cell_h)) {
            tam_vte_render_row(t, &v->font, &t->pal, v->strip, v->width,
                v->pad, y, v->focused, &c->sel, NULL);
            copy_out(v, map, pitch, at, cell_h);
        }
    }
    if (v->footer_h > 0 && (all || c->footer_serial > v->drawn[index] ||
            pointer_dirty(v, index, foot_top, v->height))) {
        tam_vte_render_footer(&v->font, &t->pal, v->strip, v->width,
            v->footer_h, v->pad, t->footer_left, t->footer_right,
            v->focused);
        copy_out(v, map, pitch, foot_top, v->footer_h);
    }
    v->drawn[index] = c->serial;
}

void tb_view_draw(struct tb_view *v, int index, void *map, size_t pitch) {
    if (v->console == NULL) {
        draw_empty(v, index, map, pitch);
    } else {
        draw_console(v, index, map, pitch);
    }
    v->ptr_drawn_x[index] = v->ptr_shown_x = v->ptr_x;
    v->ptr_drawn_y[index] = v->ptr_shown_y = v->ptr_y;
    v->stale_all[index] = false;
}
