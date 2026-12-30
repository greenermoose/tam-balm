/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/config.h"
#include "tam-balm/idle.h"

static void check_idle(void) {
    static struct tb_card c;
    c.count = 3;
    bool blanked = true;
    tb_idle_new(&c, 1000);
    CHECK(tb_idle_check(&c, 1000, 300, &blanked) == 300 && !blanked);
    /* Each has its own time. */
    CHECK(!tb_idle_use(&c, 1u << 1, 1200));
    CHECK(tb_idle_check(&c, 1299, 300, &blanked) == 1 && !blanked);
    CHECK(tb_idle_check(&c, 1300, 300, &blanked) == 200 && blanked);
    CHECK(c.outputs[0].blank && !c.outputs[1].blank && c.outputs[2].blank);
    CHECK(tb_idle_check(&c, 1500, 300, &blanked) == 0 && blanked);
    CHECK(c.outputs[1].blank);
    CHECK(tb_idle_check(&c, 9999, 300, &blanked) == 0 && !blanked);
    /* Using one wakes only that one. */
    CHECK(tb_idle_use(&c, 1u << 2, 10000));
    CHECK(c.outputs[0].blank && c.outputs[1].blank && !c.outputs[2].blank);
    CHECK(tb_idle_check(&c, 10000, 300, &blanked) == 300);
    /* A new one gets a full time; the others keep theirs. */
    c.outputs[0] = (struct tb_output){0};
    tb_idle_new(&c, 10100);
    CHECK(c.outputs[0].used_at == 10100 && c.outputs[2].used_at == 10000);
    /* Never. */
    CHECK(tb_idle_check(&c, 1u << 30, 0, &blanked) == 0 && !blanked);
    CHECK(!c.outputs[2].blank);
    /* All of them together, for sleeping: the last one used counts. */
    CHECK(tb_idle_left(&c, 10100, 500) == 500);
    CHECK(tb_idle_left(&c, 10599, 500) == 1);
    CHECK(tb_idle_left(&c, 10600, 500) == 0);
    CHECK(tb_idle_left(&c, 10600, 0) == UINT64_MAX);
    c.count = 0;
    CHECK(tb_idle_left(&c, 10600, 500) == UINT64_MAX);
}

static int load(const char *path, const char *text, unsigned *after) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        fputs(text, f);
        fclose(f);
    }
    struct tb_config cfg;
    int rc = tb_config_load(&cfg, path);
    *after = cfg.blank_after;
    return rc;
}

static void check_config(void) {
    char dir[] = "/tmp/tam-balm-config-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_CONFIG_HOME", dir, 1);
    char *path = tb_shared_path("idle.ini");
    CHECK(path != NULL &&
        strcmp(path + strlen(dir), "/tamlinux/idle.ini") == 0);
    free(path);
    char file[64];
    snprintf(file, sizeof(file), "%s/c.ini", dir);
    struct tb_config cfg;
    CHECK(tb_config_load(&cfg, file) == 0 && cfg.blank_after == 300);
    CHECK(tb_config_load(&cfg, NULL) == 0 && cfg.blank_after == 300);
    unsigned after;
    CHECK(load(file, "# mine\n[idle]\nblank_after = 60\n", &after) == 0 &&
        after == 60);
    CHECK(load(file, "[idle]\nblank_after = 0\n", &after) == 0 &&
        after == 0);
    CHECK(load(file, "", &after) == 0 && after == 300);
    static const char *const bad[] = {"5m", "-1", "", "86401", "999999"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char text[64];
        snprintf(text, sizeof(text), "[idle]\nblank_after = %s\n", bad[i]);
        CHECK(load(file, text, &after) == -1 && after == 300);
    }
    CHECK(load(file, "[idle]\nblank_afte = 9\nblank_after = 9\n",
        &after) == -1 && after == 9);
    CHECK(load(file, "[idle]\nsuspend_after = 1800\n", &after) == 0 &&
        tb_config_load(&cfg, file) == 0 && cfg.suspend_after == 1800);
    CHECK(unlink(file) == 0);
    CHECK(mkfifo(file, 0600) == 0);
    CHECK(tb_config_load(&cfg, file) == -1 && cfg.blank_after == 300);
    CHECK(unlink(file) == 0 && rmdir(dir) == 0);
}

int main(void) {
    check_idle();
    check_config();
    /* The example shipped with the program says what the default is. */
    struct tb_config cfg = {0};
    CHECK(tb_config_load(&cfg, "config/idle.ini") == 0 &&
        cfg.blank_after == TB_BLANK_AFTER_DEFAULT &&
        cfg.suspend_after == TB_SUSPEND_AFTER_DEFAULT);
    CHECK(access("config/idle.ini", R_OK) == 0);
    CHECK_DONE("test_idle");
}
