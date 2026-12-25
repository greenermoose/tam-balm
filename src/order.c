/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/order.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <tam.h>

#define FILE_MAX 4096

void tb_order_parse(struct tb_order *o, const char *text, size_t len) {
    o->count = 0;
    size_t at = 0;
    while (at < len && o->count < TB_ORDER_MAX) {
        const char *end = memchr(text + at, '\n', len - at);
        size_t next = end != NULL ? (size_t)(end - text) + 1 : len;
        size_t a = at, b = next;
        while (a < b && isspace((unsigned char)text[a])) {
            a++;
        }
        while (b > a && isspace((unsigned char)text[b - 1])) {
            b--;
        }
        if (b > a && text[a] != '#' && b - a < TB_ORDER_NAME_MAX) {
            memcpy(o->names[o->count], text + a, b - a);
            o->names[o->count][b - a] = '\0';
            o->count++;
        }
        at = next;
    }
}

int tb_order_load(struct tb_order *o, const char *path) {
    o->count = 0;
    if (path == NULL) {
        return 0;
    }
    size_t len = 0;
    char *text = tam_fs_read(path, FILE_MAX, &len);
    if (text == NULL) {
        return errno == ENOENT ? 0 : -1;
    }
    tb_order_parse(o, text, len);
    free(text);
    return 0;
}
