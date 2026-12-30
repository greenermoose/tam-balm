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

char *tb_shared_path(const char *leaf) {
    char *base = tam_xdg_base(TAM_XDG_CONFIG);
    char *dir = base != NULL ? tam_path_join(base, "tamlinux") : NULL;
    char *path = dir != NULL ? tam_path_join(dir, leaf) : NULL;
    free(dir);
    free(base);
    return path;
}

/* A whole number from min to max. */
static bool in_range(const char *value, unsigned min, unsigned max,
    unsigned *out) {
    size_t digits = strspn(value, "0123456789");
    if (digits == 0 || digits > 5 || value[digits] != '\0') {
        return false;
    }
    unsigned long n = strtoul(value, NULL, 10);
    if (n < min || n > max) {
        return false;
    }
    *out = (unsigned)n;
    return true;
}

struct idle_read {
    struct tb_config *cfg;
    bool bad;
};

struct repeat_read {
    struct tb_repeat *repeat;
    bool bad;
};

/* A bad line does not stop the reading: the others still count. */
static int on_idle_pair(void *user, const char *section, const char *name,
    const char *value) {
    struct idle_read *r = user;
    if (strcmp(section, "idle") != 0) {
        return 0;
    }
    bool good = false;
    if (strcmp(name, "blank_after") == 0) {
        good = in_range(value, 0, TB_IDLE_AFTER_MAX, &r->cfg->blank_after);
    } else if (strcmp(name, "suspend_after") == 0) {
        good = in_range(value, 0, TB_IDLE_AFTER_MAX, &r->cfg->suspend_after);
    }
    r->bad = r->bad || !good;
    return 0;
}

static int on_repeat_pair(void *user, const char *section, const char *name,
    const char *value) {
    struct repeat_read *r = user;
    if (strcmp(section, "repeat") != 0) {
        return 0;
    }
    bool good = false;
    if (strcmp(name, "delay") == 0) {
        good = in_range(value, 1, TB_REPEAT_DELAY_MAX, &r->repeat->delay);
    } else if (strcmp(name, "rate") == 0) {
        good = in_range(value, 1, TB_REPEAT_RATE_MAX, &r->repeat->rate);
    }
    r->bad = r->bad || !good;
    return 0;
}

/* Read the file at path through on_pair, which gets user and sets bad. */
static int load_ini(const char *path, tam_ini_handler_t on_pair, void *user,
    const bool *bad) {
    size_t len = 0;
    char *text = path != NULL ? tam_fs_read(path, FILE_MAX, &len) : NULL;
    if (text == NULL) {
        return path == NULL || errno == ENOENT ? 0 : -1;
    }
    int result = strlen(text) == len &&
        tam_ini_parse_string(text, on_pair, user) == 0 && !*bad ? 0 : -1;
    free(text);
    return result;
}

int tb_config_load(struct tb_config *cfg, const char *path) {
    cfg->blank_after = TB_BLANK_AFTER_DEFAULT;
    cfg->suspend_after = TB_SUSPEND_AFTER_DEFAULT;
    struct idle_read r = {.cfg = cfg};
    return load_ini(path, on_idle_pair, &r, &r.bad);
}

int tb_repeat_load(struct tb_repeat *repeat, const char *path) {
    repeat->delay = TB_REPEAT_DELAY_DEFAULT;
    repeat->rate = TB_REPEAT_RATE_DEFAULT;
    struct repeat_read r = {.repeat = repeat};
    return load_ini(path, on_repeat_pair, &r, &r.bad);
}
