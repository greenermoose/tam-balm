/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The user's settings, from ~/.config/tam-balm/tam-balm.ini. */
#ifndef TAM_BALM_CONFIG_H
#define TAM_BALM_CONFIG_H

#define TB_BLANK_AFTER_DEFAULT 300 /* seconds */
#define TB_BLANK_AFTER_MAX 86400

struct tb_config {
    unsigned blank_after; /* idle seconds before a display blanks; 0: never */
};

/* $XDG_CONFIG_HOME/tam-balm/tam-balm.ini. The caller frees it; NULL when
 * there is no home. */
char *tb_config_path(void);
/* Read the file into cfg, which starts with the defaults. A missing file is
 * not an error. Returns 0, or -1 when something in it was not understood; the
 * rest still counts. */
int tb_config_load(struct tb_config *cfg, const char *path);

#endif
