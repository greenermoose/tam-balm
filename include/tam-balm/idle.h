/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Each display's own idle time, and which have blanked. Only marks outputs;
 * tb_card_light() is what turns them off and on. Times are in milliseconds
 * from any steady clock. */
#ifndef TAM_BALM_IDLE_H
#define TAM_BALM_IDLE_H

#include <stdbool.h>
#include <stdint.h>

#include "tam-balm/card.h"

/* The user is using the outputs whose bit is set in mask: their idle time
 * starts again. Returns true when one of them was blank. */
bool tb_idle_use(struct tb_card *c, unsigned mask, uint64_t now);
/* Start the time of any output that has none yet: one just plugged in. */
void tb_idle_new(struct tb_card *c, uint64_t now);
/* Blank every output idle for after or longer, setting blanked when any was.
 * Returns how long until the next one is due, or 0 when none will be. */
uint64_t tb_idle_check(struct tb_card *c, uint64_t now, uint64_t after,
    bool *blanked);

#endif
