/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lending the screen to someone else: give the displays, the input devices
 * and the login session back, and take them again later. The terminals run
 * on meanwhile. */
#ifndef TAM_BALM_HANDOFF_H
#define TAM_BALM_HANDOFF_H

struct tb_app;

/* Give everything back, or take it again after that. Does nothing while a
 * return is still waiting for our VT. */
void tb_handoff_toggle(struct tb_app *a);

#endif
