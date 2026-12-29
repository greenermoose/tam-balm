/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A real program on a real pseudo-terminal, drawn into plain memory. */
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "check.h"
#include "tam-balm/console.h"
#include "tam-balm/view.h"

enum { WIDTH = 640, HEIGHT = 360, PITCH = (WIDTH + 16) * 4 };

/* Read until the screen shows text, or the program ends. */
static bool wait_for(struct tb_console *c, const char *text) {
    for (;;) {
        char *dump = tam_vte_term_dump_text(&c->term, NULL);
        bool found = dump != NULL && strstr(dump, text) != NULL;
        free(dump);
        if (found || c->closed) {
            return found;
        }
        struct pollfd p = {.fd = c->pty.master, .events = POLLIN};
        if (poll(&p, 1, 10000) <= 0) {
            return false;
        }
        (void)tb_console_read(c);
    }
}

static struct tam_vte_kbd kbd;

static void type(struct tb_console *c, uint32_t code) {
    tam_vte_kbd_key(&kbd, code, true);
    (void)tb_console_key(c, &kbd, code, TAM_VTE_KEY_PRESS);
    tam_vte_kbd_key(&kbd, code, false);
    (void)tb_console_key(c, &kbd, code, TAM_VTE_KEY_RELEASE);
}

/* The guard columns past the visible width must never be written. */
static bool guard_intact(const uint32_t *map) {
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = WIDTH; x < PITCH / 4; x++) {
            if (map[y * (PITCH / 4) + x] != 0xdeadbeefu) {
                return false;
            }
        }
    }
    return true;
}

static uint32_t *new_map(void) {
    uint32_t *map = malloc((size_t)PITCH * HEIGHT);
    for (size_t i = 0; map != NULL && i < (size_t)PITCH / 4 * HEIGHT; i++) {
        map[i] = 0xdeadbeefu;
    }
    return map;
}

static bool same_picture(const uint32_t *a, const uint32_t *b) {
    return memcmp(a, b, (size_t)PITCH * HEIGHT) == 0;
}

int main(void) {
    char err[256] = "";
    if (tam_vte_font_find(NULL) == NULL) {
        puts("test_console: skipped, no font installed");
        return 0;
    }
    /* The program echoes what it is typed, then says what it was told. */
    char *const argv[] = {"/bin/sh", "-c", "echo ready; echo $TERM_PROGRAM; "
        "read a; echo got:$a:; read b; printf '\\033]7777;footer;R;L\\007'; "
        "echo footer; read c; exit 3", NULL};
    struct tb_view_config look = {
        .font_pt = 10, .dpi = 96, .width = WIDTH, .height = HEIGHT,
    };
    struct tb_view v;
    CHECK(tb_view_open(&v, &look, err, sizeof(err)) == 0);
    tb_view_focus(&v, true);
    struct tb_console_config cfg = {
        .argv = argv, .width = WIDTH, .height = HEIGHT,
    };
    CHECK(tb_view_fit(&v, false, &cfg.cols, &cfg.rows) == 0);
    struct tb_console c;
    CHECK(tb_console_open(&c, &cfg, err, sizeof(err)) == 0);
    tb_view_attach(&v, &c);
    tam_vte_kbd_init(&kbd);
    CHECK(wait_for(&c, "tam-balm"));

    uint32_t *map[2] = {new_map(), new_map()};
    uint32_t *fresh = new_map();
    CHECK(map[0] != NULL && map[1] != NULL && fresh != NULL);
    CHECK(tb_view_stale(&v, 0) && tb_view_stale(&v, 1));
    tb_view_draw(&v, 0, map[0], PITCH);
    CHECK(!tb_view_stale(&v, 0) && tb_view_stale(&v, 1));
    tb_view_draw(&v, 1, map[1], PITCH);
    CHECK(!tb_view_stale(&v, 1) && same_picture(map[0], map[1]));
    CHECK(guard_intact(map[0]));
    /* Subdued Large Tamlinux tree appears on the active console's unwritten backdrop. */
    size_t leaf_px = 0, trunk_px = 0;
    for (int y = v.status_h; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            uint32_t px = map[0][(size_t)y * (size_t)WIDTH + (size_t)x];
            if (px == c.term.pal.bg) {
                continue;
            }
            unsigned r = (px >> 16) & 0xffu;
            unsigned g = (px >> 8) & 0xffu;
            unsigned b = px & 0xffu;
            if (g > r + 10 && g > b + 10 && g < 128) {
                leaf_px++;
            } else if (r > g + 5 && g > b + 5 && r < 128) {
                trunk_px++;
            }
        }
    }
    CHECK(leaf_px > 0 && trunk_px > 0);

    /* Keys reach the program; Shift works; buffers catch up separately. */
    tam_vte_kbd_key(&kbd, TAM_VTE_KEY_LEFTSHIFT, true);
    type(&c, TAM_VTE_KEY_H);
    tam_vte_kbd_key(&kbd, TAM_VTE_KEY_LEFTSHIFT, false);
    type(&c, TAM_VTE_KEY_I);
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "got:Hi:"));
    CHECK(tb_view_stale(&v, 0) && tb_view_stale(&v, 1));
    tb_view_draw(&v, 0, map[0], PITCH);
    CHECK(!same_picture(map[0], map[1]) && tb_view_stale(&v, 1));

    /* A footer takes rows from the grid and changes the program's size. */
    int rows = c.term.rows;
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "footer"));
    CHECK(tb_view_stale(&v, 1));
    CHECK(c.term.footer_on);
    int cols, fitted;
    CHECK(tb_view_fit(&v, true, &cols, &fitted) == 0 && fitted < rows);
    tb_console_resize(&c, cols, fitted, WIDTH, HEIGHT - v.footer_h);
    CHECK(v.footer_h > 0 && c.term.rows == fitted);
    for (int i = 0; i < 2; i++) {
        tb_view_draw(&v, i, map[i], PITCH);
    }
    CHECK(same_picture(map[0], map[1]) && guard_intact(map[1]));
    /* Drawing only what changed gives the same picture as drawing it all. */
    v.stale_all[0] = true;
    tb_view_draw(&v, 0, fresh, PITCH);
    CHECK(same_picture(map[0], fresh));

    /* The end: the terminal closes and the exit status is the program's. */
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(!wait_for(&c, "never printed") && c.closed);
    int status = 0;
    CHECK(waitpid(c.pty.pid, &status, 0) == c.pty.pid);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 3);
    tb_console_close(&c);

    /* Closing a running program hangs it up. */
    char *const forever[] = {"/bin/sh", "-c", "echo up; exec cat", NULL};
    cfg.argv = forever;
    CHECK(tb_console_open(&c, &cfg, err, sizeof(err)) == 0);
    CHECK(wait_for(&c, "up"));
    pid_t pid = c.pty.pid;
    tb_console_close(&c);
    CHECK(waitpid(pid, &status, 0) == pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP);

    /* What has scrolled off is shown by PgUp and the wheel. */
    char *const lines[] = {"/bin/sh", "-c", "seq 200; echo end; read a; "
        "printf '\\033[?1000hmouse\\n'; read b; "
        "printf '\\033[?1000l\\033[?1049hwhole\\n'; exec cat", NULL};
    cfg.argv = lines;
    CHECK(tb_console_open(&c, &cfg, err, sizeof(err)) == 0);
    CHECK(wait_for(&c, "end"));
    tb_view_attach(&v, NULL);
    tb_view_attach(&v, &c);
    tb_view_draw(&v, 0, map[0], PITCH);
    int half = c.term.rows / 2;
    type(&c, TAM_VTE_KEY_PAGEUP);
    CHECK(c.term.view_offset == half && tb_view_stale(&v, 0));
    tb_view_draw(&v, 0, map[1], PITCH);
    CHECK(!same_picture(map[0], map[1]));
    /* The status line says so: it differs while scrolled back. */
    CHECK(memcmp(map[0], map[1], (size_t)PITCH * (size_t)v.status_h) != 0);
    type(&c, TAM_VTE_KEY_PAGEDOWN);
    CHECK(c.term.view_offset == 0 && tb_view_stale(&v, 0));
    tb_view_draw(&v, 0, map[1], PITCH);
    CHECK(same_picture(map[0], map[1]));
    /* Three lines a notch, away from the user goes back; fine wheels add
     * up. */
    CHECK(tb_console_wheel(&c, -120) && c.term.view_offset == 3);
    CHECK(!tb_console_wheel(&c, -30) && c.term.view_offset == 3);
    CHECK(tb_console_wheel(&c, -30) && c.term.view_offset == 4);
    CHECK(tb_console_wheel(&c, 240) && c.term.view_offset == 0);
    CHECK(!tb_console_wheel(&c, 120));
    /* Typing returns to the bottom. */
    CHECK(tb_console_wheel(&c, -120));
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(c.term.view_offset == 0);
    /* A program that asks for the mouse, or takes the whole screen, is
     * left to do its own scrolling. */
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "mouse"));
    CHECK(!tb_console_wheel(&c, -120));
    type(&c, TAM_VTE_KEY_PAGEUP);
    CHECK(c.term.view_offset == 0);
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "whole"));
    CHECK(!tb_console_wheel(&c, -120));
    /* The key reached it: the terminal echoes it. */
    type(&c, TAM_VTE_KEY_PAGEUP);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "[5~"));
    tb_view_attach(&v, NULL);
    tb_console_close(&c);
    CHECK(waitpid(-1, &status, 0) > 0);

    /* Marking with the mouse. */
    char *const words[] = {"/bin/sh", "-c", "stty -echo; "
        "printf 'alpha beta\\ngamma\\n'; read a; printf '\\033[H\\033[2K"
        "other\\033[4;1H'; read b; printf '\\033[?2004hgo\\n'; "
        "exec cat -v", NULL};
    cfg.argv = words;
    CHECK(tb_console_open(&c, &cfg, err, sizeof(err)) == 0);
    CHECK(wait_for(&c, "gamma"));
    tb_view_attach(&v, &c);
    tb_view_draw(&v, 0, map[0], PITCH);

    /* Pixels to cells, with the nearest cell outside the terminal. */
    int col = -1, row = -1;
    CHECK(tb_view_cell(&v, v.pad + v.font.cell_w * 2,
        v.status_h + v.pad + v.font.cell_h, &col, &row));
    CHECK(col == 2 && row == 1);
    CHECK(!tb_view_cell(&v, 0, 0, &col, &row) && col == 0 && row == 0);
    CHECK(tb_view_cell(&v, 0, v.status_h + v.pad, &col, &row) && col == 0);
    CHECK(!tb_view_cell(&v, WIDTH - 1, HEIGHT - 1, &col, &row));
    CHECK(col == c.term.cols - 1 && row == c.term.rows - 1);

    /* A click marks nothing; dragging does, and it is drawn. */
    CHECK(!tb_console_press(&c, 0, 0, TAM_VTE_SEL_CHAR));
    CHECK(!tb_console_drag(&c, 0, 0));
    CHECK(tb_console_release(&c) == NULL && !c.sel.active);
    CHECK(!tb_console_press(&c, 6, 0, TAM_VTE_SEL_CHAR));
    CHECK(tb_console_drag(&c, 2, 1) && tb_view_stale(&v, 0));
    tb_view_draw(&v, 0, map[1], PITCH);
    CHECK(!same_picture(map[0], map[1]));
    char *text = tb_console_release(&c);
    CHECK(text != NULL && strcmp(text, "beta\ngam") == 0);
    free(text);
    CHECK(!tb_console_drag(&c, 4, 1)); /* the button is up */
    CHECK(tb_console_unmark(&c) && tb_view_stale(&v, 0));
    tb_view_draw(&v, 0, map[1], PITCH);
    CHECK(same_picture(map[0], map[1]));

    /* A word and a line. */
    CHECK(tb_console_press(&c, 7, 0, TAM_VTE_SEL_WORD));
    text = tb_console_release(&c);
    CHECK(text != NULL && strcmp(text, "beta") == 0);
    free(text);
    CHECK(tb_console_press(&c, 7, 0, TAM_VTE_SEL_LINE));
    text = tb_console_release(&c);
    CHECK(text != NULL && strcmp(text, "alpha beta") == 0);
    free(text);

    /* Writing over the marked text takes the mark away. */
    CHECK(c.sel.active);
    type(&c, TAM_VTE_KEY_LEFTSHIFT);
    CHECK(c.sel.active); /* Shift alone is not typing */
    CHECK(tam_vte_pty_queue(&c.pty, "\n", 1) == 0);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "other") && !c.sel.active);

    /* Typing does too. */
    CHECK(tb_console_press(&c, 0, 0, TAM_VTE_SEL_WORD));
    type(&c, TAM_VTE_KEY_ENTER);
    CHECK(!c.sel.active);
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "go"));

    /* Pasted text is put in brackets it cannot close. */
    (void)tb_console_paste(&c, "one\033[201~two\n");
    CHECK(tb_console_flush(&c) == 0);
    CHECK(wait_for(&c, "^[[200~one [201~two"));
    tb_view_attach(&v, NULL);
    tb_console_close(&c);
    CHECK(waitpid(-1, &status, 0) > 0);

    cfg.argv = forever;

    /* A second, smaller display: the terminal takes the size both can hold,
     * and the larger one leaves no pixel unwritten. */
    look.width = 320;
    look.height = 180;
    struct tb_view small;
    CHECK(tb_view_open(&small, &look, err, sizeof(err)) == 0);
    int cols2, rows2;
    CHECK(tb_view_fit(&small, false, &cols2, &rows2) == 0);
    CHECK(tb_console_open(&c, &cfg, err, sizeof(err)) == 0);
    CHECK(wait_for(&c, "up"));
    tb_console_resize(&c, cols2, rows2, 320, 180);
    tb_view_attach(&v, NULL);
    tb_view_attach(&v, &c);
    free(fresh);
    fresh = new_map();
    tb_view_draw(&v, 0, fresh, PITCH);
    size_t untouched = 0;
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            untouched += fresh[y * (PITCH / 4) + x] == 0xdeadbeefu;
        }
    }
    CHECK(untouched == 0 && guard_intact(fresh));
    /* An empty display is all background. */
    tb_view_attach(&v, NULL);
    CHECK(tb_view_stale(&v, 0));
    tb_view_draw(&v, 0, fresh, PITCH);
    CHECK(fresh[0] == fresh[(HEIGHT - 1) * (PITCH / 4) + WIDTH - 1]);
    CHECK(!tb_view_stale(&v, 0) && guard_intact(fresh));
    tb_console_close(&c);

    /* The Go button at the far left, and the mode after three workspaces. */
    tb_view_status(&v, 3, 1, "Tuple", 1, 3, 0);
    int cw = v.font.cell_w;
    CHECK(tb_view_on_go(&v, v.pad, 0));
    CHECK(tb_view_on_go(&v, v.pad + TB_VIEW_GO_COLS * cw - 1, v.status_h - 1));
    CHECK(!tb_view_on_go(&v, v.pad + TB_VIEW_GO_COLS * cw, 0));
    CHECK(!tb_view_on_go(&v, v.pad, v.status_h));
    /* Dropdown menu hit-testing and clean redraw when closed. */
    const char *items[] = {"Desktop", "Quit to shell"};
    tb_view_menu(&v, items, 2, 0);
    CHECK(tb_view_on_menu(&v, v.pad, v.status_h) == 0);
    CHECK(tb_view_on_menu(&v, v.pad + 2 * cw, v.status_h + v.font.cell_h) == 1);
    CHECK(tb_view_on_menu(&v, v.pad, v.status_h - 1) == -1);
    CHECK(tb_view_on_menu(&v, v.pad, v.status_h + 2 * v.font.cell_h) == -1);
    tb_view_draw(&v, 0, fresh, PITCH);
    CHECK(!tb_view_stale(&v, 0) && guard_intact(fresh));
    tb_view_menu(&v, NULL, 0, 0);
    CHECK(tb_view_stale(&v, 0));
    CHECK(tb_view_on_menu(&v, v.pad, v.status_h) == -1);
    tb_view_draw(&v, 0, fresh, PITCH);
    CHECK(!tb_view_stale(&v, 0) && guard_intact(fresh));

    int first = v.pad + (TB_VIEW_WS_COL + 11) * cw;
    CHECK(tb_view_on_mode(&v, first, 0));
    CHECK(tb_view_on_mode(&v, first + 5 * cw - 1, v.status_h - 1));
    CHECK(!tb_view_on_mode(&v, first - 1, 0));
    CHECK(!tb_view_on_mode(&v, first + 5 * cw, 0));
    CHECK(!tb_view_on_mode(&v, first, v.status_h));
    tb_view_ask(&v, "Quit?"); /* the question covers it */
    CHECK(!tb_view_on_mode(&v, first, 0));
    CHECK(!tb_view_on_go(&v, v.pad, 0));
    tb_view_ask(&v, "");

    /* Centered clock in the status line. */
    tb_view_clock(&v, "Tue 29 Dec 13:02");
    int status_cols = (v.width - 2 * v.pad) / cw;
    int clen = (int)strlen("Tue 29 Dec 13:02");
    int cfirst = v.pad + ((status_cols - clen) / 2) * cw;
    CHECK(tb_view_on_clock(&v, cfirst, 0));
    CHECK(tb_view_on_clock(&v, cfirst + clen * cw - 1, v.status_h - 1));
    CHECK(!tb_view_on_clock(&v, cfirst - 1, 0));
    CHECK(!tb_view_on_clock(&v, cfirst + clen * cw, 0));
    CHECK(!tb_view_on_clock(&v, cfirst, v.status_h));
    tb_view_ask(&v, "Quit?");
    CHECK(!tb_view_on_clock(&v, cfirst, 0));
    tb_view_ask(&v, "");
    tb_view_notice(&v, "Saved");
    CHECK(!tb_view_on_clock(&v, cfirst, 0));
    tb_view_notice(&v, "");
    tb_view_clock(&v, "");
    CHECK(!tb_view_on_clock(&v, cfirst, 0));

    tb_view_close(&small);
    tb_view_close(&v);

    /* Text that cannot fit is an error, not a crash. */
    look.width = 8;
    CHECK(tb_view_open(&v, &look, err, sizeof(err)) < 0 && err[0] != '\0');
    look.width = WIDTH;
    look.font_path = "/dev/null";
    CHECK(tb_view_open(&v, &look, err, sizeof(err)) < 0);

    free(map[0]);
    free(map[1]);
    free(fresh);
    CHECK_DONE("test_console");
}
