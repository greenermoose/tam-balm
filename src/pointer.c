/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/pointer.h"

static double clamp(double v, int size) {
    double last = size - 1;
    return v > last ? last : v > 0 ? v : 0;
}

static int find(const struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count) {
    for (size_t i = 0; p->placed && i < count; i++) {
        if (areas[i].id == p->id) {
            return (int)i;
        }
    }
    return -1;
}

/* Put it x from the left edge of the row and up from the bottom edge. */
static int put(struct tb_pointer *p, const struct tb_pointer_area *areas,
    size_t count, double x, double up) {
    int total = 0;
    for (size_t i = 0; i < count; i++) {
        total += areas[i].width;
    }
    x = clamp(x, total);
    size_t i = 0;
    while (i + 1 < count && x >= areas[i].width) {
        x -= areas[i].width;
        i++;
    }
    p->id = areas[i].id;
    p->x = x;
    p->y = clamp(areas[i].height - up, areas[i].height);
    p->placed = true;
    return (int)i;
}

int tb_pointer_place(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, size_t fallback) {
    if (count == 0) {
        return -1;
    }
    int i = find(p, areas, count);
    if (i < 0) {
        i = fallback < count ? (int)fallback : 0;
        p->id = areas[i].id;
        p->x = areas[i].width / 2;
        p->y = areas[i].height / 2;
        p->placed = true;
    }
    /* The display may have changed its size under it. */
    p->x = clamp(p->x, areas[i].width);
    p->y = clamp(p->y, areas[i].height);
    return i;
}

int tb_pointer_move(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, size_t fallback,
    double dx, double dy) {
    int i = tb_pointer_place(p, areas, count, fallback);
    if (i < 0) {
        return -1;
    }
    double x = p->x + dx;
    for (int k = 0; k < i; k++) {
        x += areas[k].width;
    }
    p->shown = true;
    return put(p, areas, count, x, areas[i].height - p->y - dy);
}

int tb_pointer_jump(struct tb_pointer *p,
    const struct tb_pointer_area *areas, size_t count, double fx, double fy) {
    if (count == 0) {
        return -1;
    }
    int total = 0, tallest = 0;
    for (size_t i = 0; i < count; i++) {
        total += areas[i].width;
        tallest = areas[i].height > tallest ? areas[i].height : tallest;
    }
    p->shown = true;
    return put(p, areas, count, fx * total, (1 - fy) * tallest);
}

int tb_clicks_count(struct tb_clicks *k, uint32_t time, uint32_t id, int col,
    int row) {
    bool again = k->count > 0 && time - k->time <= TB_CLICK_MS &&
        id == k->id && col == k->col && row == k->row;
    k->count = again ? k->count % 3 + 1 : 1;
    k->time = time;
    k->id = id;
    k->col = col;
    k->row = row;
    return k->count;
}
