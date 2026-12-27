/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Macros from an action file, by the keys that type them, into a real
 * program that shows every byte it gets. */
#include <linux/input-event-codes.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/app.h"

static struct tb_app app;
static char dir[] = "/tmp/tam-balm-macros-XXXXXX";
static char file[64];
static int changes;

static const struct {
    uint32_t code;
    const char *key, *text;
} letters[] = {
    {KEY_C, "c", "continue"}, {KEY_M, "m", "May I close?"},
    {KEY_SLASH, "slash", "/exit"}, {KEY_Q, "q", "Any questions?"},
    {KEY_X, "x", "exit"}, {KEY_P, "p", "Package 0."},
    {KEY_R, "R", "Release."}, {KEY_S, "s", "Show me"},
    {KEY_A, "a", "/artifact"}, {KEY_L, "l", "/clear"},
    {KEY_BACKSPACE, "BackSpace", "back"}, {KEY_2, "2", "two"},
    {KEY_F5, "F5", "caf\303\251"}, {KEY_Z, "code:52", "by place"},
};

static const char extra[] =
    "action lines\n  context editor\n  chord Meta+Alt+y\n  text <<END\n"
    "one\ntwo\nEND\nend\n"
    "action space\n  context editor\n  chord Meta+Alt+f\n  text <<END\n"
    "to commit \nEND\nend\n"
    "action off\n  context editor\n  chord Meta+Alt+o\n  text no\n"
    "  disabled\nend\n"
    "action elsewhere\n  context desktop\n  chord Meta+Alt+d\n"
    "  command true\nend\n"
    "action form\n  context editor\n  chord Meta+Alt+e\n"
    "  template Dear ${1:you}\nend\n"
    "action command\n  context editor\n  chord Ctrl+e\n"
    "  command true\nend\n"
    "action ours\n  context editor\n  chord Ctrl+Shift+v\n  text never\nend\n";

static void save(const char *text) {
    CHECK(tam_fs_write_atomic(file, text, strlen(text), 0600, false) == 0);
}

static void save_all(void) {
    char text[8192] = "version 1\n";
    size_t n = strlen(text);
    for (size_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++) {
        n += (size_t)snprintf(text + n, sizeof(text) - n,
            "action m%zu\n  context editor\n  chord Meta+Alt+%s\n"
            "  text %s\nend\n", i, letters[i].key, letters[i].text);
    }
    snprintf(text + n, sizeof(text) - n, "%s", extra);
    save(text);
}

static struct tb_console *console(void) {
    return tb_desk_focused(&app.desk);
}

static void feed(const char *text) {
    tam_vte_term_feed(&console()->term, text, strlen(text));
}

/* What the program has been sent since the last call. A mark sent after it
 * says when that is all. */
static const char *heard(void) {
    static char out[4096];
    struct tb_console *c = console();
    struct pollfd p = {.fd = c->pty.master, .events = POLLIN};
    char *end = NULL;
    (void)tam_vte_pty_queue(&c->pty, "|", 1);
    (void)tb_console_flush(c);
    while (end == NULL && poll(&p, 1, 4000) > 0) {
        (void)tb_console_read(c);
        char *dump = tam_vte_term_dump_text(&c->term, NULL);
        snprintf(out, sizeof(out), "%s", dump != NULL ? dump : "");
        free(dump);
        end = strchr(out, '|');
    }
    CHECK(end != NULL);
    if (end != NULL) {
        *end = '\0';
    }
    feed("\033[H\033[2J");
    return out;
}

static void press(uint32_t code) {
    tb_keyboard_key(&app, code, true);
    tb_keyboard_key(&app, code, false);
}

static void macro(uint32_t code) {
    tb_keyboard_key(&app, KEY_LEFTMETA, true);
    tb_keyboard_key(&app, KEY_LEFTALT, true);
    press(code);
    tb_keyboard_key(&app, KEY_LEFTALT, false);
    tb_keyboard_key(&app, KEY_LEFTMETA, false);
}

static bool said(const char *text) {
    return strstr(app.desk.notice, text) != NULL;
}

static void check_text(void) {
    app.gesture.copied = strdup("kept");
    for (size_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++) {
        macro(letters[i].code);
        const char *got = heard();
        /* cat -v shows bytes past ASCII its own way. */
        const char *want = letters[i].code == KEY_F5 ? "cafM-CM-)" :
            letters[i].text;
        CHECK(strcmp(got, want) == 0);
        CHECK(app.desk.notice[0] == '\0');
    }
    CHECK(strcmp(app.gesture.copied, "kept") == 0);

    /* Held down, it types once, and its release is not the program's. */
    tb_keyboard_key(&app, KEY_LEFTMETA, true);
    tb_keyboard_key(&app, KEY_LEFTALT, true);
    tb_keyboard_key(&app, KEY_C, true);
    CHECK(app.keyboard.repeat_timer == 0);
    CHECK((app.keyboard.ours[KEY_C / 8] & (1u << (KEY_C % 8))) != 0);
    tb_keyboard_key(&app, KEY_LEFTALT, false);
    tb_keyboard_key(&app, KEY_LEFTMETA, false);
    tb_keyboard_key(&app, KEY_C, false);
    CHECK(strcmp(heard(), "continue") == 0);

    /* The layout decides which key is q. */
    tam_vte_kbd_set_layout(&app.keyboard.kbd, tam_vte_layout_find("fr"));
    if (tam_vte_layout_find("fr") != NULL) {
        macro(KEY_A);
        CHECK(strcmp(heard(), "Any questions?") == 0);
    }
    tam_vte_kbd_set_layout(&app.keyboard.kbd, NULL);
}

static void check_program_keys(void) {
    /* No macro, disabled, or for the desktop: the program's. */
    macro(KEY_B);
    CHECK(strcmp(heard(), "") != 0);
    macro(KEY_O);
    const char *got = heard();
    CHECK(strcmp(got, "") != 0 && strcmp(got, "no") != 0);
    macro(KEY_D);
    CHECK(strcmp(heard(), "") != 0);
    press(KEY_C);
    CHECK(strcmp(heard(), "c") == 0);
    /* Ctrl+Shift+V is ours, whatever the file says. */
    tb_keyboard_key(&app, KEY_LEFTCTRL, true);
    tb_keyboard_key(&app, KEY_LEFTSHIFT, true);
    press(KEY_V);
    tb_keyboard_key(&app, KEY_LEFTSHIFT, false);
    tb_keyboard_key(&app, KEY_LEFTCTRL, false);
    CHECK(strcmp(heard(), "kept") == 0);
    tb_keyboard_key(&app, KEY_LEFTCTRL, true);
    press(KEY_E);
    tb_keyboard_key(&app, KEY_LEFTCTRL, false);
    CHECK(strcmp(heard(), "^E") == 0);
    macro(KEY_E);
    CHECK(strcmp(heard(), "") == 0 && said("templates"));
    press(KEY_C);
    CHECK(app.desk.notice[0] == '\0' && strcmp(heard(), "c") == 0);
}

static void check_lines(void) {
    macro(KEY_Y);
    CHECK(strcmp(heard(), "") == 0 && said("each of its lines would run"));
    feed("\033[?2004h");
    macro(KEY_Y);
    CHECK(strcmp(heard(), "^[[200~one\ntwo^[[201~") == 0);
    CHECK(app.desk.notice[0] == '\0');
    /* One line needs no brackets, and its last space stays. */
    macro(KEY_F);
    CHECK(strcmp(heard(), "to commit ") == 0);
    feed("\033[?2004l");
}

static void check_password(void) {
    struct termios was, t;
    int fd = console()->pty.master;
    CHECK(tcgetattr(fd, &was) == 0);
    t = was;
    t.c_lflag |= ICANON;
    CHECK(tcsetattr(fd, TCSANOW, &t) == 0);
    macro(KEY_C);
    CHECK(said("password") && console()->pty.out_len == 0);
    CHECK(tcsetattr(fd, TCSANOW, &was) == 0);
    CHECK(strcmp(heard(), "") == 0);
    macro(KEY_C);
    CHECK(strcmp(heard(), "continue") == 0);
}

/* The rules every key follows come before macros. */
static void check_rules(void) {
    tb_desk_ask(&app.desk, true);
    macro(KEY_C);
    CHECK(!app.desk.asking && strcmp(heard(), "") == 0);
    struct tb_output *o = app.seat.card.outputs;
    app.seat.card.count = 1; /* not ours to draw on, so nothing is */
    /* Any key wakes it, and Meta is the first of the three. */
    o[0].blank = true;
    macro(KEY_C);
    CHECK(!o[0].blank && strcmp(heard(), "continue") == 0);
    tb_keyboard_key(&app, KEY_LEFTMETA, true);
    tb_keyboard_key(&app, KEY_LEFTALT, true);
    o[0].blank = true;
    press(KEY_C);
    CHECK(!o[0].blank && strcmp(heard(), "") == 0);
    tb_keyboard_key(&app, KEY_LEFTALT, false);
    tb_keyboard_key(&app, KEY_LEFTMETA, false);
    app.seat.card.count = 0;
}

static void on_changed(void *ctx) {
    tb_keyboard_macros_changed(ctx);
    changes++;
    tam_loop_quit(app.loop, 0);
}

static bool give_up(void *data) {
    (void)data;
    tam_loop_quit(app.loop, 0);
    return false;
}

static void wait_for_change(void) {
    int before = changes;
    int timer = tam_loop_timer(app.loop, 5000, give_up, NULL);
    CHECK(tam_loop_run(app.loop) >= 0);
    tam_loop_timer_cancel(app.loop, timer);
    CHECK(changes > before);
}

static void check_edits(void) {
    CHECK(tb_macros_watch(&app.macros, app.loop, on_changed, &app) == 0);
    save("version 1\naction a\n  context editor\n  chord Meta+Alt+c\n"
        "  text edited\nend\n");
    wait_for_change();
    macro(KEY_C);
    CHECK(strcmp(heard(), "edited") == 0);
    macro(KEY_M);
    CHECK(strstr(heard(), "May") == NULL);

    save("version 1\naction a\n  context editor\n  chord Meta+Alt+c\n"
        "  wrong \033[31m\nend\n");
    wait_for_change();
    CHECK(said("Macros not loaded: actions:5: "));
    CHECK(strchr(app.desk.notice, '\033') == NULL);
    macro(KEY_C);
    CHECK(strcmp(heard(), "edited") == 0);

    save("version 1\n!\n");
    wait_for_change();
    CHECK(said("Macros not loaded"));
    save_all();
    wait_for_change();
    CHECK(app.desk.notice[0] == '\0');
    macro(KEY_C);
    CHECK(strcmp(heard(), "continue") == 0);

    CHECK(unlink(file) == 0);
    wait_for_change();
    CHECK(app.desk.notice[0] == '\0');
    macro(KEY_C);
    CHECK(strcmp(heard(), "continue") != 0);
}

int main(void) {
    char err[256] = "";
    if (tam_vte_font_find(NULL) == NULL) {
        puts("test_macros: skipped, no font installed");
        return 0;
    }
    CHECK(mkdtemp(dir) != NULL);
    snprintf(file, sizeof(file), "%s/actions", dir);
    setenv("TAMLINUX_ACTIONS_FILE", file, 1);
    setenv("XDG_DATA_HOME", dir, 1);
    char *const argv[] = {"/bin/sh", "-c",
        "stty -icanon -echo; printf ready; exec cat -v", NULL};
    tb_app_init(&app, argv);
    tb_keyboard_init(&app.keyboard, NULL);
    app.loop = tam_loop_new();
    CHECK(app.loop != NULL);
    struct tb_desk_display one = {.id = 30, .generation = 1, .cfg = {
        .font_pt = 10, .dpi = 96, .width = 640, .height = 400}};
    CHECK(tb_desk_set_displays(&app.desk, &one, 1, err, sizeof(err)) == 0);
    CHECK(tb_desk_start(&app.desk, 0, err, sizeof(err)) == 0);
    struct pollfd p = {.fd = console()->pty.master, .events = POLLIN};
    while (console()->term.cx < 5 && poll(&p, 1, 4000) > 0) {
        (void)tb_console_read(console());
    }
    CHECK(strcmp(heard(), "ready") == 0);

    /* No file is no mistake. */
    CHECK(tb_macros_load(&app.macros) == 0);
    macro(KEY_C);
    CHECK(strcmp(heard(), "continue") != 0);
    save_all();
    CHECK(tb_macros_load(&app.macros) == 0);
    if (app.macros.error[0] != '\0') {
        fprintf(stderr, "%s\n", app.macros.error);
    }

    check_text();
    check_program_keys();
    check_lines();
    check_password();
    check_rules();
    check_edits();

    tb_keyboard_stop_repeat(&app);
    tb_app_free(&app);
    tb_seat_close(&app); /* nothing was taken */
    tam_loop_free(app.loop);
    CHECK(rmdir(dir) == 0);
    CHECK_DONE("test_macros");
}
