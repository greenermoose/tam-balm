/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/mode.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tam.h>

enum tb_ws_mode tb_mode_load(const char *path) {
    enum tb_ws_mode mode = TB_WS_TUPLE;
    size_t len = 0;
    char *text = path != NULL ? tam_fs_read(path, 16, &len) : NULL;
    if (text != NULL && strlen(text) == len) {
        (void)tb_ws_mode_parse(text, &mode);
    }
    free(text);
    return mode;
}

int tb_mode_save(const char *path, enum tb_ws_mode mode) {
    if (path == NULL) {
        errno = ENOENT;
        return -1;
    }
    char *dir = strdup(path);
    char *slash = dir != NULL ? strrchr(dir, '/') : NULL;
    if (slash == NULL) {
        free(dir);
        errno = EINVAL;
        return -1;
    }
    *slash = '\0';
    bool made = tam_fs_mkdir_p(dir, 0700);
    free(dir);
    if (!made) {
        return -1;
    }
    char text[16];
    int n = snprintf(text, sizeof(text), "%s\n", tb_ws_mode_name(mode));
    return tam_fs_write_atomic(path, text, (size_t)n, TAM_FS_REPLACE_LINK,
        0600) < 0 ? -1 : 0;
}
