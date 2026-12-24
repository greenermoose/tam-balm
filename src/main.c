/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tam-balm: a text console that owns the display after login. */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <tam.h>
#include <tam_session.h>

#include "tam-balm/card.h"
#include "tam-balm/console.h"
#include "tam-balm/input.h"
#include "tam-balm/keys.h"
#include "tam-balm/session.h"

#if TAM_VERSION_MAJOR == 0 && TAM_VERSION_MINOR < 37
#error "tam-balm needs libtam 0.37.0 or later"
#endif

#define REPEAT_DELAY_MS 600 /* as in tam-pane */
#define REPEAT_EVERY_MS 40
/* A program that asks us to hold the picture and then dies must not freeze
 * the screen: terminals agree on giving up after a moment. */
#define SYNC_LIMIT_MS 200

struct options {
    const char *display;
    const char *font;
    const char *layout;
    double size;
    char *const *argv;
};

struct app {
    tam_loop_t *loop;
    struct tb_session session;
    struct tb_card card;
    int card_fd;
    uint32_t card_major, card_minor;
    struct tb_input input;
    struct tb_console console;
    bool have_session, have_card, have_input;
    bool waiting_for_card;
    int repeat_timer;
    uint32_t repeat_code;
    int sync_timer;
    unsigned char ours[TAM_VTE_KEY_COUNT / 8]; /* held keys we kept */
    int exit_status;
};

static void request_draw(struct app *a);

static void on_program(int fd, unsigned mask, void *data);

/* Send what is queued; ask to be woken if the program is not reading. */
static void flush_console(struct app *a) {
    if (a->console.closed) {
        return;
    }
    int more = tb_console_flush(&a->console);
    (void)tam_loop_watch(a->loop, a->console.pty.master,
        TAM_FD_READ | (more > 0 ? TAM_FD_WRITE : 0u), on_program, a);
}

static bool on_sync_limit(void *data) {
    struct app *a = data;
    a->sync_timer = 0;
    a->console.term.sync_output = false;
    request_draw(a);
    return false;
}

static void draw(void *data) {
    struct app *a = data;
    if (a->console.term.sync_output) {
        if (a->sync_timer <= 0) {
            a->sync_timer = tam_loop_timer(a->loop, SYNC_LIMIT_MS,
                on_sync_limit, a);
        }
        return;
    }
    if (a->sync_timer > 0) {
        tam_loop_timer_cancel(a->loop, a->sync_timer);
        a->sync_timer = 0;
    }
    struct tb_output *o = &a->card.outputs[0];
    int index = tb_card_draw_index(&a->card, o);
    /* Busy or away: the flip event or the return to this VT draws again. */
    if (index < 0 || !tb_console_stale(&a->console, index)) {
        return;
    }
    tb_console_draw(&a->console, index, o->buf[index].map,
        o->buf[index].pitch);
    if (tb_card_present(&a->card, o) < 0) {
        fprintf(stderr, "tam-balm: cannot show a frame: %s\n",
            strerror(errno));
        /* That buffer never reached the screen, so its content is not lost,
         * but nothing would bring it there. Ask again with the next one. */
        a->console.stale_all[index] = true;
    }
}

static void request_draw(struct app *a) {
    (void)tam_loop_defer(a->loop, draw, a);
}

static void on_program(int fd, unsigned mask, void *data) {
    struct app *a = data;
    (void)fd;
    if ((mask & (TAM_FD_READ | TAM_FD_ERROR)) != 0 &&
        tb_console_read(&a->console)) {
        request_draw(a);
    }
    if (a->console.closed) {
        /* The exit status arrives separately; stop polling a dead end. */
        tam_loop_unwatch(a->loop, a->console.pty.master);
        return;
    }
    flush_console(a);
}

static void on_program_exit(pid_t pid, int status, void *data) {
    struct app *a = data;
    (void)pid;
    a->console.pty.pid = 0;
    a->exit_status = WIFEXITED(status) ? WEXITSTATUS(status)
                                       : 128 + WTERMSIG(status);
    tam_loop_quit(a->loop, 0);
}

static void on_signal(int signo, void *data) {
    struct app *a = data;
    a->exit_status = 128 + signo;
    tam_loop_quit(a->loop, 0);
}

static void light(struct app *a) {
    char err[256];
    enum tb_light rc = tb_card_light(&a->card, err, sizeof(err));
    a->waiting_for_card = rc == TB_LIGHT_WAIT;
    if (rc == TB_LIGHT_FAILED) {
        /* Staying would leave a dark screen. The shell on fbcon is better. */
        fprintf(stderr, "tam-balm: %s\n", err);
        a->exit_status = 1;
        tam_loop_quit(a->loop, 1);
    } else if (rc == TB_LIGHT_OK) {
        request_draw(a);
    }
}

static void stop_repeat(struct app *a) {
    tam_loop_timer_cancel(a->loop, a->repeat_timer);
    a->repeat_timer = 0;
    a->repeat_code = 0;
}

static void resume_input(void *data) {
    struct app *a = data;
    if (a->session.active) {
        tb_input_resume(&a->input);
    }
}

static void on_active(void *ctx, bool active) {
    struct app *a = ctx;
    if (!active) {
        tb_card_pause(&a->card);
        stop_repeat(a);
        tam_loop_defer_cancel(a->loop, resume_input, a);
        if (a->have_input) {
            tb_input_suspend(&a->input);
        }
        tam_vte_kbd_leave(&a->console.kbd);
        tam_vte_compose_reset(&a->console.compose);
        memset(a->ours, 0, sizeof(a->ours));
        return;
    }
    tb_card_resume(&a->card);
    light(a);
    /* After logind's own messages about the devices have been read. */
    (void)tam_loop_defer(a->loop, resume_input, a);
}

static void on_resumed(void *ctx, uint32_t major, uint32_t minor) {
    struct app *a = ctx;
    if (a->waiting_for_card && major == a->card_major &&
        minor == a->card_minor) {
        light(a);
    }
}

static void on_lost(void *ctx) {
    struct app *a = ctx;
    fprintf(stderr, "tam-balm: lost the login session\n");
    a->exit_status = 1;
    tam_loop_quit(a->loop, 1);
}

static void on_flip(const struct tam_kms_flip_event *ev, void *ctx) {
    struct app *a = ctx;
    if (tb_card_on_flip(&a->card, ev->user_data) != NULL) {
        request_draw(a);
    }
}

static void on_card(int fd, unsigned mask, void *data) {
    struct app *a = data;
    if (mask & TAM_FD_ERROR) {
        fprintf(stderr, "tam-balm: the graphics card is gone\n");
        a->exit_status = 1;
        tam_loop_quit(a->loop, 1);
        return;
    }
    size_t count = 0;
    struct tam_kms_error err;
    (void)tam_kms_dispatch_events(fd, on_flip, a, &count, &err);
}

static bool on_repeat(void *data) {
    struct app *a = data;
    if (tb_console_key(&a->console, a->repeat_code, TAM_VTE_KEY_REPEAT)) {
        request_draw(a);
    }
    flush_console(a);
    return true;
}

static bool on_repeat_start(void *data) {
    struct app *a = data;
    a->repeat_timer = tam_loop_timer(a->loop, REPEAT_EVERY_MS, on_repeat, a);
    (void)on_repeat(a);
    return false;
}

static void run_action(struct app *a, struct tb_action action) {
    switch (action.kind) {
    case TB_ACTION_SWITCH_VT:
        (void)tb_session_switch_vt(&a->session, action.arg);
        break;
    case TB_ACTION_CLOSE:
        a->exit_status = 0;
        tam_loop_quit(a->loop, 0);
        break;
    case TB_ACTION_NONE:
        break;
    }
}

static void on_key(void *ctx, uint32_t code, bool pressed) {
    struct app *a = ctx;
    struct tam_vte_kbd *kbd = &a->console.kbd;
    if (code >= TAM_VTE_KEY_COUNT) {
        return; /* media keys and buttons mean nothing to a terminal */
    }
    unsigned char bit = (unsigned char)(1u << (code % 8));
    /* A modifier's own release still carries its state, so note it after. */
    if (!pressed) {
        if (code == a->repeat_code) {
            stop_repeat(a);
        }
        tam_vte_kbd_key(kbd, code, false);
        if ((a->ours[code / 8] & bit) != 0) {
            a->ours[code / 8] &= (unsigned char)~bit;
            return;
        }
        (void)tb_console_key(&a->console, code, TAM_VTE_KEY_RELEASE);
        flush_console(a);
        return;
    }
    tam_vte_kbd_key(kbd, code, true);
    stop_repeat(a);
    struct tb_action action = tb_keys_action(code, tam_vte_kbd_mods(kbd));
    if (action.kind != TB_ACTION_NONE) {
        a->ours[code / 8] |= bit;
        run_action(a, action);
        return;
    }
    if (code == TAM_VTE_KEY_CAPSLOCK || code == TAM_VTE_KEY_NUMLOCK) {
        bool *lock = code == TAM_VTE_KEY_CAPSLOCK ? &kbd->caps : &kbd->num;
        *lock = !*lock;
        tb_input_set_leds(&a->input, kbd->caps, kbd->num);
    }
    if (tb_console_key(&a->console, code, TAM_VTE_KEY_PRESS)) {
        request_draw(a);
    }
    flush_console(a);
    if (!tam_vte_key_is_modifier(code)) {
        a->repeat_code = code;
        a->repeat_timer = tam_loop_timer(a->loop, REPEAT_DELAY_MS,
            on_repeat_start, a);
    }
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

static int open_card(struct app *a, const struct options *opt, char *err,
    size_t errlen) {
    struct tam_session_gpu_info gpus[8];
    size_t count = 0;
    struct tam_session_error serr;
    if (tam_session_find_gpus(gpus, 8, &count, &serr) != TAM_SESSION_OK ||
        count == 0) {
        snprintf(err, errlen, "no graphics card found");
        return -1;
    }
    /* The first card with a display to show things on. */
    for (size_t i = 0; i < count && i < 8; i++) {
        int fd = tb_session_take(&a->session, gpus[i].path);
        if (fd < 0) {
            snprintf(err, errlen, "cannot open %.63s: %.100s",
                gpus[i].path, strerror(errno));
            continue;
        }
        if (tb_card_init(&a->card, fd, NULL, NULL, err, errlen) == 0 &&
            tb_card_open_output(&a->card, opt->display, err, errlen) == 0) {
            a->card_fd = fd;
            a->card_major = gpus[i].major;
            a->card_minor = gpus[i].minor;
            a->have_card = true;
            return 0;
        }
        tb_card_free(&a->card);
        tb_session_release(&a->session, fd);
    }
    return -1;
}

static int start(struct app *a, const struct options *opt, char *err,
    size_t errlen) {
    static const struct tb_session_events events = {
        .active = on_active, .resumed = on_resumed, .lost = on_lost,
    };
    if (tb_session_open(&a->session, a->loop, &events, a, err, errlen) < 0) {
        return -1;
    }
    a->have_session = true;
    if (!a->session.active) {
        snprintf(err, errlen, "this VT is not the one on screen");
        return -1;
    }
    if (open_card(a, opt, err, errlen) < 0) {
        return -1;
    }
    struct tb_output *o = &a->card.outputs[0];
    struct tb_console_config cfg = {
        .argv = opt->argv,
        .font_path = opt->font,
        .font_pt = (float)opt->size,
        .dpi = tb_output_dpi(o),
        .width = o->mode.hdisplay,
        .height = o->mode.vdisplay,
        .layout = opt->layout != NULL ? tam_vte_layout_find(opt->layout)
                                      : NULL,
    };
    if (tb_console_open(&a->console, &cfg, err, errlen) < 0) {
        return -1;
    }
    /* The keyboard before the picture: if it fails, nothing has changed. */
    if (tb_input_open(&a->input, a->loop, &a->session, on_key, a, err,
            errlen) < 0) {
        return -1;
    }
    a->have_input = true;
    if (tam_loop_watch(a->loop, a->card_fd, TAM_FD_READ, on_card, a) < 0 ||
        tam_loop_watch(a->loop, a->console.pty.master, TAM_FD_READ,
            on_program, a) < 0 ||
        tam_loop_add_child(a->loop, a->console.pty.pid, on_program_exit, a) < 0) {
        snprintf(err, errlen, "cannot start the event loop: %s",
            strerror(errno));
        return -1;
    }
    draw(a);
    light(a);
    return 0;
}

static void stop(struct app *a) {
    stop_repeat(a);
    tam_loop_timer_cancel(a->loop, a->sync_timer);
    if (a->console.pty.pid > 0) {
        tam_loop_remove_child(a->loop, a->console.pty.pid);
    }
    tb_console_close(&a->console);
    if (a->have_input) {
        tb_input_close(&a->input);
    }
    if (a->have_card) {
        tam_loop_unwatch(a->loop, a->card_fd);
        tb_card_free(&a->card);
        tb_session_release(&a->session, a->card_fd);
    }
    if (a->have_session) {
        tb_session_close(&a->session);
    }
}

static void usage(FILE *out) {
    fputs("Usage: tam-balm [options] [-e PROGRAM [ARG]...]\n"
        "\n"
        "Take over the display and show a full-screen terminal running\n"
        "tam-clam. Start it from a text console after logging in.\n"
        "\n"
        "  -d, --display NAME  display to use, such as DP-1 (default: the\n"
        "                      one with the most pixels)\n"
        "  -f, --font FILE     TrueType font\n"
        "  -s, --size POINTS   text size (default 10)\n"
        "  -l, --layout NAME   keyboard layout (default us)\n"
        "  -e PROGRAM [ARG]... run this instead of tam-clam\n"
        "  -V, --version       print the version\n"
        "  -h, --help          show this help\n"
        "\n"
        "Keys: Meta+Q closes the terminal and goes back to the login shell.\n"
        "      Ctrl+Alt+F1 to F12 switch to another VT.\n", out);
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

int main(int argc, char **argv) {
    struct options opt = {.size = 10};
    parse_options(argc, argv, &opt);
    if (!on_text_console()) {
        fputs("tam-balm: start this from a text console (Ctrl+Alt+F3, then "
            "log in), not from a terminal window\n", stderr);
        return 1;
    }

    char *shell[2] = {NULL, NULL};
    if (opt.argv == NULL && (shell[0] = find_command("tam-clam")) != NULL) {
        opt.argv = shell;
        /* So programs that start a shell start this one. */
        setenv("SHELL", shell[0], 1);
    }

    struct app app = {.card_fd = -1, .input.uevent_fd = -1,
        .console.pty.master = -1};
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
    for (size_t i = 0; ok && i < sizeof(signals) / sizeof(signals[0]); i++) {
        ok = tam_loop_add_signal(app.loop, signals[i], on_signal, &app) == 0;
    }
    if (ok && start(&app, &opt, err, sizeof(err)) == 0) {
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
        return 1;
    }
    if (app.exit_status == 126 || app.exit_status == 127) {
        /* Its own message went to the screen we have just given back. */
        fprintf(stderr, "tam-balm: %s could not be started\n",
            opt.argv != NULL ? opt.argv[0] : "the shell");
    }
    return app.exit_status;
}
