/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Which terminal each display shows, in the Tuple, Mirror and Wend modes.
 * There are nine terminals, numbered 1 to 9. No display code here. */
#ifndef TAM_BALM_WORKSPACE_H
#define TAM_BALM_WORKSPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TB_WS_TERMINALS 9
#define TB_WS_MAX_OUTPUTS 8

enum tb_ws_mode {
    TB_WS_TUPLE = 0, /* a workspace covers one terminal per display */
    TB_WS_MIRROR,  /* every display shows the same terminal */
    TB_WS_WEND /* each display chooses its own */
};

/* What is selected now, and what was before, to go back to. */
struct tb_ws_view {
    uint8_t now, before;
};

struct tb_ws_output {
    uint32_t id;
    struct tb_ws_view shown; /* terminals this display shows */
    struct tb_ws_view own;   /* its choice in Wend mode, kept aside */
};

struct tb_workspaces {
    enum tb_ws_mode mode;
    struct tb_ws_view tuple, mirror; /* shared by all displays */
    struct tb_ws_output outputs[TB_WS_MAX_OUTPUTS];
    size_t count;
};

/* Tuple mode, workspace 1, no displays. */
void tb_ws_init(struct tb_workspaces *w);

/* The displays plugged in now, in the order they stand, left to right. A
 * display is known by its id and keeps its choice when the order changes.
 * Returns -1, changing nothing, for too many displays or a repeated id. */
int tb_ws_set_outputs(struct tb_workspaces *w, const uint32_t *ids,
    size_t count);

/* Change the mode, as when restoring a saved one. */
void tb_ws_set_mode(struct tb_workspaces *w, enum tb_ws_mode mode);
/* The next mode. Returns false with fewer than two displays. */
bool tb_ws_cycle(struct tb_workspaces *w);

/* How many workspaces there are to choose from. */
unsigned tb_ws_count(const struct tb_workspaces *w);

/* Choose workspace number on the display at output; in Tuple and Mirror modes
 * every display follows. Returns true when something changed. */
bool tb_ws_select(struct tb_workspaces *w, size_t output, unsigned number);
/* Go back to the previous workspace. Returns true when something changed. */
bool tb_ws_back(struct tb_workspaces *w, size_t output);

/* The workspace number, and the terminal, the display at output shows.
 * 0 when there is no such display. */
unsigned tb_ws_selected(const struct tb_workspaces *w, size_t output);
unsigned tb_ws_terminal(const struct tb_workspaces *w, size_t output);

/* "tuple", "mirror" or "wend", for saving. */
const char *tb_ws_mode_name(enum tb_ws_mode mode);
/* "Tuple", "Mirror" or "Wend", for showing. */
const char *tb_ws_mode_label(enum tb_ws_mode mode);
/* Reads a name, with or without a newline. Returns false if unknown. */
bool tb_ws_mode_parse(const char *name, enum tb_ws_mode *mode);

#endif
