/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Remembering the Set, Mirror or Separate mode between runs. */
#ifndef TAM_BALM_MODE_H
#define TAM_BALM_MODE_H

#include "tam-balm/workspace.h"

/* $XDG_STATE_HOME/tam-balm/mode. The caller frees it; NULL when there is no
 * home to keep it in. */
char *tb_mode_path(void);
/* The saved mode; Set when there is none or it cannot be understood. */
enum tb_ws_mode tb_mode_load(const char *path);
/* Returns -1, with errno, when nothing was saved. */
int tb_mode_save(const char *path, enum tb_ws_mode mode);

#endif
