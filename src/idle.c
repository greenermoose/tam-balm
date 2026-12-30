/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/idle.h"

bool tb_idle_use(struct tb_card *c, unsigned mask, uint64_t now) {
    bool woke = false;
    for (size_t i = 0; i < c->count; i++) {
        if ((mask & (1u << i)) != 0) {
            woke |= c->outputs[i].blank;
            c->outputs[i].blank = false;
            c->outputs[i].used_at = now;
        }
    }
    return woke;
}

void tb_idle_new(struct tb_card *c, uint64_t now) {
    for (size_t i = 0; i < c->count; i++) {
        if (c->outputs[i].used_at == 0) {
            c->outputs[i].used_at = now;
        }
    }
}

uint64_t tb_idle_left(const struct tb_card *c, uint64_t now, uint64_t after) {
    uint64_t last = 0;
    for (size_t i = 0; i < c->count; i++) {
        last = c->outputs[i].used_at > last ? c->outputs[i].used_at : last;
    }
    if (after == 0 || last == 0) {
        return UINT64_MAX;
    }
    return now >= last + after ? 0 : last + after - now;
}

uint64_t tb_idle_check(struct tb_card *c, uint64_t now, uint64_t after,
    bool *blanked) {
    uint64_t next = 0;
    *blanked = false;
    for (size_t i = 0; after != 0 && i < c->count; i++) {
        struct tb_output *o = &c->outputs[i];
        if (o->blank) {
            continue;
        }
        uint64_t idle = now > o->used_at ? now - o->used_at : 0;
        if (idle >= after) {
            o->blank = true;
            *blanked = true;
        } else if (next == 0 || after - idle < next) {
            next = after - idle;
        }
    }
    return next;
}
