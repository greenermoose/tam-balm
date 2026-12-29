/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The rules are tam-pane's (src/workspace.c there); see UPSTREAM.md. */
#include "tam-balm/workspace.h"

#include <string.h>

static const char *const mode_names[] = { "tuple", "mirror", "wend" };
static const char *const mode_labels[] = { "Tuple", "Mirror", "Wend" };
#define MODES (sizeof(mode_names) / sizeof(mode_names[0]))

static const struct tb_ws_view first = { 1, 1 };

static bool view_show(struct tb_ws_view *v, unsigned number) {
    if (number == v->now) {
        return false;
    }
    v->before = v->now;
    v->now = (uint8_t)number;
    return true;
}

static bool view_back(struct tb_ws_view *v) {
    uint8_t now = v->now;
    v->now = v->before;
    v->before = now;
    return v->now != now;
}

static bool in_tuple(const struct tb_workspaces *w) {
    return w->count > 1 && w->mode == TB_WS_TUPLE;
}

unsigned tb_ws_count(const struct tb_workspaces *w) {
    return in_tuple(w) ? TB_WS_TERMINALS / (unsigned)w->count : TB_WS_TERMINALS;
}

/* Where a choice made on this display is recorded. */
static struct tb_ws_view *selector(struct tb_workspaces *w, size_t output) {
    if (w->count > 1 && w->mode == TB_WS_TUPLE) {
        return &w->tuple;
    }
    if (w->count > 1 && w->mode == TB_WS_MIRROR) {
        return &w->mirror;
    }
    return &w->outputs[output].shown;
}

static uint8_t tuple_terminal(const struct tb_workspaces *w, size_t output,
    unsigned workspace) {
    return (uint8_t)((workspace - 1) * w->count + output + 1);
}

/* Make every display show what the shared choice says. */
static void apply(struct tb_workspaces *w) {
    for (size_t i = 0; i < w->count; i++) {
        struct tb_ws_view *shown = &w->outputs[i].shown;
        struct tb_ws_view *from = selector(w, i);
        if (in_tuple(w)) {
            shown->now = tuple_terminal(w, i, from->now);
            shown->before = tuple_terminal(w, i, from->before);
        } else {
            *shown = *from;
        }
    }
}

/* More displays make fewer workspaces in Tuple mode. */
static void clamp_tuple(struct tb_workspaces *w) {
    if (!in_tuple(w)) {
        return;
    }
    uint8_t count = (uint8_t)tb_ws_count(w);
    if (w->tuple.now > count) {
        w->tuple.now = count;
    }
    if (w->tuple.before > count) {
        w->tuple.before = count;
    }
}

void tb_ws_init(struct tb_workspaces *w) {
    memset(w, 0, sizeof(*w));
    w->mode = TB_WS_TUPLE;
    w->tuple = first;
    w->mirror = first;
}

int tb_ws_set_outputs(struct tb_workspaces *w, const uint32_t *ids,
    size_t count) {
    if (count > TB_WS_MAX_OUTPUTS) {
        return -1;
    }
    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < i; j++) {
            if (ids[i] == ids[j]) {
                return -1;
            }
        }
    }

    size_t old_count = w->count;
    struct tb_ws_output next[TB_WS_MAX_OUTPUTS];
    for (size_t i = 0; i < count; i++) {
        next[i] = (struct tb_ws_output){ ids[i], first, first };
        for (size_t j = 0; j < old_count; j++) {
            if (w->outputs[j].id == ids[i]) {
                next[i] = w->outputs[j];
            }
        }
        if (w->mode == TB_WS_WEND) {
            if (old_count > 1 && count < 2) {
                next[i].own = next[i].shown;
            }
            if (old_count < 2 && count > 1) {
                next[i].shown = next[i].own;
            }
        }
    }
    memcpy(w->outputs, next, count * sizeof(next[0]));
    w->count = count;

    clamp_tuple(w);
    /* Down to one display, it goes on showing what it showed. */
    if (count > 1) {
        apply(w);
    }
    return 0;
}

void tb_ws_set_mode(struct tb_workspaces *w, enum tb_ws_mode mode) {
    if ((unsigned)mode >= MODES || mode == w->mode) {
        return;
    }
    if (w->count < 2) {
        w->mode = mode;
        return;
    }
    for (size_t i = 0; i < w->count; i++) {
        struct tb_ws_output *o = &w->outputs[i];
        if (w->mode == TB_WS_WEND) {
            o->own = o->shown;
        }
        if (mode == TB_WS_WEND) {
            o->shown = o->own;
        }
    }
    w->mode = mode;
    clamp_tuple(w);
    apply(w);
}

bool tb_ws_cycle(struct tb_workspaces *w) {
    if (w->count < 2) {
        return false;
    }
    tb_ws_set_mode(w, (enum tb_ws_mode)((w->mode + 1) % MODES));
    return true;
}

bool tb_ws_select(struct tb_workspaces *w, size_t output, unsigned number) {
    if (output >= w->count || number < 1 || number > tb_ws_count(w) ||
        !view_show(selector(w, output), number)) {
        return false;
    }
    apply(w);
    return true;
}

bool tb_ws_back(struct tb_workspaces *w, size_t output) {
    if (output >= w->count || !view_back(selector(w, output))) {
        return false;
    }
    apply(w);
    return true;
}

unsigned tb_ws_selected(const struct tb_workspaces *w, size_t output) {
    if (output >= w->count) {
        return 0;
    }
    return in_tuple(w) ? w->tuple.now : w->outputs[output].shown.now;
}

unsigned tb_ws_terminal(const struct tb_workspaces *w, size_t output) {
    return output < w->count ? w->outputs[output].shown.now : 0;
}

const char *tb_ws_mode_name(enum tb_ws_mode mode) {
    return (unsigned)mode < MODES ? mode_names[mode] : mode_names[0];
}

const char *tb_ws_mode_label(enum tb_ws_mode mode) {
    return (unsigned)mode < MODES ? mode_labels[mode] : mode_labels[0];
}

bool tb_ws_mode_parse(const char *name, enum tb_ws_mode *mode) {
    size_t len = strcspn(name, "\n");
    if (name[len] == '\n' && name[len + 1] != '\0') {
        return false;
    }
    for (size_t i = 0; i < MODES; i++) {
        if (len == strlen(mode_names[i]) &&
            memcmp(name, mode_names[i], len) == 0) {
            *mode = (enum tb_ws_mode)i;
            return true;
        }
    }
    return false;
}
