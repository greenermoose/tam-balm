/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The nine terminals, the displays that show them and which one has the
 * keyboard. No graphics card and no event loop here. */
#ifndef TAM_BALM_DESK_H
#define TAM_BALM_DESK_H

#include <stdbool.h>
#include <stddef.h>

#include "tam-balm/console.h"
#include "tam-balm/view.h"
#include "tam-balm/workspace.h"

struct tb_desk {
    struct tb_workspaces ws;
    struct tb_console term[TB_WS_TERMINALS];
    bool open[TB_WS_TERMINALS];
    struct tb_view view[TB_WS_MAX_OUTPUTS]; /* left to right */
    size_t count, focus;
    char *const *argv;
    /* A terminal started. */
    void (*opened)(void *ctx, size_t index);
    void *ctx;
};

/* No displays yet. opened may be NULL. */
void tb_desk_init(struct tb_desk *d, char *const *argv,
    void (*opened)(void *ctx, size_t index), void *ctx);
/* Add a display to the right of the others. */
int tb_desk_add_display(struct tb_desk *d, const struct tb_view_config *cfg,
    char *err, size_t errlen);
/* Choose the display with the keyboard and start the terminals shown.
 * Returns -1, with the reason in err, when one could not start. */
int tb_desk_start(struct tb_desk *d, size_t focus, char *err, size_t errlen);
/* Hang up every terminal and drop the displays. */
void tb_desk_free(struct tb_desk *d);

/* Show workspace number, starting any empty terminal it covers. */
void tb_desk_workspace(struct tb_desk *d, unsigned number);
/* The workspace shown before. */
void tb_desk_back(struct tb_desk *d);
/* Move the keyboard one display left (-1) or right (1), going round. */
void tb_desk_focus(struct tb_desk *d, int step);
/* Close a terminal and leave its displays empty. Returns how many are left. */
size_t tb_desk_close(struct tb_desk *d, size_t index);
/* Choose terminal sizes again, after a program asked for a footer. */
void tb_desk_refit(struct tb_desk *d);

/* The terminal with the keyboard, or NULL on an empty display. */
struct tb_console *tb_desk_focused(struct tb_desk *d);

#endif
