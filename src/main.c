/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tam-balm: a text console that owns the display after login. */
#include <errno.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <tam.h>
#include <tam_session.h>

#include "tam-balm/card.h"
#include "tam-balm/config.h"
#include "tam-balm/desk.h"
#include "tam-balm/idle.h"
#include "tam-balm/input.h"
#include "tam-balm/keys.h"
#include "tam-balm/mode.h"
#include "tam-balm/order.h"
#include "tam-balm/pointer.h"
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

struct app;

/* What the event loop knows about one of the desk's terminals. */
struct slot {
    struct app *app;
    size_t index;
    int sync_timer;
};

struct app {
    tam_loop_t *loop;
    struct tb_session session;
    struct tb_card card;
    int card_fd;
    int uevent_fd;           /* display hotplug, from the kernel */
    const char *only;        /* --display, or NULL */
    const struct options *opt;
    uint32_t card_major, card_minor;
    struct tb_input input;
    struct tb_desk desk;
    struct tb_pointer pointer;
    struct tb_clicks clicks;
    struct tb_console *marking; /* the left button is down on it */
    uint32_t marking_id;        /* the display it went down on */
    char *copied;               /* what was last marked, or NULL */
    /* The buttons a program has heard go down, its terminal and the display
     * they went down on. */
    unsigned held_buttons;      /* a bit for each tb_mouse_button */
    struct tb_console *reporting;
    uint32_t report_id;
    /* The cell a program last heard of, so that motion within it is not
     * said again. */
    struct tb_console *told;
    int told_col, told_row;
    struct slot slots[TB_WS_TERMINALS];
    struct tam_vte_kbd kbd;
    bool have_session, have_card, have_input;
    bool waiting_for_card;
    int repeat_timer;
    int blank_timer;         /* for the next display due to blank */
    uint64_t blank_after;    /* ms; 0: never */
    uint32_t repeat_code;
    unsigned char ours[TAM_VTE_KEY_COUNT / 8]; /* held keys we kept */
    int exit_status;
    bool unwatched; /* a terminal we could not listen to */
};

static void request_draw(struct app *a);
static void light(struct app *a, bool fatal);

static void on_program(int fd, unsigned mask, void *data);
static void on_program_exit(pid_t pid, int status, void *data);

/* Send what is queued; ask to be woken if the program is not reading. */
static void flush_console(struct app *a, struct tb_console *c) {
    if (c == NULL || c->closed) {
        return;
    }
    int more = tb_console_flush(c);
    (void)tam_loop_watch(a->loop, c->pty.master,
        TAM_FD_READ | (more > 0 ? TAM_FD_WRITE : 0u), on_program,
        &a->slots[c - a->desk.term]);
}

static bool on_sync_limit(void *data) {
    struct slot *s = data;
    s->sync_timer = 0;
    s->app->desk.term[s->index].term.sync_output = false;
    request_draw(s->app);
    return false;
}

static void stop_sync(struct slot *s) {
    if (s->sync_timer > 0) {
        tam_loop_timer_cancel(s->app->loop, s->sync_timer);
        s->sync_timer = 0;
    }
}

/* Is the terminal's program still putting its picture together? */
static bool held(struct app *a, struct tb_console *c) {
    if (c == NULL) {
        return false;
    }
    struct slot *s = &a->slots[c - a->desk.term];
    if (!c->term.sync_output) {
        stop_sync(s);
        return false;
    }
    if (s->sync_timer <= 0) {
        s->sync_timer = tam_loop_timer(a->loop, SYNC_LIMIT_MS, on_sync_limit,
            s);
    }
    return true;
}

/* The displays as the pointer sees them, in the desk's order. */
static size_t areas(const struct app *a,
    struct tb_pointer_area out[TB_WS_MAX_OUTPUTS]) {
    for (size_t i = 0; i < a->desk.count; i++) {
        out[i] = (struct tb_pointer_area){.id = a->desk.id[i],
            .width = a->desk.view[i].width,
            .height = a->desk.view[i].height};
    }
    return a->desk.count;
}

/* Tell every view whether it has the pointer. */
static void place_pointer(struct app *a) {
    for (size_t i = 0; i < a->desk.count; i++) {
        bool here = a->pointer.shown && a->desk.id[i] == a->pointer.id;
        tb_view_pointer(&a->desk.view[i], here ? (int)a->pointer.x : -1,
            here ? (int)a->pointer.y : -1);
    }
}

static void draw(void *data) {
    struct app *a = data;
    place_pointer(a);
    for (size_t i = 0; i < a->desk.count && i < a->card.count; i++) {
        struct tb_view *v = &a->desk.view[i];
        struct tb_output *o = &a->card.outputs[i];
        if (o->blank || held(a, v->console)) {
            continue;
        }
        int index = tb_card_draw_index(&a->card, o);
        /* Busy or away: the flip event or our return draws again. */
        if (index < 0 || !tb_view_stale(v, index)) {
            continue;
        }
        tb_view_draw(v, index, o->buf[index].map, o->buf[index].pitch);
        if (tb_card_present(&a->card, o) < 0) {
            fprintf(stderr, "tam-balm: cannot show a frame on %s: %s\n",
                o->name, strerror(errno));
            /* That buffer never reached the screen, so its content is not
             * lost, but nothing would bring it there. Ask again with the
             * next one. */
            v->stale_all[index] = true;
        }
    }
}

static void request_draw(struct app *a) {
    (void)tam_loop_defer(a->loop, draw, a);
}

/* A terminal started: listen to it and wait for its program. */
static void on_opened(void *ctx, size_t index) {
    struct app *a = ctx;
    struct tb_console *c = &a->desk.term[index];
    if (tam_loop_watch(a->loop, c->pty.master, TAM_FD_READ, on_program,
            &a->slots[index]) < 0 ||
        tam_loop_add_child(a->loop, c->pty.pid, on_program_exit, a) < 0) {
        fprintf(stderr, "tam-balm: cannot watch a terminal: %s\n",
            strerror(errno));
        a->unwatched = true;
        a->exit_status = 1;
        tam_loop_quit(a->loop, 1);
    }
}

/* Stop listening to a terminal before it closes. Its child stays watched, so
 * that it is reaped. */
static void close_terminal(struct app *a, size_t index, int status) {
    stop_sync(&a->slots[index]);
    if (a->marking == &a->desk.term[index]) {
        a->marking = NULL;
    }
    if (a->reporting == &a->desk.term[index]) {
        a->reporting = NULL;
        a->held_buttons = 0;
    }
    if (a->told == &a->desk.term[index]) {
        a->told = NULL;
    }
    tam_loop_unwatch(a->loop, a->desk.term[index].pty.master);
    if (tb_desk_close(&a->desk, index) == 0) {
        a->exit_status = status;
        tam_loop_quit(a->loop, 0);
        return;
    }
    request_draw(a);
}

static void on_program(int fd, unsigned mask, void *data) {
    struct slot *s = data;
    struct app *a = s->app;
    struct tb_console *c = &a->desk.term[s->index];
    (void)fd;
    if (!a->desk.open[s->index]) {
        return;
    }
    if ((mask & (TAM_FD_READ | TAM_FD_ERROR)) != 0 && tb_console_read(c)) {
        if (c->term.footer_on != c->footer_fitted) {
            tb_desk_refit(&a->desk);
        }
        request_draw(a);
    }
    if (c->closed) {
        /* The exit status arrives separately; stop polling a dead end. */
        tam_loop_unwatch(a->loop, c->pty.master);
        return;
    }
    flush_console(a, c);
}

static void on_program_exit(pid_t pid, int status, void *data) {
    struct app *a = data;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        if (a->desk.open[n] && a->desk.term[n].pty.pid == pid) {
            a->desk.term[n].pty.pid = 0;
            close_terminal(a, n, WIFEXITED(status) ? WEXITSTATUS(status)
                                                   : 128 + WTERMSIG(status));
            return;
        }
    }
    /* Else a terminal already closed with Meta+Q. */
}

static void on_signal(int signo, void *data) {
    struct app *a = data;
    a->exit_status = 128 + signo;
    tam_loop_quit(a->loop, 0);
}

static void draw(void *data);

static uint64_t now_ms(void) {
    struct timespec t = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000 + 1;
}

static bool on_blank_due(void *data);

static void stop_blanking(struct app *a) {
    if (a->blank_timer > 0) {
        tam_loop_timer_cancel(a->loop, a->blank_timer);
    }
    a->blank_timer = 0;
}

/* Blank what is due, and set one timer for what is due next. Using a display
 * only notes the time: the timer finds that out when it goes off. */
static void check_blanking(struct app *a) {
    stop_blanking(a);
    if (!a->session.active) {
        return;
    }
    bool blanked = false;
    uint64_t next = tb_idle_check(&a->card, now_ms(), a->blank_after,
        &blanked);
    if (next != 0) {
        a->blank_timer = tam_loop_timer(a->loop, next, on_blank_due, a);
    }
    if (blanked) {
        light(a, false);
    }
}

static bool on_blank_due(void *data) {
    struct app *a = data;
    a->blank_timer = 0;
    check_blanking(a);
    return false;
}

/* The user is using these displays. Turn on any that were blank. */
static void use_displays(struct app *a, unsigned mask) {
    bool woke = tb_idle_use(&a->card, mask, now_ms());
    if (woke) {
        /* Drawn first, so it does not come back with an old picture. */
        draw(a);
        light(a, false);
    }
    if (woke || a->blank_timer <= 0) {
        check_blanking(a);
    }
}

/* With fatal, a failure ends the program; without, what is lit stays. */
static void light(struct app *a, bool fatal) {
    char err[256];
    if (a->card.count == 0) {
        a->waiting_for_card = false;
        return;
    }
    enum tb_light rc = tb_card_light(&a->card, err, sizeof(err));
    a->waiting_for_card = rc == TB_LIGHT_WAIT;
    if (rc == TB_LIGHT_FAILED && !fatal) {
        /* The displays changed again under us; another event follows. */
        fprintf(stderr, "tam-balm: %s\n", err);
    } else if (rc == TB_LIGHT_FAILED) {
        /* Staying would leave a dark screen. The shell on fbcon is better. */
        fprintf(stderr, "tam-balm: %s\n", err);
        a->exit_status = 1;
        tam_loop_quit(a->loop, 1);
    } else if (rc == TB_LIGHT_OK) {
        request_draw(a);
    }
}

static void load_order(struct tb_order *order);

/* Give the desk a view for every output of the card. Returns -1, with the
 * reason in err, when one could not be made; that output is given up. */
static int place_displays(struct app *a, char *err, size_t errlen) {
    struct tb_desk_display list[TB_CARD_MAX_OUTPUTS];
    for (size_t i = 0; i < a->card.count; i++) {
        struct tb_output *o = &a->card.outputs[i];
        list[i] = (struct tb_desk_display){
            .id = o->connector_id,
            .generation = o->generation,
            .cfg = {
                .font_path = a->opt->font,
                .font_pt = (float)a->opt->size,
                .dpi = tb_output_dpi(o),
                .width = o->mode.hdisplay,
                .height = o->mode.vdisplay,
            },
        };
    }
    int result = tb_desk_set_displays(&a->desk, list, a->card.count, err,
        errlen);
    for (size_t i = a->card.count; i-- > 0;) {
        uint32_t id = a->card.outputs[i].connector_id;
        size_t j = 0;
        while (j < a->desk.count && a->desk.id[j] != id) {
            j++;
        }
        if (j == a->desk.count) {
            tb_card_drop(&a->card, id);
        }
    }
    return result;
}

/* Follow what has been plugged in or out. Returns true when the card has
 * to be lit again. */
static bool resync(struct app *a) {
    struct tb_order order;
    load_order(&order);
    char err[256];
    bool changed = false;
    if (tb_card_sync(&a->card, a->only, &order, &changed, err,
            sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
        return false;
    }
    if (changed && place_displays(a, err, sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
    }
    /* Also try again for a display that an earlier change left dark. */
    for (size_t i = 0; i < a->card.count; i++) {
        changed |= !a->card.outputs[i].lit && !a->card.outputs[i].blank;
    }
    return changed;
}

static void on_hotplug(int fd, unsigned mask, void *data) {
    struct app *a = data;
    if (mask & TAM_FD_ERROR) {
        tam_loop_unwatch(a->loop, fd);
        return;
    }
    bool hotplug = false;
    for (int i = 0; i < 64; i++) {
        struct tam_kms_uevent ev;
        struct tam_kms_error kerr;
        bool got = false;
        if (tam_kms_uevent_read(fd, &ev, &got, &kerr) != TAM_KMS_OK) {
            /* Messages were lost: one of them may have been ours. */
            hotplug |= kerr.system_errno == ENOBUFS;
            break;
        }
        if (!got) {
            break;
        }
        hotplug |= ev.hotplug && strcmp(ev.subsystem, "drm") == 0;
    }
    /* While another VT has the screen, coming back reads it all again. */
    if (!hotplug || !a->session.active || !resync(a)) {
        return;
    }
    tb_idle_new(&a->card, now_ms());
    draw(a);
    light(a, false);
    check_blanking(a);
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

static void let_go(struct app *a);

static void on_active(void *ctx, bool active) {
    struct app *a = ctx;
    if (!active) {
        let_go(a);
        tb_card_pause(&a->card);
        tb_desk_ask(&a->desk, false); /* not to be answered later */
        a->pointer.shown = false;
        a->marking = NULL; /* we will not hear the button go up */
        stop_repeat(a);
        stop_blanking(a);
        tam_loop_defer_cancel(a->loop, resume_input, a);
        if (a->have_input) {
            tb_input_suspend(&a->input);
        }
        tam_vte_kbd_leave(&a->kbd);
        for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
            tam_vte_compose_reset(&a->desk.term[n].compose);
        }
        memset(a->ours, 0, sizeof(a->ours));
        return;
    }
    tb_card_resume(&a->card);
    (void)resync(a);
    /* Coming back to this VT is using every display. */
    (void)tb_idle_use(&a->card, ~0u, now_ms());
    draw(a);
    light(a, true);
    check_blanking(a);
    /* After logind's own messages about the devices have been read. */
    (void)tam_loop_defer(a->loop, resume_input, a);
}

static void on_resumed(void *ctx, uint32_t major, uint32_t minor) {
    struct app *a = ctx;
    if (a->waiting_for_card && major == a->card_major &&
        minor == a->card_minor) {
        light(a, true);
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

/* Give a key to the terminal that has the keyboard. */
static void send_key(struct app *a, uint32_t code,
    enum tam_vte_key_event ev) {
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (c != NULL && tb_console_key(c, &a->kbd, code, ev)) {
        request_draw(a);
    }
    flush_console(a, c);
}

static bool on_repeat(void *data) {
    struct app *a = data;
    send_key(a, a->repeat_code, TAM_VTE_KEY_REPEAT);
    return true;
}

static bool on_repeat_start(void *data) {
    struct app *a = data;
    a->repeat_timer = tam_loop_timer(a->loop, REPEAT_EVERY_MS, on_repeat, a);
    (void)on_repeat(a);
    return false;
}

static void save_mode(const struct app *a) {
    char *path = tb_mode_path();
    if (tb_mode_save(path, a->desk.ws.mode) < 0) {
        fprintf(stderr, "tam-balm: cannot save the mode: %s\n",
            strerror(errno));
    }
    free(path);
}

/* Put what was last marked into the terminal with the keyboard. */
static void paste(struct app *a) {
    /* As with a key, waking the display is all it does. */
    bool blank = a->desk.focus < a->card.count &&
        a->card.outputs[a->desk.focus].blank;
    use_displays(a, tb_desk_sharing(&a->desk, a->desk.focus));
    struct tb_console *c = tb_desk_focused(&a->desk);
    if (blank || c == NULL || c->closed || a->desk.asking ||
        a->copied == NULL) {
        return;
    }
    if (tb_console_paste(c, a->copied)) {
        request_draw(a);
    }
    flush_console(a, c);
}

static void run_action(struct app *a, struct tb_action action) {
    /* What the action changes, the user is looking at. */
    struct tb_console *was[TB_WS_MAX_OUTPUTS];
    for (size_t i = 0; i < a->desk.count; i++) {
        was[i] = a->desk.view[i].console;
    }
    enum tb_ws_mode mode = a->desk.ws.mode;
    switch (action.kind) {
    case TB_ACTION_SWITCH_VT:
        (void)tb_session_switch_vt(&a->session, action.arg);
        break;
    case TB_ACTION_CLOSE: {
        struct tb_console *c = tb_desk_focused(&a->desk);
        if (c != NULL) {
            close_terminal(a, (size_t)(c - a->desk.term), 0);
        }
        break;
    }
    case TB_ACTION_WORKSPACE:
        tb_desk_workspace(&a->desk, action.arg);
        break;
    case TB_ACTION_BACK:
        tb_desk_back(&a->desk);
        break;
    case TB_ACTION_FOCUS_PREV:
        tb_desk_focus(&a->desk, -1);
        break;
    case TB_ACTION_FOCUS_NEXT:
        tb_desk_focus(&a->desk, 1);
        break;
    case TB_ACTION_MODE:
        if (tb_desk_cycle(&a->desk)) {
            save_mode(a);
        }
        break;
    case TB_ACTION_QUIT:
        tb_desk_ask(&a->desk, true);
        break;
    case TB_ACTION_PASTE:
        paste(a);
        return;
    case TB_ACTION_NONE:
        break;
    }
    if (action.kind != TB_ACTION_SWITCH_VT) {
        unsigned used = tb_desk_sharing(&a->desk, a->desk.focus);
        for (size_t i = 0; i < a->desk.count; i++) {
            if (a->desk.view[i].console != was[i] ||
                a->desk.ws.mode != mode) {
                used |= 1u << i;
            }
        }
        use_displays(a, used);
    }
    request_draw(a);
}

static void on_key(void *ctx, uint32_t code, bool pressed) {
    struct app *a = ctx;
    struct tam_vte_kbd *kbd = &a->kbd;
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
        send_key(a, code, TAM_VTE_KEY_RELEASE);
        return;
    }
    tam_vte_kbd_key(kbd, code, true);
    stop_repeat(a);
    /* Typing puts the pointer out of the way until the mouse moves. */
    if (a->pointer.shown && !tam_vte_key_is_modifier(code)) {
        a->pointer.shown = false;
        request_draw(a);
    }
    struct tb_action action = tb_keys_action(code, tam_vte_kbd_mods(kbd));
    if (action.kind != TB_ACTION_NONE &&
        (!a->desk.asking || action.kind == TB_ACTION_SWITCH_VT)) {
        a->ours[code / 8] |= bit;
        run_action(a, action);
        return;
    }
    /* A key that wakes a blank display does only that: its program must
     * not get what was typed without seeing the screen. */
    bool blank = a->desk.focus < a->card.count &&
        a->card.outputs[a->desk.focus].blank;
    use_displays(a, tb_desk_sharing(&a->desk, a->desk.focus));
    if (blank) {
        a->ours[code / 8] |= bit;
        return;
    }
    enum tb_answer answer =
        a->desk.asking ? tb_keys_answer(code) : TB_ANSWER_NONE;
    if (answer != TB_ANSWER_NONE) {
        /* The answer is for us, not for the program. */
        a->ours[code / 8] |= bit;
        if (answer == TB_ANSWER_YES) {
            a->exit_status = 0;
            tam_loop_quit(a->loop, 0);
        } else {
            tb_desk_ask(&a->desk, false);
            request_draw(a);
        }
        return;
    }
    if (code == TAM_VTE_KEY_CAPSLOCK || code == TAM_VTE_KEY_NUMLOCK) {
        bool *lock = code == TAM_VTE_KEY_CAPSLOCK ? &kbd->caps : &kbd->num;
        *lock = !*lock;
        tb_input_set_leds(&a->input, kbd->caps, kbd->num);
    }
    send_key(a, code, TAM_VTE_KEY_PRESS);
    if (!tam_vte_key_is_modifier(code)) {
        a->repeat_code = code;
        a->repeat_timer = tam_loop_timer(a->loop, REPEAT_DELAY_MS,
            on_repeat_start, a);
    }
}

/* The pointer is on the display at index, or was moved to it. */
static void pointed(struct app *a, int index) {
    if (index < 0) {
        return;
    }
    use_displays(a, tb_desk_sharing(&a->desk, (size_t)index));
    request_draw(a);
}

static void drag(struct app *a);
static void follow(struct app *a, uint32_t was);
static void motion(struct app *a);

/* The display the pointer is on, before it moves. */
static uint32_t under(struct app *a, const struct tb_pointer_area *row,
    size_t count) {
    (void)tb_pointer_place(&a->pointer, row, count, a->desk.focus);
    return a->pointer.id;
}

static void on_motion(void *ctx, double dx, double dy) {
    struct app *a = ctx;
    struct tb_pointer_area row[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, row);
    uint32_t was = under(a, row, count);
    pointed(a, tb_pointer_move(&a->pointer, row, count, a->desk.focus, dx,
        dy));
    follow(a, was);
    drag(a);
    motion(a);
}

static void on_jump(void *ctx, double fx, double fy) {
    struct app *a = ctx;
    struct tb_pointer_area row[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, row);
    uint32_t was = under(a, row, count);
    pointed(a, tb_pointer_jump(&a->pointer, row, count, fx, fy));
    follow(a, was);
    drag(a);
    motion(a);
}

static size_t desk_index(const struct app *a, uint32_t id) {
    size_t i = 0;
    while (i < a->desk.count && a->desk.id[i] != id) {
        i++;
    }
    return i;
}

/* The keyboard goes with the pointer when it crosses to another display.
 * Only then: the keys that move the keyboard are not undone by a nudge of
 * the mouse. While marking text, or while a program has a button down, it
 * stays until the button goes up. */
static void follow(struct app *a, uint32_t was) {
    if (a->marking != NULL || a->reporting != NULL || a->pointer.id == was) {
        return;
    }
    size_t at = desk_index(a, a->pointer.id);
    if (at == a->desk.count || at == a->desk.focus) {
        return;
    }
    /* A held key must not go on repeating into another terminal. */
    stop_repeat(a);
    tb_desk_focus_on(&a->desk, at);
    request_draw(a);
}

/* The cell of c the pointer is over, or nearest to, for a button that went
 * down on the display id. False when that display went, or shows something
 * else now. */
static bool cell_of(struct app *a, const struct tb_console *c, uint32_t id,
    int *col, int *row) {
    size_t from = desk_index(a, id);
    size_t at = desk_index(a, a->pointer.id);
    if (from == a->desk.count || at == a->desk.count ||
        a->desk.view[from].console != c) {
        return false;
    }
    int x = (int)a->pointer.x, y = (int)a->pointer.y;
    struct tb_view *v = &a->desk.view[at];
    if (v->console != c) {
        /* Past the side it left by, as high above the bottom edge. */
        y += a->desk.view[from].height - v->height;
        v = &a->desk.view[from];
        x = at < from ? 0 : v->width - 1;
    }
    (void)tb_view_cell(v, x, y, col, row);
    return true;
}

/* Follow the mouse while the left button marks text. */
static void drag(struct app *a) {
    struct tb_console *c = a->marking;
    int col = 0, row = 0;
    if (c != NULL && cell_of(a, c, a->marking_id, &col, &row) &&
        tb_console_drag(c, col, row)) {
        request_draw(a);
    }
}

static bool shift_held(const struct app *a) {
    return (tam_vte_kbd_mods(&a->kbd) & TAM_VTE_MOD_SHIFT) != 0;
}

/* Does the program hear the mouse? Not while Shift keeps it for us. */
static bool hears_mouse(const struct app *a, const struct tb_console *c) {
    return c != NULL && !c->closed &&
        c->term.mouse_mode != TAM_VTE_MOUSE_NONE && !shift_held(a);
}

/* Is the pointer on one of the rows of the display at index? Sets the cell
 * when it is. */
static bool over_cell(struct app *a, size_t index, int *col, int *row) {
    return index < a->desk.count && a->desk.id[index] == a->pointer.id &&
        tb_view_cell(&a->desk.view[index], (int)a->pointer.x,
            (int)a->pointer.y, col, row);
}

static void report(struct app *a, struct tb_console *c,
    enum tb_mouse_kind kind, enum tb_mouse_button button, int col, int row) {
    struct tb_mouse_event e = {.kind = kind, .button = button, .col = col,
        .row = row, .mods = tam_vte_kbd_mods(&a->kbd)};
    a->told = c;
    a->told_col = col;
    a->told_row = row;
    if (tb_console_mouse(c, &e)) {
        request_draw(a);
    }
    flush_console(a, c);
}

/* The button a drag is reported with: the first of those held. */
static enum tb_mouse_button held_button(const struct app *a) {
    for (int b = TB_MOUSE_LEFT; b <= TB_MOUSE_RIGHT; b++) {
        if ((a->held_buttons & (1u << b)) != 0) {
            return (enum tb_mouse_button)b;
        }
    }
    return TB_MOUSE_NO_BUTTON;
}

/* The pointer moved: tell the program that asked. */
static void motion(struct app *a) {
    struct tb_console *c = a->reporting;
    int col = 0, row = 0;
    if (c != NULL) {
        if (!cell_of(a, c, a->report_id, &col, &row)) {
            return;
        }
    } else {
        size_t at = desk_index(a, a->pointer.id);
        if (a->marking != NULL || a->desk.asking || at == a->desk.count ||
            !hears_mouse(a, a->desk.view[at].console) ||
            !over_cell(a, at, &col, &row)) {
            return;
        }
        c = a->desk.view[at].console;
    }
    if (c != a->told || col != a->told_col || row != a->told_row) {
        report(a, c, TB_MOUSE_MOTION, held_button(a), col, row);
    }
}

/* A button went down on the display at index. Returns true when a program
 * was told, so that it is not ours. */
static bool report_press(struct app *a, size_t index,
    enum tb_mouse_button button) {
    struct tb_console *c = a->reporting;
    int col = 0, row = 0;
    if (c != NULL) {
        /* Another button while one is down goes where that one went. */
        if (a->desk.asking || !cell_of(a, c, a->report_id, &col, &row)) {
            return true;
        }
    } else {
        if (a->marking != NULL || a->desk.asking || index >= a->desk.count ||
            !hears_mouse(a, a->desk.view[index].console) ||
            !over_cell(a, index, &col, &row)) {
            return false;
        }
        c = a->desk.view[index].console;
        a->reporting = c;
        a->report_id = a->desk.id[index];
    }
    a->held_buttons |= 1u << button;
    report(a, c, TB_MOUSE_PRESS, button, col, row);
    return true;
}

/* A button a program heard go down went up. */
static void report_release(struct app *a, enum tb_mouse_button button) {
    struct tb_console *c = a->reporting;
    int col = 0, row = 0;
    if (!cell_of(a, c, a->report_id, &col, &row)) {
        col = a->told_col;
        row = a->told_row;
    }
    a->held_buttons &= ~(1u << button);
    report(a, c, TB_MOUSE_RELEASE, button, col, row);
    if (a->held_buttons == 0) {
        a->reporting = NULL;
        follow(a, a->report_id);
    }
}

/* We are leaving the VT and will not hear the buttons go up: say they did,
 * so that no program goes on dragging. */
static void let_go(struct app *a) {
    for (int b = TB_MOUSE_LEFT; b <= TB_MOUSE_RIGHT; b++) {
        if (a->reporting != NULL && (a->held_buttons & (1u << b)) != 0) {
            a->held_buttons &= ~(1u << b);
            report(a, a->reporting, TB_MOUSE_RELEASE,
                (enum tb_mouse_button)b, a->told_col, a->told_row);
        }
    }
    a->reporting = NULL;
    a->held_buttons = 0;
}

/* The left button went down on the display at index. */
static void press(struct app *a, size_t index, uint32_t time) {
    struct tb_view *v = &a->desk.view[index];
    struct tb_console *c = v->console;
    int col, row;
    if (!tb_view_cell(v, (int)a->pointer.x, (int)a->pointer.y, &col, &row)) {
        return;
    }
    int clicks = tb_clicks_count(&a->clicks, time, a->desk.id[index], col,
        row);
    if (!tb_console_markable(c) && !shift_held(a)) {
        if (tb_console_unmark(c)) {
            request_draw(a);
        }
        return;
    }
    static const enum tam_vte_sel_kind kinds[] = {
        TAM_VTE_SEL_CHAR, TAM_VTE_SEL_WORD, TAM_VTE_SEL_LINE,
    };
    a->marking = c;
    a->marking_id = a->desk.id[index];
    if (tb_console_press(c, col, row, kinds[clicks - 1])) {
        request_draw(a);
    }
}

/* The left button went up: keep what it marked. */
static void release(struct app *a) {
    if (a->marking == NULL) {
        return;
    }
    char *text = tb_console_release(a->marking);
    a->marking = NULL;
    follow(a, a->marking_id);
    if (text != NULL) {
        free(a->copied);
        a->copied = text;
    }
}

/* A left click gives the keyboard to the display under the pointer, and
 * there changes the mode, goes to the program that asks for the mouse, or
 * starts marking text. A middle click goes to such a program or pastes. A
 * right click only goes to one. */
static void on_button(void *ctx, uint32_t button, bool pressed,
    uint32_t time) {
    struct app *a = ctx;
    struct tb_pointer_area row[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, row);
    enum tb_mouse_button which = button == BTN_LEFT ? TB_MOUSE_LEFT
        : button == BTN_MIDDLE ? TB_MOUSE_MIDDLE
        : button == BTN_RIGHT ? TB_MOUSE_RIGHT : TB_MOUSE_NO_BUTTON;
    if (!pressed) {
        if (which != TB_MOUSE_NO_BUTTON &&
            (a->held_buttons & (1u << which)) != 0) {
            report_release(a, which);
        } else if (button == BTN_LEFT) {
            release(a);
        }
        return;
    }
    int index = tb_pointer_place(&a->pointer, row, count, a->desk.focus);
    if (index < 0) {
        return;
    }
    a->pointer.shown = true;
    /* As with a key, waking the display is all it does. */
    bool blank = (size_t)index < a->card.count &&
        a->card.outputs[index].blank;
    if (!blank && button == BTN_LEFT) {
        /* A new click takes away any mark, wherever it was. */
        for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
            if (a->desk.open[n] && tb_console_unmark(&a->desk.term[n])) {
                request_draw(a);
            }
        }
        /* Not while a program has a button down: the keyboard stays. */
        if (a->reporting == NULL) {
            tb_desk_focus_on(&a->desk, (size_t)index);
        }
    }
    pointed(a, index);
    if (blank || which == TB_MOUSE_NO_BUTTON) {
        return;
    }
    if (button == BTN_LEFT && a->reporting == NULL &&
        (size_t)index < a->desk.count &&
        tb_view_on_mode(&a->desk.view[index], (int)a->pointer.x,
            (int)a->pointer.y)) {
        run_action(a, (struct tb_action){.kind = TB_ACTION_MODE});
        return;
    }
    if (report_press(a, (size_t)index, which)) {
        return;
    }
    if (button == BTN_LEFT) {
        press(a, (size_t)index, time);
    } else if (button == BTN_MIDDLE) {
        paste(a);
    }
}

/* Tell a program of the wheel, once a notch, when the pointer is on one of
 * its rows on the display with the keyboard. */
static void report_wheel(struct app *a, struct tb_console *c, int v120) {
    struct tb_pointer_area area[TB_WS_MAX_OUTPUTS];
    size_t count = areas(a, area);
    (void)tb_pointer_place(&a->pointer, area, count, a->desk.focus);
    int col = 0, row = 0;
    if (a->desk.asking || !over_cell(a, a->desk.focus, &col, &row)) {
        return;
    }
    int notches = tb_console_notches(c, v120);
    enum tb_mouse_button way =
        notches < 0 ? TB_MOUSE_WHEEL_UP : TB_MOUSE_WHEEL_DOWN;
    for (int i = abs(notches); i > 0; i--) {
        report(a, c, TB_MOUSE_PRESS, way, col, row);
    }
}

/* The wheel scrolls the terminal with the keyboard, wherever the pointer
 * is, or goes to its program when that asks for the mouse. */
static void on_wheel(void *ctx, int v120) {
    struct app *a = ctx;
    bool blank = a->desk.focus < a->card.count &&
        a->card.outputs[a->desk.focus].blank;
    use_displays(a, tb_desk_sharing(&a->desk, a->desk.focus));
    struct tb_console *c = tb_desk_focused(&a->desk);
    /* As with a key, waking the display is all it does. */
    if (!blank && hears_mouse(a, c)) {
        report_wheel(a, c, v120);
    } else if (!blank && c != NULL && tb_console_wheel(c, v120)) {
        request_draw(a);
        /* What is marked grows with what scrolls under the mouse. */
        drag(a);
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

static void load_order(struct tb_order *order) {
    char *base = tam_xdg_base(TAM_XDG_CONFIG);
    char *path = base != NULL ? tam_path_join(base, "tam-balm/displays")
                              : NULL;
    if (tb_order_load(order, path) < 0) {
        fprintf(stderr, "tam-balm: cannot read %s: %s\n", path,
            strerror(errno));
    }
    free(path);
    free(base);
}

static int open_card(struct app *a, const struct options *opt, char *err,
    size_t errlen) {
    struct tb_order order;
    load_order(&order);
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
            (opt->display != NULL
                ? tb_card_open_output(&a->card, opt->display, err, errlen)
                : tb_card_open_all(&a->card, &order, err, errlen)) == 0) {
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
    /* Listen before looking, so a display plugged in between is not missed.
     * Without this there is no hotplug, but what is plugged in works. */
    struct tam_kms_error kerr;
    a->uevent_fd = tam_kms_uevent_open(&kerr);
    if (open_card(a, opt, err, errlen) < 0) {
        return -1;
    }
    tam_vte_kbd_init(&a->kbd);
    const struct tam_vte_layout *layout = opt->layout != NULL
        ? tam_vte_layout_find(opt->layout) : NULL;
    if (layout != NULL) {
        tam_vte_kbd_set_layout(&a->kbd, layout);
    }
    if (place_displays(a, err, errlen) < 0) {
        if (a->desk.count == 0) {
            return -1;
        }
        fprintf(stderr, "tam-balm: %s\n", err); /* the others will do */
    }
    /* The keyboard starts on the display with the most pixels. */
    size_t focus = 0, most = 0;
    for (size_t i = 0; i < a->card.count; i++) {
        struct tb_output *o = &a->card.outputs[i];
        size_t pixels = (size_t)o->mode.hdisplay * o->mode.vdisplay;
        if (pixels > most) {
            focus = i;
            most = pixels;
        }
    }
    tb_idle_new(&a->card, now_ms());
    if (a->uevent_fd < 0 || tam_loop_watch(a->loop, a->uevent_fd,
            TAM_FD_READ, on_hotplug, a) < 0) {
        fprintf(stderr, "tam-balm: will not notice displays being plugged "
            "in or out\n");
    }
    /* The keyboard before the picture: if it fails, nothing has changed. */
    static const struct tb_input_events input = {
        .key = on_key, .wheel = on_wheel, .motion = on_motion,
        .jump = on_jump, .button = on_button,
    };
    if (tb_input_open(&a->input, a->loop, &a->session, &input, a, err,
            errlen) < 0) {
        return -1;
    }
    a->have_input = true;
    if (tam_loop_watch(a->loop, a->card_fd, TAM_FD_READ, on_card, a) < 0) {
        snprintf(err, errlen, "cannot start the event loop: %s",
            strerror(errno));
        return -1;
    }
    if (tb_desk_start(&a->desk, focus, err, errlen) < 0) {
        return -1;
    }
    if (a->unwatched) {
        snprintf(err, errlen, "cannot start the event loop");
        return -1;
    }
    draw(a);
    light(a, true);
    check_blanking(a);
    return 0;
}

static void stop(struct app *a) {
    stop_repeat(a);
    stop_blanking(a);
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        if (!a->desk.open[n]) {
            continue;
        }
        stop_sync(&a->slots[n]);
        tam_loop_unwatch(a->loop, a->desk.term[n].pty.master);
        if (a->desk.term[n].pty.pid > 0) {
            tam_loop_remove_child(a->loop, a->desk.term[n].pty.pid);
        }
    }
    tb_desk_free(&a->desk);
    free(a->copied);
    if (a->uevent_fd >= 0) {
        tam_loop_unwatch(a->loop, a->uevent_fd);
        close(a->uevent_fd);
    }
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
        "Take over the displays and show full-screen terminals running\n"
        "tam-clam. Start it from a text console after logging in.\n"
        "\n"
        "  -d, --display NAME  use only this display, such as DP-1\n"
        "                      (default: every connected display)\n"
        "  -f, --font FILE     TrueType font\n"
        "  -s, --size POINTS   text size (default 10)\n"
        "  -l, --layout NAME   keyboard layout (default us)\n"
        "  -e PROGRAM [ARG]... run this instead of tam-clam\n"
        "  -V, --version       print the version\n"
        "  -h, --help          show this help\n"
        "\n"
        "Keys: Meta+1 to 9 show a workspace; Meta+Tab goes back.\n"
        "      Meta+comma and Meta+period move the keyboard between\n"
        "      displays.\n"
        "      Meta+Shift+M changes mode: set, mirror, separate.\n"
        "      Meta+Q closes a terminal. Meta+Shift+Q asks, then quits and\n"
        "      returns to the login shell, as closing the last one does.\n"
        "      PgUp, PgDn and the mouse wheel scroll back at a shell prompt.\n"
        "      The keyboard goes with the pointer to another display, and a left\n"
        "      click brings it to the display clicked.\n"
        "      Drag to copy text; double click copies a word, triple click a\n"
        "      line. Middle click or Ctrl+Shift+V pastes. In a program that\n"
        "      uses the whole screen or the mouse, hold Shift to mark.\n"
        "      A program that asks for the mouse gets the buttons, movement\n"
        "      and wheel. A click on the mode in the status line changes it.\n"
        "      Ctrl+Alt+F1 to F12 switch to another VT.\n"
        "\n"
        "List display names, left to right, one per line, in\n"
        "~/.config/tam-balm/displays.\n"
        "A display blanks after five idle minutes; set blank_after under\n"
        "[display] in ~/.config/tam-balm/tam-balm.ini.\n", out);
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

    struct app app = {.card_fd = -1, .input.uevent_fd = -1, .uevent_fd = -1,
        .opt = &opt, .only = opt.display};
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        app.slots[n] = (struct slot){.app = &app, .index = n};
    }
    tb_desk_init(&app.desk, opt.argv, on_opened, &app);
    struct tb_config config;
    char *config_path = tb_config_path();
    if (tb_config_load(&config, config_path) < 0) {
        fprintf(stderr, "tam-balm: %s is not all understood\n", config_path);
    }
    free(config_path);
    app.blank_after = (uint64_t)config.blank_after * 1000;
    char *mode_path = tb_mode_path();
    tb_ws_set_mode(&app.desk.ws, tb_mode_load(mode_path));
    free(mode_path);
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
