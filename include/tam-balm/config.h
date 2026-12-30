/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The user's settings, which the desktop shares: ~/.config/tamlinux/idle.ini
 * and keyboard.ini. Its profile in tam-twig reads the same files with the same
 * defaults and limits. */
#ifndef TAM_BALM_CONFIG_H
#define TAM_BALM_CONFIG_H

#include <tam.h>

#define TB_BLANK_AFTER_DEFAULT 300 /* seconds */
#define TB_SUSPEND_AFTER_DEFAULT 0
#define TB_IDLE_AFTER_MAX 86400

#define TB_REPEAT_DELAY_DEFAULT 250 /* milliseconds */
#define TB_REPEAT_DELAY_MAX 5000
#define TB_REPEAT_RATE_DEFAULT 40 /* repeats per second */
#define TB_REPEAT_RATE_MAX 200

struct tb_repeat {
    unsigned delay; /* before a held key repeats */
    unsigned rate;
};

struct tb_config {
    unsigned blank_after;   /* idle seconds before a display blanks; 0: never */
    unsigned suspend_after; /* the same, before the computer suspends */
};

/* Our own file called leaf under one of the user's directories, such as
 * ~/.config/tam-balm/go.ini. The caller frees it; NULL when there is no
 * home. */
char *tb_path(tam_xdg_kind_t kind, const char *leaf);
/* Read the file into cfg, which starts with the defaults. A missing file is
 * not an error. Returns 0, or -1 when something in it was not understood; the
 * rest still counts. */
int tb_config_load(struct tb_config *cfg, const char *path);
/* Read ~/.config/tamlinux/keyboard.ini at path the same way. */
int tb_repeat_load(struct tb_repeat *repeat, const char *path);
/* The path of leaf in ~/.config/tamlinux. The caller frees it; NULL when there
 * is no home. */
char *tb_shared_path(const char *leaf);

#endif
