/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The top-bar Go menu: built-in defaults filtered by $PATH, optional user
 * entries from ~/.config/tam-balm/go.ini, and open/selection state. */
#ifndef TAM_BALM_GO_H
#define TAM_BALM_GO_H

#include <stdbool.h>
#include <stddef.h>

#define TB_GO_MAX 24
#define TB_GO_LABEL_MAX 48
#define TB_GO_ARGV_MAX 16

enum tb_go_kind {
    TB_GO_DESKTOP = 0, /* run tam-desktop via VT handoff */
    TB_GO_COMMAND,     /* run argv in an unused workspace */
    TB_GO_QUIT,        /* ask to quit tam-balm to the console shell */
};

struct tb_go_entry {
    enum tb_go_kind kind;
    char label[TB_GO_LABEL_MAX];
    char *argv[TB_GO_ARGV_MAX + 1]; /* heap-owned strings, NULL-terminated */
};

struct tb_go_menu {
    struct tb_go_entry entries[TB_GO_MAX];
    size_t count;
    bool open;
    size_t display;  /* display index showing the open menu */
    size_t selected; /* highlighted entry, 0 .. count - 1 */
};

void tb_go_init(struct tb_go_menu *m);
void tb_go_free(struct tb_go_menu *m);

/* Load built-in defaults (filtered by path_env, or $PATH when NULL) and any
 * optional user configuration at config_path (may be NULL or missing).
 * Returns 0 on success (including missing file), -1 if config_path had
 * unreadable content or parse errors (usable entries are still loaded). */
int tb_go_load(struct tb_go_menu *m, const char *config_path,
    const char *path_env);

/* Open the menu on display (selecting row 0), or close it. */
void tb_go_open(struct tb_go_menu *m, size_t display);
void tb_go_close(struct tb_go_menu *m);
/* Move selection by delta (-1 or +1) with wrap-around. */
void tb_go_move(struct tb_go_menu *m, int delta);
/* Select an exact row index when in range. */
void tb_go_select(struct tb_go_menu *m, size_t index);

#endif
