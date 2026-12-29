/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Remembering the Tuple, Mirror or Wend mode between runs. */
#ifndef TAM_BALM_MODE_H
#define TAM_BALM_MODE_H

#include "tam-balm/workspace.h"

/* The saved mode; Tuple when there is none or it cannot be understood. */
enum tb_ws_mode tb_mode_load(const char *path);
/* Returns -1, with errno, when nothing was saved. */
int tb_mode_save(const char *path, enum tb_ws_mode mode);

#endif
