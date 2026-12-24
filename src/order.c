/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/order.h"

#include <ctype.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

void tb_order_load(struct tb_order *o, const char *path) {
    char text[FILE_MAX];
    size_t len = 0;
    o->count = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return;
    }
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
        st.st_size <= FILE_MAX) {
        ssize_t n;
        while (len < sizeof(text) &&
               (n = read(fd, text + len, sizeof(text) - len)) > 0) {
            len += (size_t)n;
        }
        tb_order_parse(o, text, len);
    }
    close(fd);
}
