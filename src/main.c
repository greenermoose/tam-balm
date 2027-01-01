/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tam-balm: a text console that owns the display after login. */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <tam.h>

#include "tam-balm/app.h"
#include "tam-balm/clock.h"
#include "tam-balm/config.h"
#include "tam-balm/handoff.h"
#include "tam-balm/login.h"
#include "tam-balm/mode.h"

#if TAM_VERSION_MAJOR == 0 && TAM_VERSION_MINOR < 37
#error "tam-balm needs libtam 0.37.0 or later"
#endif

struct options {
    const char *display;
    const char *font;
    const char *layout;
    double size;
    char *const *argv;
    bool login;
    bool lock;
};

static void on_signal(int signo, void *data) {
    struct tb_app *a = data;
    if (tb_handoff_has_screen(&a->handoff) &&
        (signo == SIGINT || signo == SIGQUIT)) {
        return;
    }
    if (tb_handoff_running(&a->handoff)) {
        tb_handoff_stop(&a->handoff, 128 + signo);
        return;
    }
    tb_app_end(a, 128 + signo);
}

static void handoff_give(void *ctx) {
    struct tb_app *a = ctx;
    tb_app_clock_stop(a);
    tb_gesture_leave(a);
    tb_desk_ask(&a->desk, TB_ASK_NOTHING);
    tb_desk_notice(&a->desk, "");
    tb_keyboard_leave(a);
    tb_sleep_stop(a); /* the desktop covers itself */
    tb_seat_close(a);
}

static const char *handoff_refuse(void *ctx) {
    return tb_cover_asks(ctx) ? "error tam-balm is locked\n" : NULL;
}

static void handoff_lock(void *ctx, int fd) {
    tb_cover_answer(ctx, fd);
}

static bool handoff_take(void *ctx) {
    if (!tb_seat_reopen(ctx, false)) {
        return false;
    }
    tb_sleep_start(ctx);
    return true;
}

static void handoff_cover(void *ctx) {
    tb_cover_start(ctx);
}

static void handoff_ended(void *ctx, int status) {
    tb_app_end(ctx, status);
}

static void handoff_notice(void *ctx, const char *text) {
    struct tb_app *a = ctx;
    tb_desk_notice(&a->desk, text);
    tb_app_request_draw(a);
}

/* Full path of a command in $PATH, or NULL. The caller frees it. */
static char *find_command(const char *name) {
    const char *path = getenv("PATH");
    while (path != NULL && *path != '\0') {
        size_t len = strcspn(path, ":");
        char full[4096];
        int n = snprintf(full, sizeof(full), "%.*s/%s", (int)len, path, name);
        struct stat st;
        if (path[0] == '/' && n > 0 && (size_t)n < sizeof(full) &&
            access(full, X_OK) == 0 && stat(full, &st) == 0 &&
            S_ISREG(st.st_mode)) {
            return strdup(full);
        }
        path += len;
        path += *path == ':';
    }
    return NULL;
}

/* Take the displays and start a terminal on each. */
static int start(struct tb_app *a, const sigset_t *before, char *err,
    size_t errlen) {
    if (tb_seat_open(a, err, errlen) < 0) {
        return -1;
    }
    char herr[256];
    char *sock = tb_handoff_socket_path(herr, sizeof(herr));
    if (sock != NULL) {
        static const struct tb_handoff_ops ops = {
            .give = handoff_give,
            .take = handoff_take,
            .cover = handoff_cover,
            .refuse = handoff_refuse,
            .lock = handoff_lock,
            .ended = handoff_ended,
            .notice = handoff_notice,
        };
        if (tb_handoff_open(&a->handoff, a->loop, sock, before, &ops, a,
                herr, sizeof(herr)) == 0) {
            a->desk.socket_path = a->handoff.path;
        } else {
            fprintf(stderr, "tam-balm: handoff disabled: %s\n", herr);
        }
        free(sock);
    } else {
        fprintf(stderr, "tam-balm: handoff disabled: %s\n", herr);
    }
    /* The keyboard starts on the display with the most pixels. */
    size_t focus = 0, most = 0;
    for (size_t i = 0; i < a->desk.count; i++) {
        size_t pixels = (size_t)a->desk.view[i].width *
            (size_t)a->desk.view[i].height;
        if (pixels > most) {
            focus = i;
            most = pixels;
        }
    }
    if (tb_desk_start(&a->desk, focus, err, errlen) < 0) {
        return -1;
    }
    if (a->unwatched) {
        snprintf(err, errlen, "cannot start the event loop");
        return -1;
    }
    (void)tb_macros_load(&a->macros);
    (void)tb_macros_watch(&a->macros, a->loop, tb_keyboard_macros_changed, a);
    tb_keyboard_macros_changed(a);
    tb_app_clock_start(a);
    tb_seat_show(a);
    tb_sleep_start(a);
    return 0;
}

static void stop(struct tb_app *a) {
    tb_keyboard_stop_repeat(a);
    tb_app_free(a);
    tb_seat_close(a);
    /* Close the desktop link only after releasing the seat so a desktop
     * running behind us can take the session without racing. */
    tb_handoff_close(&a->handoff);
}

static void usage(FILE *out) {
    fputs("Usage: tam-balm [options] [-e PROGRAM [ARG]...]\n"
        "\n"
        "Take over the displays and show full-screen terminals running\n"
        "tam-clam. Start it from a text console after logging in.\n"
        "\n"
        "  -d, --display NAME  use only this display, such as DP-1\n"
        "                      (default: every connected display)\n"
        "  -f, --font FILE     TrueType font\n"
        "  -s, --size POINTS   text size (default 10)\n"
        "  -l, --layout NAME   keyboard layout (default us)\n"
        "      --login         start tam-clam with automatic hang recovery\n"
        "  -e PROGRAM [ARG]... run this instead of tam-clam\n"
        "      --lock          cover the displays of the tam-balm this runs in,\n"
        "                      and return once they are\n"
        "  -V, --version       print the version\n"
        "  -h, --help          show this help\n"
        "\n"
        "Keys: Meta+1 to 9 show a workspace; Meta+Tab goes back.\n"
        "      Meta+Left, Meta+Right, Meta+comma and Meta+period move the\n"
        "      keyboard between displays.\n"
        "      Meta+Shift+M changes mode: tuple, mirror, wend.\n"
        "      Meta+Space (or clicking Go at the far left of the status line)\n"
        "      opens the Go menu to run commands, start tam-desktop, or quit.\n"
        "      Meta+G opens the offline Guide.\n"
        "      Meta+Grave switches to the graphical desktop and back.\n"
        "      Meta+Ctrl+L locks: your login password unlocks.\n"
        "      Meta+Q closes a terminal. Meta+Shift+Q asks, then quits and\n"
        "      returns to the login shell, as closing the last one does.\n"
        "      PgUp, PgDn and the mouse wheel scroll back at a shell prompt.\n"
        "      The keyboard goes with the pointer to another display, and a left\n"
        "      click brings it to the display clicked.\n"
        "      Drag to copy text; double click copies a word, triple click a\n"
        "      line. Right click or Ctrl+Shift+V pastes. In a program that\n"
        "      uses the whole screen or the mouse, hold Shift to mark.\n"
        "      A program that asks for the mouse gets the buttons, movement\n"
        "      and wheel. A click on the mode in the status line changes it.\n"
        "      Your text macros, such as Meta+Alt+C, type their text. They\n"
        "      are the ones tam-pane uses, in ~/.config/tamlinux/actions.\n"
        "      PrtSc saves what the focused display shows as a PNG.\n"
        "      Ctrl+Alt+F1 to F12 switch to another VT.\n"
        "\n"
        "List display names, left to right, one per line, in\n"
        "~/.config/tam-balm/displays.\n"
        "A display blanks after five idle minutes, and the computer does not\n"
        "suspend by itself; set blank_after and suspend_after under [idle] in\n"
        "~/.config/tamlinux/idle.ini, which the desktop reads too.\n"
        "Key repeat is [repeat] in ~/.config/tamlinux/keyboard.ini.\n", out);
}

static const char *option_value(int argc, char **argv, int *i) {
    if (*i + 1 >= argc) {
        fprintf(stderr, "tam-balm: %s needs a value\n", argv[*i]);
        exit(2);
    }
    return argv[++*i];
}

static bool is(const char *arg, const char *brief, const char *full) {
    return strcmp(arg, brief) == 0 || strcmp(arg, full) == 0;
}

static void parse_options(int argc, char **argv, struct options *opt) {
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (is(arg, "-h", "--help")) {
            usage(stdout);
            exit(0);
        } else if (is(arg, "-V", "--version")) {
            puts("tam-balm " TB_VERSION);
            exit(0);
        } else if (is(arg, "-d", "--display")) {
            opt->display = option_value(argc, argv, &i);
        } else if (is(arg, "-f", "--font")) {
            opt->font = option_value(argc, argv, &i);
        } else if (is(arg, "-l", "--layout")) {
            opt->layout = option_value(argc, argv, &i);
            if (tam_vte_layout_find(opt->layout) == NULL) {
                fprintf(stderr, "tam-balm: no keyboard layout is called %s; "
                    "there are:", opt->layout);
                for (size_t k = 0; k < tam_vte_layout_count(); k++) {
                    fprintf(stderr, " %s", tam_vte_layout_at(k)->name);
                }
                fputc('\n', stderr);
                exit(2);
            }
        } else if (is(arg, "-s", "--size")) {
            char *end;
            const char *text = option_value(argc, argv, &i);
            opt->size = strtod(text, &end);
            if (end == text || *end != '\0' ||
                !(opt->size >= 4 && opt->size <= 72)) {
                fprintf(stderr, "tam-balm: the size must be from 4 to 72\n");
                exit(2);
            }
        } else if (strcmp(arg, "--lock") == 0) {
            opt->lock = true;
        } else if (strcmp(arg, "--login") == 0) {
            opt->login = true;
        } else if (strcmp(arg, "-e") == 0) {
            (void)option_value(argc, argv, &i);
            opt->argv = &argv[i];
            return;
        } else {
            fprintf(stderr, "tam-balm: unknown option %s (try --help)\n", arg);
            exit(2);
        }
    }
}

/* Taking over the display only makes sense from the VT that is on it. */
static bool on_text_console(void) {
    const char *tty = ttyname(STDIN_FILENO);
    return tty != NULL && strncmp(tty, "/dev/tty", 8) == 0 &&
        tty[8] != '\0' && tty[8 + strspn(tty + 8, "0123456789")] == '\0';
}

/* The desktop's sleep and power commands go by this where there is no systemd.
 * They only need to know that; which of the two it is, as the desktop finds
 * it. */
static void name_init(void) {
    if (access("/run/systemd/system", F_OK) == 0) {
        unsetenv("TAM_SESSION_INIT");
    } else {
        bool openrc = access("/sbin/openrc", X_OK) == 0 ||
            access("/usr/bin/openrc", X_OK) == 0;
        setenv("TAM_SESSION_INIT", openrc ? "openrc" : "runit", 1);
    }
}

static int run_console(int heartbeat, void *data) {
    name_init();
    struct options opt = *(struct options *)data;
    char *shell[2] = {NULL, NULL};
    if (opt.argv == NULL && (shell[0] = find_command("tam-clam")) != NULL) {
        opt.argv = shell;
        /* So programs that start a shell start this one. */
        setenv("SHELL", shell[0], 1);
    }
    if (opt.login && shell[0] == NULL) {
        fputs("tam-balm: tam-clam is unavailable. Staying at your login shell.\n", stderr);
        return 1;
    }

    static struct tb_app app;
    tb_app_init(&app, opt.argv);
    app.program = opt.argv != NULL && opt.argv != shell;
    tb_keyboard_init(&app.keyboard, opt.layout);
    app.seat.only = opt.display;
    app.seat.font = opt.font;
    app.seat.size = opt.size;
    struct tb_config config;
    char *config_path = tb_shared_path("idle.ini");
    if (tb_config_load(&config, config_path) < 0) {
        fprintf(stderr, "tam-balm: %s is not all understood\n", config_path);
    }
    free(config_path);
    char *repeat_path = tb_shared_path("keyboard.ini");
    if (tb_repeat_load(&app.keyboard.repeat, repeat_path) < 0) {
        fprintf(stderr, "tam-balm: %s is not all understood\n", repeat_path);
    }
    free(repeat_path);
    app.seat.blank_after = (uint64_t)config.blank_after * 1000;
    app.seat.suspend_after = (uint64_t)config.suspend_after * 1000;
    char *mode_path = tb_path(TAM_XDG_STATE, "mode");
    tb_ws_set_mode(&app.desk.ws, tb_mode_load(mode_path));
    free(mode_path);
    char *clock_path = tb_path(TAM_XDG_STATE, "clock-format");
    tb_desk_set_clock_format(&app.desk, tb_clock_load(clock_path));
    free(clock_path);
    char *go_path = tb_path(TAM_XDG_CONFIG, "go.ini");
    if (tb_go_load(&app.go, go_path, NULL) < 0) {
        fprintf(stderr, "tam-balm: %s is not all understood\n", go_path);
    }
    free(go_path);
    char err[512] = "out of memory";
    /* Blocked here, delivered through the loop, so we always clean up. */
    static const int signals[] = {SIGTERM, SIGINT, SIGHUP, SIGQUIT};
    sigset_t set;
    sigemptyset(&set);
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
        sigaddset(&set, signals[i]);
    }
    sigset_t before;
    sigprocmask(SIG_BLOCK, &set, &before);
    signal(SIGPIPE, SIG_IGN);

    app.loop = tam_loop_new();
    bool ok = app.loop != NULL;
    if (ok && heartbeat >= 0 && tb_login_watch(app.loop, &heartbeat) < 0) {
        snprintf(err, sizeof(err), "cannot monitor the event loop: %s", strerror(errno));
        ok = false;
    }
    for (size_t i = 0; ok && i < sizeof(signals) / sizeof(signals[0]); i++) {
        ok = tam_loop_add_signal(app.loop, signals[i], on_signal, &app) == 0;
    }
    if (ok && start(&app, &before, err, sizeof(err)) == 0) {
        if (tam_loop_run(app.loop) < 0) {
            snprintf(err, sizeof(err), "event loop: %s", strerror(errno));
            ok = false;
        }
    } else {
        ok = false;
    }
    if (app.loop != NULL) {
        stop(&app);
        tam_loop_free(app.loop);
    }
    sigprocmask(SIG_SETMASK, &before, NULL);
    if (!ok) {
        fprintf(stderr, "tam-balm: %s\n", err);
        free(shell[0]);
        return 1;
    }
    if (app.exit_status == 126 || app.exit_status == 127) {
        /* Its own message went to the screen we have just given back. */
        fprintf(stderr, "tam-balm: %s could not be started\n",
            opt.argv != NULL ? opt.argv[0] : "the shell");
    }
    free(shell[0]);
    return app.exit_status;
}

int main(int argc, char **argv) {
    struct options opt = {.size = 10};
    parse_options(argc, argv, &opt);
    if (opt.login && opt.argv != NULL) {
        fputs("tam-balm: --login starts tam-clam and cannot be used with -e\n", stderr);
        return 2;
    }
    if (opt.lock) {
        char err[512];
        if (tb_handoff_ask(getenv("TAM_BALM_SOCKET"), "lock", err,
                sizeof(err)) < 0) {
            fprintf(stderr, "tam-balm: %s\n", err);
            return 1;
        }
        return 0;
    }
    if (!on_text_console()) {
        fputs("tam-balm: start this from a text console (Ctrl+Alt+F3, then "
            "log in), not from a terminal window\n", stderr);
        return 1;
    }
    return opt.login ? tb_login_run(run_console, &opt) : run_console(-1, &opt);
}
