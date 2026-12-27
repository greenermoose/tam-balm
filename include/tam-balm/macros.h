/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The user's text macros, from the action files tam-pane also reads:
 * ~/.config/tamlinux/actions and the actions.d folders. libtam-actions
 * parses them. */
#ifndef TAM_BALM_MACROS_H
#define TAM_BALM_MACROS_H

#include <stdint.h>

#include <tam.h>
#include <tam_actions.h>
#include <tam_vte_keys.h>

struct tb_macros {
    tam_actions_t *set; /* the last good files, or NULL */
    char error[200];    /* why the files on disk are not in use, or empty */
    tam_watch_t *watch;
    void (*changed)(void *ctx);
    void *ctx;
};

/* Read the files. When they have a mistake, says where in error, keeps the
 * set it had and returns -1. */
int tb_macros_load(struct tb_macros *m);
/* Load again and call changed each time the user's file changes. Returns -1
 * when it cannot be watched, such as when its folder does not exist. */
int tb_macros_watch(struct tb_macros *m, tam_loop_t *loop,
    void (*changed)(void *ctx), void *ctx);
/* Call before freeing the loop. */
void tb_macros_free(struct tb_macros *m);

/* The action for typing somewhere that this key runs with the modifiers now
 * held, or NULL. Good until the next load. */
const struct tam_action_entry *tb_macros_find(const struct tb_macros *m,
    const struct tam_vte_kbd *kbd, uint32_t code);

#endif
