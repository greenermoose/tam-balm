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

/* The right end of the status line: the name and version, a space, and the
 * X in three columns, as wide a target as a workspace's number. */
#define TITLE "tam-balm v" TB_VERSION
#define TITLE_COLS ((int)sizeof(TITLE) - 1)
#define CLOSE_COLS 3

/* Large Tamlinux tree (tamarack) from tamlinux/ASCII-ART (6 rows x 8 cols):
 *
 *    /\
 *   /\/\
 *  ///\\\
 * ///\/\\\
 * /  ||  \
 *    ||
 */
#define TREE_ROWS 6
#define TREE_COLS 8
static const char *const tree_lines[TREE_ROWS] = {
    "   /\\   ",
    "  /\\/\\  ",
    " ///\\\\\\ ",
    "///\\/\\\\\\",
    "/  ||  \\",
    "   ||   ",
};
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

void tb_view_bare(struct tb_view *v, bool bare) {
    if (v->bare != bare) {
        v->bare = bare;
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
    unsigned workspace, const char *mode, unsigned first_tag,
    unsigned tag_step, unsigned open_tags) {
    if (v->workspaces != workspaces || v->workspace != workspace ||
        v->mode != mode || v->first_tag != first_tag ||
        v->tag_step != tag_step || v->open_tags != open_tags) {
        v->first_tag = first_tag;
        v->tag_step = tag_step;
        v->open_tags = open_tags;
        v->workspaces = workspaces;
        v->workspace = workspace;
        v->mode = mode;
        mark_all(v);
    }
}

void tb_view_tip(struct tb_view *v,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]) {
    if (memcmp(v->tip, tip, sizeof(v->tip)) != 0) {
        memcpy(v->tip, tip, sizeof(v->tip));
        mark_all(v);
    }
}

void tb_view_menu(struct tb_view *v, const char *const *labels, size_t count,
    size_t selected) {
    bool open = labels != NULL && count > 0;
    if (count > TB_GO_MAX) {
        count = TB_GO_MAX;
    }
    if (!open) {
        if (v->menu_open || v->menu_count != 0) {
            v->menu_open = false;
            v->menu_count = 0;
            v->menu_selected = 0;
            mark_all(v);
        }
        return;
    }
    if (selected >= count) {
        selected = count - 1;
    }
    bool changed = !v->menu_open || v->menu_count != count ||
        v->menu_selected != selected;
    for (size_t i = 0; i < count; i++) {
        char next[TB_GO_LABEL_MAX];
        snprintf(next, sizeof(next), "%s", labels[i] != NULL ? labels[i] : "");
        if (strcmp(v->menu_labels[i], next) != 0) {
            memcpy(v->menu_labels[i], next, sizeof(next));
            changed = true;
        }
    }
    v->menu_open = true;
    v->menu_count = count;
    v->menu_selected = selected;
    if (changed) {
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

void tb_view_clock(struct tb_view *v, const char *text) {
    const char *next = text != NULL ? text : "";
    if (strncmp(v->clock, next, sizeof(v->clock) - 1) != 0) {
        snprintf(v->clock, sizeof(v->clock), "%s", next);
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
    if (v->bare || v->ask[0] != '\0' || v->notice[0] != '\0' || y < 0 ||
        y >= v->status_h || x < v->pad) {
        return -1;
    }
    int col = (x - v->pad) / v->font.cell_w;
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    return col < cols ? col : -1;
}

bool tb_view_on_go(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y);
    return col >= 0 && col < TB_VIEW_GO_COLS;
}

unsigned tb_view_on_workspace(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y);
    return col >= TB_VIEW_WS_COL &&
        col < TB_VIEW_WS_COL + 3 * (int)v->workspaces
        ? (unsigned)(col - TB_VIEW_WS_COL) / 3 + 1 : 0;
}

bool tb_view_on_mode(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y);
    if (v->mode == NULL || col < 0) {
        return false;
    }
    int first = TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2;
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

/* How many columns Go, the workspaces, the mode and the scroll distance take. */
static int status_left(const struct tb_view *v) {
    int n = TB_VIEW_WS_COL + 3 * (int)v->workspaces;
    if (v->mode != NULL) {
        n += 2 + (int)strlen(v->mode);
    }
    const struct tam_vte_term *shown =
        v->console != NULL ? &v->console->term : NULL;
    if (shown != NULL && !shown->alt_screen && shown->view_offset > 0) {
        n += snprintf(NULL, 0, "  %d %s back", shown->view_offset,
            shown->view_offset == 1 ? "line" : "lines");
    }
    return n;
}

/* The first column of the X; -1 on an empty display, which has nothing to
 * close, or one too narrow for it. */
static int close_col(const struct tb_view *v) {
    int col = (v->width - 2 * v->pad) / v->font.cell_w - CLOSE_COLS;
    return v->console != NULL && col >= status_left(v) ? col : -1;
}

/* The first column of the centered clock; -1 when empty or too narrow to fit
 * between the left items and the close X. */
static int clock_col(const struct tb_view *v, int *len_out) {
    int len = (int)strlen(v->clock);
    if (len <= 0) {
        return -1;
    }
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int first = (cols - len) / 2;
    int left = status_left(v);
    int right = close_col(v);
    int limit = right >= 0 ? right - 1 : cols;
    if (first < left + 2 || first + len > limit) {
        return -1;
    }
    if (len_out != NULL) {
        *len_out = len;
    }
    return first;
}

bool tb_view_on_clock(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y), len = 0;
    int first = clock_col(v, &len);
    return first >= 0 && col >= first && col < first + len;
}

bool tb_view_on_close(const struct tb_view *v, int x, int y) {
    int col = status_col(v, x, y), first = close_col(v);
    return first >= 0 && col >= first && col < first + CLOSE_COLS;
}

/* The centered clock, the name and version before the X's place (left out
 * before the clock when space is tight), and the X, lighter under the
 * pointer. */
static void draw_right(struct tb_view *v, struct tam_vte_term *t, int cols) {
    int clen = 0, ccol = clock_col(v, &clen);
    if (ccol >= 0) {
        say(t, "\033[1;%dH%s%s\033[39;100m", ccol + 1,
            tb_view_on_clock(v, v->ptr_x, v->ptr_y)
                ? "\033[97;48;5;243m" : "", v->clock);
    }
    int title = cols - CLOSE_COLS - 1 - TITLE_COLS;
    int min_title = status_left(v) + 2;
    if (ccol >= 0 && ccol + clen + 2 > min_title) {
        min_title = ccol + clen + 2;
    }
    if (title >= min_title) {
        say(t, "\033[1;%dH%s", title + 1, TITLE);
    }
    int col = close_col(v);
    if (col >= 0) {
        say(t, "\033[1;%dH%s X \033[39;100m", col + 1,
            tb_view_on_close(v, v->ptr_x, v->ptr_y)
                ? "\033[97;48;5;243m" : "");
    }
}

/* The tags, three columns each: [n] the one this display shows, on the
 * accent color when it has the keyboard, and n with a dot for another that
 * has a terminal. Then the mode and how far back a scrolled screen is, with
 * the version and the X at the right; or the question. What is under the
 * pointer is lighter. */
static void draw_status(struct tb_view *v, uint8_t *map, size_t pitch) {
    if (v->bare && v->console != NULL) {
        fill(v, v->console->term.pal.bg, map, pitch, 0, v->status_h);
        return;
    }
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
        const char *go_look = v->menu_open ? "\033[1;30;46m"
            : tb_view_on_go(v, v->ptr_x, v->ptr_y) ? "\033[97;48;5;243m" : "";
        say(&t, "%s Go \033[22;39;100m ", go_look);
        /* Moving the pointer on or off the line draws it again. */
        unsigned over = tb_view_on_workspace(v, v->ptr_x, v->ptr_y);
        for (unsigned i = 1; i <= v->workspaces; i++) {
            unsigned tag = v->first_tag + (i - 1) * v->tag_step;
            bool shown = i == v->workspace;
            const char *look = shown && v->focused ? "\033[1;30;46m"
                : i == over ? "\033[97;48;5;243m" : "";
            const char *end = shown ? "]"
                : (v->open_tags >> (tag - 1)) & 1u ? "\xc2\xb7" : " ";
            say(&t, "%s%s%u%s\033[22;39;100m", look, shown ? "[" : " ", tag,
                end);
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
        draw_right(v, &t, cols);
    }
    tam_vte_render_row(&t, &v->font, &t.pal, v->strip, v->width, v->pad, 0,
        false, NULL, NULL);
    copy_out(v, map, pitch, 0, v->status_h);
    tam_vte_term_free(&t);
}

static int text_cols(const char *s) {
    int n = 0;
    for (; *s != '\0'; s++) {
        if (*s == '\033' && s[1] == '[') {
            s += 2;
            while (*s != '\0' && ((unsigned char)*s < 0x40 ||
                    (unsigned char)*s > 0x7e)) {
                s++;
            }
            if (*s == '\0') {
                break;
            }
            continue;
        }
        n += ((unsigned char)*s & 0xc0) != 0x80;
    }
    return n;
}

static int menu_cols(const struct tb_view *v) {
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int wide = TB_VIEW_GO_COLS;
    for (size_t i = 0; i < v->menu_count; i++) {
        int n = text_cols(v->menu_labels[i]) + 4;
        if (n > wide) {
            wide = n;
        }
    }
    return wide > cols ? cols : wide;
}

static int menu_rows(const struct tb_view *v) {
    if (!v->menu_open || v->menu_count == 0 || v->font.cell_h <= 0) {
        return 0;
    }
    int max_rows = (v->height - v->status_h) / v->font.cell_h;
    if (max_rows <= 0) {
        return 0;
    }
    return (int)v->menu_count < max_rows ? (int)v->menu_count : max_rows;
}

int tb_view_on_menu(const struct tb_view *v, int x, int y) {
    if (!v->menu_open || v->ask[0] != '\0' || v->notice[0] != '\0') {
        return -1;
    }
    int rows = menu_rows(v);
    int wide = menu_cols(v);
    if (rows <= 0 || wide <= 0) {
        return -1;
    }
    if (x < v->pad || x >= v->pad + wide * v->font.cell_w ||
        y < v->status_h || y >= v->status_h + rows * v->font.cell_h) {
        return -1;
    }
    return (y - v->status_h) / v->font.cell_h;
}

/* The Go dropdown menu, anchored under "Go" at column 0. */
static void draw_menu(struct tb_view *v, uint8_t *map, size_t pitch) {
    if (!v->menu_open || v->ask[0] != '\0' || v->notice[0] != '\0') {
        return;
    }
    int rows = menu_rows(v);
    int wide = menu_cols(v);
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    if (rows <= 0 || wide <= 0 || cols <= 0) {
        return;
    }
    struct tam_vte_term t;
    if (tam_vte_term_init(&t, cols, rows) < 0) {
        return;
    }
    say(&t, "\033[?25l\033[?7l");
    for (int i = 0; i < rows; i++) {
        const char *look = (size_t)i == v->menu_selected
            ? "\033[1;30;46m" : "\033[22;97;48;5;238m";
        say(&t, "\033[%d;1H%s%*s\033[%d;1H  %s\033[22;39;49m", i + 1, look,
            wide, "", i + 1, v->menu_labels[i]);
    }
    size_t x = (size_t)v->pad;
    size_t span = (size_t)(wide * v->font.cell_w) * sizeof(*v->strip);
    int cell_h = v->font.cell_h;
    for (int i = 0; i < rows; i++) {
        int at = v->status_h + i * cell_h;
        if (at + cell_h > v->height) {
            break;
        }
        tam_vte_render_row(&t, &v->font, &t.pal, v->strip, v->width, v->pad,
            i, false, NULL, NULL);
        for (int y = 0; y < cell_h; y++) {
            uint8_t *line = map + (size_t)(at + y) * pitch;
            memcpy(line + x * sizeof(*v->strip),
                v->strip + (size_t)y * (size_t)v->width + x, span);
            draw_pointer_line(v, (uint32_t *)(void *)line, at + y);
        }
    }
    tam_vte_term_free(&t);
}

/* The help box, under what the pointer is on. It is drawn last, over the
 * terminal's rows. */
static void draw_tip(struct tb_view *v, uint8_t *map, size_t pitch) {
    if (v->menu_open || v->tip[0][0] == '\0') {
        return;
    }
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int wide = 0, lines = 0;
    while (lines < TB_VIEW_TIP_LINES && v->tip[lines][0] != '\0') {
        int n = text_cols(v->tip[lines++]) + 2;
        wide = n > wide ? n : wide;
    }
    wide = wide > cols ? cols : wide;
    unsigned over = tb_view_on_workspace(v, v->ptr_x, v->ptr_y);
    int col;
    if (tb_view_on_go(v, v->ptr_x, v->ptr_y)) {
        col = 0;
    } else if (over != 0) {
        col = TB_VIEW_WS_COL + 3 * ((int)over - 1);
    } else if (tb_view_on_clock(v, v->ptr_x, v->ptr_y)) {
        int clen = 0, ccol = clock_col(v, &clen);
        col = ccol >= 0 ? ccol + (clen - wide) / 2 : (cols - wide) / 2;
    } else {
        col = TB_VIEW_WS_COL + 3 * (int)v->workspaces + 2;
    }
    if (col + wide > cols) {
        col = cols - wide;
    }
    if (col < 0) {
        col = 0;
    }
    struct tam_vte_term t;
    if (tam_vte_term_init(&t, cols, TB_VIEW_TIP_LINES) < 0) {
        return;
    }
    say(&t, "\033[?25l\033[?7l");
    for (int i = 0; i < lines; i++) {
        say(&t, "\033[%d;%dH\033[97;48;5;238m%*s\033[%d;%dH %s", i + 1,
            col + 1, wide, "", i + 1, col + 1, v->tip[i]);
    }
    size_t x = (size_t)(v->pad + col * v->font.cell_w);
    size_t span = (size_t)(wide * v->font.cell_w) * sizeof(*v->strip);
    int cell_h = v->font.cell_h;
    for (int i = 0; i < lines; i++) {
        int at = v->status_h + i * cell_h;
        if (at + cell_h > v->height) {
            break;
        }
        tam_vte_render_row(&t, &v->font, &t.pal, v->strip, v->width, v->pad,
            i, false, NULL, NULL);
        for (int y = 0; y < cell_h; y++) {
            uint8_t *line = map + (size_t)(at + y) * pitch;
            memcpy(line + x * sizeof(*v->strip),
                v->strip + (size_t)y * (size_t)v->width + x, span);
            draw_pointer_line(v, (uint32_t *)(void *)line, at + y);
        }
    }
    tam_vte_term_free(&t);
}

static uint32_t blend_rgb(uint32_t bg, uint32_t fg, unsigned a) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned b = (bg >> shift) & 0xffu;
        unsigned f = (fg >> shift) & 0xffu;
        unsigned v = (b * (255u - a) + f * a + 127u) / 255u;
        out |= v << shift;
    }
    return out;
}

static uint32_t dim_rgb(uint32_t c) {
    return (c >> 1) & 0x7f7f7fu;
}

static void draw_tree_glyph(struct tb_view *v, int x0, char ch, uint32_t fg) {
    const struct tam_vte_glyph *g =
        tam_vte_font_glyph(&v->font, (uint32_t)(unsigned char)ch, 1);
    if (g == NULL || g->mask == NULL) {
        return;
    }
    int cw = v->font.cell_w, ch_px = v->font.cell_h;
    for (int gy = 0; gy < ch_px; gy++) {
        uint32_t *row = v->strip + (size_t)gy * (size_t)v->width;
        const uint8_t *m = g->mask + (size_t)gy * (size_t)cw;
        for (int gx = 0; gx < cw && x0 + gx < v->width; gx++) {
            if (x0 + gx >= 0 && m[gx] != 0) {
                row[x0 + gx] = blend_rgb(row[x0 + gx], fg, m[gx]);
            }
        }
    }
}

/* Blend one row of the subdued Large Tamlinux tree into v->strip on unwritten
 * backdrop cells of an active console row. */
static void overlay_console_tree(struct tb_view *v, const struct tb_console *c,
    int y) {
    const struct tam_vte_term *t = &c->term;
    if (t->alt_screen || t->cols < TREE_COLS || t->rows < TREE_ROWS) {
        return;
    }
    int tree_top = (t->rows - TREE_ROWS) / 2;
    if (y < tree_top || y >= tree_top + TREE_ROWS) {
        return;
    }
    int tree_col = (t->cols - TREE_COLS) / 2;
    const char *line = tree_lines[y - tree_top];
    int row_cols = 0;
    const struct tam_vte_cell *row = tam_vte_term_view_row(t, y, &row_cols);
    int abs_y = t->sb_len - t->view_offset + y;
    bool show_cursor = t->cursor_visible && t->view_offset == 0;
    uint32_t leaf = dim_rgb(t->pal.index[2]);
    uint32_t trunk = dim_rgb(t->pal.index[3]);
    for (int tc = 0; tc < TREE_COLS; tc++) {
        char ch = line[tc];
        if (ch == ' ') {
            continue;
        }
        int col = tree_col + tc;
        if (show_cursor && col == t->cx && y == t->cy) {
            continue;
        }
        if (tam_vte_sel_contains(&c->sel, col, abs_y)) {
            continue;
        }
        if (row != NULL && col < row_cols) {
            const struct tam_vte_cell *cell = &row[col];
            if (cell->cp != ' ' || cell->bg != TAM_VTE_COLOR_DEFAULT ||
                (cell->attrs & TAM_VTE_ATTR_INVERSE) != 0) {
                continue;
            }
        }
        draw_tree_glyph(v, v->pad + col * v->font.cell_w, ch,
            ch == '|' ? trunk : leaf);
    }
}

/* The note and the subdued Large Tamlinux tree below it, centered over an
 * empty display already filled. */
static void draw_empty_content(struct tb_view *v, int index, bool all,
    const struct tam_vte_palette *pal, uint8_t *map, size_t pitch) {
    int cols = (v->width - 2 * v->pad) / v->font.cell_w;
    int cell_h = v->font.cell_h;
    bool has_note = v->note[0][0] != '\0';
    int note_rows = has_note ? TB_VIEW_NOTE_LINES : 0;
    int room = v->height - v->status_h;
    int gap = (has_note && (note_rows + 1 + TREE_ROWS) * cell_h <= room) ? 1 : 0;
    int total_rows = note_rows + gap + TREE_ROWS;
    int top = v->status_h + (room - total_rows * cell_h) / 2;
    if (top < v->status_h) {
        top = v->status_h;
    }

    if (has_note) {
        struct tam_vte_term t;
        if (tam_vte_term_init(&t, cols, TB_VIEW_NOTE_LINES) == 0) {
            say(&t, "\033[?25l");
            for (int i = 0; i < TB_VIEW_NOTE_LINES; i++) {
                int len = (int)strlen(v->note[i]);
                len = len > cols ? cols : len;
                say(&t, "\033[%d;%dH%.*s", i + 1, (cols - len) / 2 + 1, len,
                    v->note[i]);
            }
            for (int y = 0; y < TB_VIEW_NOTE_LINES; y++) {
                int at = top + y * cell_h;
                if (at + cell_h > v->height) {
                    break;
                }
                if (!all && !pointer_dirty(v, index, at, at + cell_h)) {
                    continue;
                }
                tam_vte_render_row(&t, &v->font, pal, v->strip, v->width,
                    v->pad, y, false, NULL, NULL);
                copy_out(v, map, pitch, at, cell_h);
            }
            tam_vte_term_free(&t);
        }
    }

    if (cols < TREE_COLS) {
        return;
    }
    int tree_top = top + (note_rows + gap) * cell_h;
    int tree_col = (cols - TREE_COLS) / 2;
    uint32_t leaf = dim_rgb(pal->index[2]);
    uint32_t trunk = dim_rgb(pal->index[3]);
    for (int r = 0; r < TREE_ROWS; r++) {
        int at = tree_top + r * cell_h;
        if (at + cell_h > v->height) {
            break;
        }
        if (!all && !pointer_dirty(v, index, at, at + cell_h)) {
            continue;
        }
        size_t n = (size_t)v->width * (size_t)cell_h;
        for (size_t i = 0; i < n; i++) {
            v->strip[i] = pal->bg;
        }
        const char *line = tree_lines[r];
        for (int tc = 0; tc < TREE_COLS; tc++) {
            if (line[tc] != ' ') {
                draw_tree_glyph(v, v->pad + (tree_col + tc) * v->font.cell_w,
                    line[tc], line[tc] == '|' ? trunk : leaf);
            }
        }
        copy_out(v, map, pitch, at, cell_h);
    }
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
    draw_empty_content(v, index, all, &pal, map, pitch);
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
            overlay_console_tree(v, c, y);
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
    draw_menu(v, map, pitch);
    draw_tip(v, map, pitch);
    v->ptr_drawn_x[index] = v->ptr_shown_x = v->ptr_x;
    v->ptr_drawn_y[index] = v->ptr_shown_y = v->ptr_y;
    v->stale_all[index] = false;
}
