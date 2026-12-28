/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef TAM_BALM_LOGIN_H
#define TAM_BALM_LOGIN_H

#include <tam.h>

/* Run the console under a separate process that can stop a hung event loop. */
int tb_login_run(int (*console)(int heartbeat, void *data), void *data);
int tb_login_watch(tam_loop_t *loop, int *heartbeat);

#endif
