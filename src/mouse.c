/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/mouse.h"

#include <stdio.h>
#include <string.h>

#include <tam_vte_keys.h>

/* The largest column or row the old format can say: one byte, 32 added. */
#define LEGACY_MAX 223

size_t tb_mouse_encode(const struct tam_vte_term *t,
    const struct tb_mouse_event *e, char out[TB_MOUSE_SEQ_MAX]) {
    if (t->mouse_mode == TAM_VTE_MOUSE_NONE || e->col < 0 || e->row < 0) {
        return 0;
    }
    if (e->kind == TB_MOUSE_MOTION && t->mouse_mode != TAM_VTE_MOUSE_ANY &&
        !(t->mouse_mode == TAM_VTE_MOUSE_DRAG &&
            e->button != TB_MOUSE_NO_BUTTON)) {
        return 0;
    }
    int cb = (int)e->button;
    if (e->kind == TB_MOUSE_MOTION) {
        cb += 32;
    }
    cb |= (e->mods & TAM_VTE_MOD_SHIFT) != 0 ? 4 : 0;
    cb |= (e->mods & TAM_VTE_MOD_ALT) != 0 ? 8 : 0;
    cb |= (e->mods & TAM_VTE_MOD_CTRL) != 0 ? 16 : 0;
    bool release = e->kind == TB_MOUSE_RELEASE;
    if (t->mouse_sgr) {
        int n = snprintf(out, TB_MOUSE_SEQ_MAX, "\033[<%d;%d;%d%c", cb,
            e->col + 1, e->row + 1, release ? 'm' : 'M');
        return n > 0 && n < TB_MOUSE_SEQ_MAX ? (size_t)n : 0;
    }
    /* The old format does not say which button went up. */
    if (release) {
        cb = (cb & ~3) | 3;
    }
    int x = e->col < LEGACY_MAX ? e->col + 1 : LEGACY_MAX;
    int y = e->row < LEGACY_MAX ? e->row + 1 : LEGACY_MAX;
    const char packet[6] = {'\033', '[', 'M', (char)(32 + cb),
        (char)(32 + x), (char)(32 + y)};
    memcpy(out, packet, sizeof(packet));
    return sizeof(packet);
}
