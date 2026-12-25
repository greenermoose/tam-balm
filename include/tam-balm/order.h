/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The order the displays stand in, left to right. A text console is told no
 * positions, so the user may list the display names in a file. */
#ifndef TAM_BALM_ORDER_H
#define TAM_BALM_ORDER_H

#include <stddef.h>

#define TB_ORDER_MAX 8
#define TB_ORDER_NAME_MAX 40

struct tb_order {
    char names[TB_ORDER_MAX][TB_ORDER_NAME_MAX];
    size_t count;
};

/* One name per line; blank lines and lines starting with # do not count.
 * Names too long and names past the eighth are dropped. */
void tb_order_parse(struct tb_order *o, const char *text, size_t len);
/* Read a file of names. A missing file, or a NULL path, gives an empty list.
 * Returns 0, or -1 with errno and an empty list when there is a file that
 * cannot be used. */
int tb_order_load(struct tb_order *o, const char *path);

#endif
