/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for the Go menu model, PATH filtering, go.ini parsing, and
 * selection navigation. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/go.h"

static void make_exec(const char *dir, const char *name) {
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    CHECK(fd >= 0);
    if (fd >= 0) {
        close(fd);
    }
}

static void write_text(const char *path, const char *text) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0);
    if (fd >= 0) {
        size_t len = strlen(text);
        CHECK(write(fd, text, len) == (ssize_t)len);
        close(fd);
    }
}

int main(void) {
    char dir[] = "/tmp/tam-balm-go-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);

    /* 1. Empty PATH: only "Quit to shell" is present. */
    struct tb_go_menu m;
    tb_go_init(&m);
    CHECK(tb_go_load(&m, NULL, "") == 0);
    CHECK(m.count == 1);
    CHECK(m.entries[0].kind == TB_GO_QUIT);
    CHECK(strcmp(m.entries[0].label, "Quit to shell") == 0);

    /* The desktop's power commands, less what this computer cannot do. */
    char power[] = "/tmp/tam-balm-power-XXXXXX";
    CHECK(mkdtemp(power) != NULL);
    make_exec(power, "tam-hide");
    make_exec(power, "tam-system-suspend");
    make_exec(power, "tam-system-reboot");
    CHECK(tb_go_load(&m, NULL, power) == 0 && m.count == 5);
    CHECK(m.entries[0].kind == TB_GO_LOCK);
    CHECK(m.entries[1].kind == TB_GO_RUN && m.entries[2].kind == TB_GO_RUN &&
        strcmp(m.entries[2].argv[1], "hibernate") == 0);
    m.entries[1].when = "true";
    m.entries[2].when = "false";
    tb_go_settle(&m);
    CHECK(m.count == 4 && strcmp(m.entries[1].label, "Suspend") == 0 &&
        m.entries[2].kind == TB_GO_RESTART && m.entries[3].kind == TB_GO_QUIT);
    static const char *const made[] = {"tam-hide", "tam-system-suspend",
        "tam-system-reboot"};
    for (size_t i = 0; i < 3; i++) {
        char path[256];
        snprintf(path, sizeof(path), "%s/%s", power, made[i]);
        CHECK(unlink(path) == 0);
    }
    CHECK(rmdir(power) == 0);

    /* 2. Controlled PATH with some Tamlinux tools: defaults filtered in order. */
    make_exec(dir, "tam-desktop");
    make_exec(dir, "tam-file");
    make_exec(dir, "tam");
    CHECK(tb_go_load(&m, NULL, dir) == 0);
    CHECK(m.count == 4);
    CHECK(m.entries[0].kind == TB_GO_DESKTOP &&
        strcmp(m.entries[0].label, "Desktop") == 0);
    CHECK(m.entries[1].kind == TB_GO_COMMAND &&
        strcmp(m.entries[1].label, "Files") == 0 &&
        strcmp(m.entries[1].argv[0], "tam-file") == 0 &&
        strcmp(m.entries[1].argv[1], "--tui") == 0 &&
        m.entries[1].argv[2] == NULL);
    CHECK(m.entries[2].kind == TB_GO_COMMAND &&
        strcmp(m.entries[2].label, "Guide") == 0 &&
        strcmp(m.entries[2].argv[0], "tam") == 0 &&
        strcmp(m.entries[2].argv[1], "show") == 0 &&
        m.entries[2].argv[2] == NULL);
    CHECK(m.entries[3].kind == TB_GO_QUIT);

    /* The viewer is always asked for text. */
    make_exec(dir, "tam-view");
    CHECK(tb_go_load(&m, NULL, dir) == 0);
    CHECK(m.count == 5 && strcmp(m.entries[2].label, "Viewer") == 0 &&
        strcmp(m.entries[2].argv[0], "tam-view") == 0 &&
        strcmp(m.entries[2].argv[1], "--tui") == 0 &&
        m.entries[2].argv[2] == NULL);
    char viewer[256];
    snprintf(viewer, sizeof(viewer), "%s/tam-view", dir);
    CHECK(unlink(viewer) == 0);
    CHECK(tb_go_load(&m, NULL, dir) == 0 && m.count == 4);

    /* So is the editor. */
    make_exec(dir, "tam-edit");
    CHECK(tb_go_load(&m, NULL, dir) == 0);
    CHECK(m.count == 5 && strcmp(m.entries[2].label, "Editor") == 0 &&
        strcmp(m.entries[2].argv[1], "--tui") == 0);
    snprintf(viewer, sizeof(viewer), "%s/tam-edit", dir);
    CHECK(unlink(viewer) == 0);
    CHECK(tb_go_load(&m, NULL, dir) == 0 && m.count == 4);

    /* So is the hex viewer. */
    make_exec(dir, "tam-dump");
    CHECK(tb_go_load(&m, NULL, dir) == 0);
    CHECK(m.count == 5 && strcmp(m.entries[2].label, "Hex viewer") == 0 &&
        strcmp(m.entries[2].argv[0], "tam-dump") == 0 &&
        strcmp(m.entries[2].argv[1], "--tui") == 0 &&
        m.entries[2].argv[2] == NULL);
    snprintf(viewer, sizeof(viewer), "%s/tam-dump", dir);
    CHECK(unlink(viewer) == 0);
    CHECK(tb_go_load(&m, NULL, dir) == 0 && m.count == 4);

    /* So is the calculator. */
    make_exec(dir, "tam-math");
    CHECK(tb_go_load(&m, NULL, dir) == 0);
    CHECK(m.count == 5 && strcmp(m.entries[2].label, "Calculator") == 0 &&
        strcmp(m.entries[2].argv[0], "tam-math") == 0 &&
        strcmp(m.entries[2].argv[1], "--tui") == 0 &&
        m.entries[2].argv[2] == NULL);
    snprintf(viewer, sizeof(viewer), "%s/tam-math", dir);
    CHECK(unlink(viewer) == 0);
    CHECK(tb_go_load(&m, NULL, dir) == 0 && m.count == 4);

    /* 3. Navigation: open, wrap-around, select, close. */
    tb_go_open(&m, 1);
    CHECK(m.open && m.display == 1 && m.selected == 0);
    tb_go_move(&m, -1);
    CHECK(m.selected == 3);
    tb_go_move(&m, 1);
    CHECK(m.selected == 0);
    tb_go_select(&m, 2);
    CHECK(m.selected == 2);
    tb_go_select(&m, 99);
    CHECK(m.selected == 2);
    tb_go_close(&m);
    CHECK(!m.open);

    /* 4. Custom go.ini with defaults = true, quoted args, and check = none. */
    char cfg[256];
    snprintf(cfg, sizeof(cfg), "%s/go.ini", dir);
    make_exec(dir, "mytool");
    write_text(cfg,
        "[go]\n"
        "defaults = true\n"
        "\n"
        "[custom]\n"
        "label = My Tool\n"
        "command = mytool --flag \"hello world\" 'a b'\n"
        "\n"
        "[missing]\n"
        "label = Missing Tool\n"
        "command = nonexistent-bin\n"
        "\n"
        "[forced]\n"
        "label = Forced\n"
        "command = custom-cmd arg1\n"
        "check = none\n");
    CHECK(tb_go_load(&m, cfg, dir) == 0);
    /* 3 defaults (Desktop, Files, Guide) + My Tool + Forced + Quit = 6 */
    CHECK(m.count == 6);
    CHECK(strcmp(m.entries[3].label, "My Tool") == 0);
    CHECK(strcmp(m.entries[3].argv[0], "mytool") == 0);
    CHECK(strcmp(m.entries[3].argv[1], "--flag") == 0);
    CHECK(strcmp(m.entries[3].argv[2], "hello world") == 0);
    CHECK(strcmp(m.entries[3].argv[3], "a b") == 0);
    CHECK(m.entries[3].argv[4] == NULL);
    CHECK(strcmp(m.entries[4].label, "Forced") == 0);
    CHECK(m.entries[5].kind == TB_GO_QUIT);

    /* 5. defaults = false with explicit desktop and custom quit label. */
    write_text(cfg,
        "[go]\n"
        "defaults = false\n"
        "\n"
        "[desk]\n"
        "label = Graphical Desktop\n"
        "command = tam-desktop\n"
        "\n"
        "[leave]\n"
        "label = Return to Bash\n"
        "command = quit\n");
    CHECK(tb_go_load(&m, cfg, dir) == 0);
    CHECK(m.count == 2);
    CHECK(m.entries[0].kind == TB_GO_DESKTOP &&
        strcmp(m.entries[0].label, "Graphical Desktop") == 0);
    CHECK(m.entries[1].kind == TB_GO_QUIT &&
        strcmp(m.entries[1].label, "Return to Bash") == 0);

    /* 6. Parse error returns -1 but still yields a usable Quit entry. */
    write_text(cfg,
        "[go]\n"
        "defaults = maybe\n"
        "[broken]\n"
        "command = \"unterminated\n");
    CHECK(tb_go_load(&m, cfg, dir) < 0);
    CHECK(m.count >= 1 && m.entries[m.count - 1].kind == TB_GO_QUIT);

    /* 7. Missing config file is not an error. */
    char missing[256];
    snprintf(missing, sizeof(missing), "%s/no-such.ini", dir);
    CHECK(tb_go_load(&m, missing, dir) == 0);
    CHECK(m.count == 4);

    tb_go_free(&m);

    char path[256];
    const char *files[] = {"tam-desktop", "tam-file", "tam", "mytool", "go.ini"};
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, files[i]);
        (void)unlink(path);
    }
    CHECK(rmdir(dir) == 0);
    CHECK_DONE("test_go");
}
