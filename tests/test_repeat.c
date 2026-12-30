/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/config.h"
#include "tam-balm/keyboard.h"

static char path[128];

static int load(const char *text, struct tb_repeat *r) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fputs(text, f) >= 0);
        fclose(f);
    }
    return tb_repeat_load(r, path);
}

#define IS(r, d, n) CHECK((r).delay == (d) && (r).rate == (n))

int main(void) {
    char dir[] = "/tmp/tam-balm-repeat-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_CONFIG_HOME", dir, 1);
    char *shared = tb_shared_path("keyboard.ini");
    CHECK(shared != NULL && strncmp(shared, dir, strlen(dir)) == 0 &&
        strcmp(shared + strlen(dir), "/tamlinux/keyboard.ini") == 0);
    free(shared);
    snprintf(path, sizeof(path), "%s/keyboard.ini", dir);

    struct tb_keyboard k;
    tb_keyboard_init(&k, NULL);
    IS(k.repeat, 250, 40);

    struct tb_repeat r;
    CHECK(tb_repeat_load(&r, path) == 0); /* no file */
    IS(r, 250, 40);
    CHECK(tb_repeat_load(&r, NULL) == 0);
    IS(r, 250, 40);

    CHECK(load("# mine\n[repeat]\ndelay = 600\nrate = 25\n", &r) == 0);
    IS(r, 600, 25);
    CHECK(load("[repeat]\ndelay=1\nrate: 200", &r) == 0);
    IS(r, 1, 200);
    CHECK(load("[repeat]\nrate = 30\n", &r) == 0);
    IS(r, 250, 30);
    CHECK(load("[other]\nrate = 9\n", &r) == 0);
    IS(r, 250, 40);

    /* A bad line keeps its default, and the lines after it still count. */
    CHECK(load("[repeat]\ndelay = 0\nrate = 30\n", &r) < 0);
    IS(r, 250, 30);
    CHECK(load("[repeat]\nrate = 201\ndelay = 5000\n", &r) < 0);
    IS(r, 5000, 40);
    CHECK(load("[repeat]\ndelay = 300 # no\nspeed = 2\nnonsense\n", &r) < 0);
    IS(r, 250, 40);

    CHECK(tb_repeat_load(&r, "config/keyboard.ini") == 0);
    IS(r, 250, 40);

    CHECK(unlink(path) == 0);
    CHECK(rmdir(dir) == 0);
    CHECK_DONE("test_repeat");
}
