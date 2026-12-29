/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/config.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define FILE_MAX 4096

char *tb_path(tam_xdg_kind_t kind, const char *leaf) {
    char *base = tam_xdg_base(kind);
    char *dir = base != NULL ? tam_path_join(base, "tam-balm") : NULL;
    char *path = dir != NULL ? tam_path_join(dir, leaf) : NULL;
    free(dir);
    free(base);
    return path;
}

static int on_pair(void *user, const char *section, const char *name,
    const char *value) {
    struct tb_config *cfg = user;
    if (strcmp(section, "display") != 0 || strcmp(name, "blank_after") != 0) {
        return 1;
    }
    size_t digits = strspn(value, "0123456789");
    if (digits == 0 || digits > 5 || value[digits] != '\0') {
        return 1;
    }
    unsigned long seconds = strtoul(value, NULL, 10);
    if (seconds > TB_BLANK_AFTER_MAX) {
        return 1;
    }
    cfg->blank_after = (unsigned)seconds;
    return 0;
}

int tb_config_load(struct tb_config *cfg, const char *path) {
    cfg->blank_after = TB_BLANK_AFTER_DEFAULT;
    if (path == NULL) {
        return 0;
    }
    size_t len = 0;
    char *text = tam_fs_read(path, FILE_MAX, &len);
    if (text == NULL) {
        return errno == ENOENT ? 0 : -1;
    }
    int result = tam_ini_parse_string(text, on_pair, cfg) == 0 &&
        strlen(text) == len ? 0 : -1;
    free(text);
    return result;
}

char *tb_repeat_path(void) {
    char *base = tam_xdg_base(TAM_XDG_CONFIG);
    char *path = base != NULL ?
        tam_path_join(base, "tamlinux/keyboard.ini") : NULL;
    free(base);
    return path;
}

struct repeat_read {
    struct tb_repeat *repeat;
    bool bad;
};

/* A whole number from 1 to max. */
static bool in_range(const char *value, unsigned max, unsigned *out) {
    size_t digits = strspn(value, "0123456789");
    if (digits == 0 || digits > 5 || value[digits] != '\0') {
        return false;
    }
    unsigned long n = strtoul(value, NULL, 10);
    if (n < 1 || n > max) {
        return false;
    }
    *out = (unsigned)n;
    return true;
}

/* A bad line does not stop the reading: the others still count. */
static int on_repeat_pair(void *user, const char *section, const char *name,
    const char *value) {
    struct repeat_read *r = user;
    if (strcmp(section, "repeat") != 0) {
        return 0;
    }
    bool good = false;
    if (strcmp(name, "delay") == 0) {
        good = in_range(value, TB_REPEAT_DELAY_MAX, &r->repeat->delay);
    } else if (strcmp(name, "rate") == 0) {
        good = in_range(value, TB_REPEAT_RATE_MAX, &r->repeat->rate);
    }
    r->bad = r->bad || !good;
    return 0;
}

int tb_repeat_load(struct tb_repeat *repeat, const char *path) {
    repeat->delay = TB_REPEAT_DELAY_DEFAULT;
    repeat->rate = TB_REPEAT_RATE_DEFAULT;
    if (path == NULL) {
        return 0;
    }
    size_t len = 0;
    char *text = tam_fs_read(path, FILE_MAX, &len);
    if (text == NULL) {
        return errno == ENOENT ? 0 : -1;
    }
    struct repeat_read r = { .repeat = repeat };
    int result = strlen(text) == len &&
        tam_ini_parse_string(text, on_repeat_pair, &r) == 0 && !r.bad ? 0 : -1;
    free(text);
    return result;
}
