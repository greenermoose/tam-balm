/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/seat.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <tam_session.h>

#include "tam-balm/app.h"
#include "tam-balm/config.h"
#include "tam-balm/idle.h"
#include "tam-balm/order.h"

static void light(struct tb_app *a, bool fatal);
static void return_to_screen(struct tb_app *a);
static bool on_blank_due(void *data);

static uint64_t now_ms(void) {
    struct timespec t = {0};
    (void)clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000 + 1;
}

static void stop_blanking(struct tb_app *a) {
    struct tb_seat *s = &a->seat;
    if (s->blank_timer > 0) {
        tam_loop_timer_cancel(a->loop, s->blank_timer);
    }
    s->blank_timer = 0;
}

/* Blank what is due, and set one timer for what is due next. Using a display
 * only notes the time: the timer finds that out when it goes off. */
static void check_blanking(struct tb_app *a) {
    struct tb_seat *s = &a->seat;
    stop_blanking(a);
    if (!s->session.active) {
        return;
    }
    bool blanked = false;
    uint64_t next = tb_idle_check(&s->card, now_ms(), s->blank_after,
        &blanked);
    uint64_t left = s->asked_to_sleep ? UINT64_MAX
        : tb_idle_left(&s->card, now_ms(), s->suspend_after);
    if (left == 0) {
        s->asked_to_sleep = true;
        tb_sleep_idle(a);
    } else if (left != UINT64_MAX && (next == 0 || left < next)) {
        next = left;
    }
    if (next != 0) {
        s->blank_timer = tam_loop_timer(a->loop, next, on_blank_due, a);
    }
    if (blanked) {
        light(a, false);
    }
}

static bool on_blank_due(void *data) {
    struct tb_app *a = data;
    a->seat.blank_timer = 0;
    check_blanking(a);
    return false;
}

void tb_seat_use(struct tb_app *a, unsigned mask) {
    struct tb_seat *s = &a->seat;
    bool woke = tb_idle_use(&s->card, mask, now_ms());
    s->asked_to_sleep = false;
    if (woke) {
        /* Drawn first, so it does not come back with an old picture. */
        tb_app_draw(a);
        light(a, false);
    }
    if (woke || s->blank_timer <= 0) {
        check_blanking(a);
    }
}

bool tb_seat_only_wakes(struct tb_app *a, size_t index) {
    struct tb_seat *s = &a->seat;
    bool blank = index < s->card.count && s->card.outputs[index].blank;
    tb_seat_use(a, tb_desk_sharing(&a->desk, index));
    return blank;
}

/* With fatal, a failure ends the program; without, what is lit stays. */
static void light(struct tb_app *a, bool fatal) {
    struct tb_seat *s = &a->seat;
    char err[256];
    if (s->card.count == 0) {
        s->waiting_for_card = false;
        return;
    }
    enum tb_light rc = tb_card_light(&s->card, err, sizeof(err));
    s->waiting_for_card = rc == TB_LIGHT_WAIT;
    if (rc == TB_LIGHT_FAILED && !fatal) {
        /* The displays changed again under us; another event follows. */
        fprintf(stderr, "tam-balm: %s\n", err);
    } else if (rc == TB_LIGHT_FAILED) {
        /* Staying would leave a dark screen. The shell on fbcon is better. */
        fprintf(stderr, "tam-balm: %s\n", err);
        tb_app_end(a, 1);
    } else if (rc == TB_LIGHT_OK) {
        tb_app_request_draw(a);
    }
}

void tb_seat_show(struct tb_app *a) {
    tb_app_draw(a);
    light(a, true);
    check_blanking(a);
}

static void load_order(struct tb_order *order) {
    char *path = tb_path(TAM_XDG_CONFIG, "displays");
    if (tb_order_load(order, path) < 0) {
        fprintf(stderr, "tam-balm: cannot read %s: %s\n", path,
            strerror(errno));
    }
    free(path);
}

/* Give the desk a view for every output of the card. Returns -1, with the
 * reason in err, when one could not be made; that output is given up. */
static int place_displays(struct tb_app *a, char *err, size_t errlen) {
    struct tb_seat *s = &a->seat;
    struct tb_desk_display list[TB_CARD_MAX_OUTPUTS];
    for (size_t i = 0; i < s->card.count; i++) {
        struct tb_output *o = &s->card.outputs[i];
        list[i] = (struct tb_desk_display){
            .id = o->connector_id,
            .generation = o->generation,
            .cfg = {
                .font_path = s->font,
                .font_pt = (float)s->size,
                .dpi = tb_output_dpi(o),
                .width = o->mode.hdisplay,
                .height = o->mode.vdisplay,
            },
        };
    }
    int result = tb_desk_set_displays(&a->desk, list, s->card.count, err,
        errlen);
    for (size_t i = s->card.count; i-- > 0;) {
        uint32_t id = s->card.outputs[i].connector_id;
        if (tb_desk_index(&a->desk, id) == a->desk.count) {
            tb_card_drop(&s->card, id);
        }
    }
    return result;
}

/* Follow what has been plugged in or out. Returns true when the card has
 * to be lit again. */
static bool resync(struct tb_app *a) {
    struct tb_seat *s = &a->seat;
    struct tb_order order;
    load_order(&order);
    char err[256];
    bool changed = false;
    if (tb_card_sync(&s->card, s->only, &order, &changed, err,
            sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
        return false;
    }
    if (changed && place_displays(a, err, sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
    }
    /* Also try again for a display that an earlier change left dark. */
    for (size_t i = 0; i < s->card.count; i++) {
        changed |= !s->card.outputs[i].lit && !s->card.outputs[i].blank;
    }
    return changed;
}

static void on_hotplug(int fd, unsigned mask, void *data) {
    struct tb_app *a = data;
    struct tb_seat *s = &a->seat;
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
    if (!hotplug || !s->session.active || !resync(a)) {
        return;
    }
    tb_idle_new(&s->card, now_ms());
    tb_app_draw(a);
    light(a, false);
    check_blanking(a);
}

static void resume_input(void *data) {
    struct tb_app *a = data;
    struct tb_seat *s = &a->seat;
    if (s->session.active) {
        tb_input_resume(&s->input);
    }
}

static void on_active(void *ctx, bool active) {
    struct tb_app *a = ctx;
    struct tb_seat *s = &a->seat;
    if (!active) {
        tb_gesture_leave(a);
        tb_card_pause(&s->card);
        tb_desk_ask(&a->desk, TB_ASK_NOTHING); /* not to be answered later */
        stop_blanking(a);
        tb_app_clock_stop(a);
        tam_loop_defer_cancel(a->loop, resume_input, a);
        if (s->have_input) {
            tb_input_suspend(&s->input);
        }
        tb_keyboard_leave(a);
        return;
    }
    if (s->returning) {
        return_to_screen(a);
        return;
    }
    tb_card_resume(&s->card);
    (void)resync(a);
    /* Coming back to this VT is using every display. */
    (void)tb_idle_use(&s->card, ~0u, now_ms());
    s->asked_to_sleep = false;
    tb_app_clock_start(a);
    tb_seat_show(a);
    /* After logind's own messages about the devices have been read. */
    (void)tam_loop_defer(a->loop, resume_input, a);
}

static void on_resumed(void *ctx, uint32_t major, uint32_t minor) {
    struct tb_app *a = ctx;
    struct tb_seat *s = &a->seat;
    if (s->waiting_for_card && major == s->card_major &&
        minor == s->card_minor) {
        light(a, true);
    }
}

static void on_lost(void *ctx) {
    struct tb_app *a = ctx;
    fprintf(stderr, "tam-balm: lost the login session\n");
    tb_app_end(a, 1);
}

static void on_flip(const struct tam_kms_flip_event *ev, void *ctx) {
    struct tb_app *a = ctx;
    if (tb_card_on_flip(&a->seat.card, ev->user_data) != NULL) {
        tb_app_request_draw(a);
    }
}

static void on_card(int fd, unsigned mask, void *data) {
    struct tb_app *a = data;
    if (mask & TAM_FD_ERROR) {
        fprintf(stderr, "tam-balm: the graphics card is gone\n");
        tb_app_end(a, 1);
        return;
    }
    size_t count = 0;
    struct tam_kms_error err;
    (void)tam_kms_dispatch_events(fd, on_flip, a, &count, &err);
}

/* The first card with a display to show things on; with any, one with none
 * will do when no card has one. */
static int open_card(struct tb_app *a, bool any, char *err, size_t errlen) {
    struct tb_seat *s = &a->seat;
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
    size_t cards = count < 8 ? count : 8;
    /* Counted on through a handoff, so that the desk never takes a new
     * display's buffers for ones it has drawn. */
    uint32_t generation = s->card.generation;
    for (size_t n = 0; n < (any ? 2 * cards : cards); n++) {
        size_t i = n % cards;
        int fd = tb_session_take(&s->session, gpus[i].path);
        if (fd < 0) {
            snprintf(err, errlen, "cannot open %.63s: %.100s",
                gpus[i].path, strerror(errno));
            continue;
        }
        if (s->only != NULL) {
            snprintf(err, errlen, "no connected display is called %s",
                s->only);
        } else {
            snprintf(err, errlen, "no display is connected");
        }
        bool changed;
        bool opened = tb_card_init(&s->card, fd, NULL, NULL, err,
            errlen) == 0;
        s->card.generation = generation;
        if (opened && tb_card_sync(&s->card, s->only, &order, &changed, err,
                errlen) == 0 && (s->card.count > 0 || n >= cards)) {
            s->card_fd = fd;
            s->card_major = gpus[i].major;
            s->card_minor = gpus[i].minor;
            s->have_card = true;
            return 0;
        }
        tb_card_free(&s->card);
        tb_session_release(&s->session, fd);
    }
    return -1;
}

void tb_seat_init(struct tb_seat *s) {
    memset(s, 0, sizeof(*s));
    s->card_fd = s->uevent_fd = s->input.uevent_fd = -1;
}

static int open_session(struct tb_app *a, char *err, size_t errlen) {
    struct tb_seat *s = &a->seat;
    static const struct tb_session_events events = {
        .active = on_active, .resumed = on_resumed, .lost = on_lost,
    };
    if (tb_session_open(&s->session, a->loop, &events, a, err, errlen) < 0) {
        return -1;
    }
    s->have_session = true;
    return 0;
}

/* Take everything the session lends. With again, the terminals are already
 * running, so no display is needed to go on. */
static int take_devices(struct tb_app *a, bool again, char *err,
    size_t errlen) {
    struct tb_seat *s = &a->seat;
    /* Listen before looking, so a display plugged in between is not missed.
     * Without this there is no hotplug, but what is plugged in works. */
    struct tam_kms_error kerr;
    s->uevent_fd = tam_kms_uevent_open(&kerr);
    if (open_card(a, again, err, errlen) < 0) {
        return -1;
    }
    if (place_displays(a, err, errlen) < 0) {
        if (a->desk.count == 0) {
            return -1;
        }
        fprintf(stderr, "tam-balm: %s\n", err); /* the others will do */
    }
    tb_idle_new(&s->card, now_ms());
    if (s->uevent_fd < 0 || tam_loop_watch(a->loop, s->uevent_fd,
            TAM_FD_READ, on_hotplug, a) < 0) {
        fprintf(stderr, "tam-balm: will not notice displays being plugged "
            "in or out\n");
    }
    /* The keyboard before the picture: if it fails, nothing has changed. */
    static const struct tb_input_events input = {
        .key = tb_keyboard_key, .wheel = tb_gesture_wheel,
        .scroll = tb_gesture_scroll,
        .motion = tb_gesture_motion, .jump = tb_gesture_jump,
        .button = tb_gesture_button,
    };
    if (tb_input_open(&s->input, a->loop, &s->session, &input, a, err,
            errlen) < 0) {
        return -1;
    }
    s->have_input = true;
    if (tam_loop_watch(a->loop, s->card_fd, TAM_FD_READ, on_card, a) < 0) {
        snprintf(err, errlen, "cannot start the event loop: %s",
            strerror(errno));
        return -1;
    }
    return 0;
}

int tb_seat_open(struct tb_app *a, char *err, size_t errlen) {
    if (open_session(a, err, errlen) < 0) {
        return -1;
    }
    if (!a->seat.session.active) {
        snprintf(err, errlen, "this VT is not the one on screen");
        return -1;
    }
    return take_devices(a, false, err, errlen);
}

/* The second half of taking the seat again, once our VT is in front. */
static void return_to_screen(struct tb_app *a) {
    struct tb_seat *s = &a->seat;
    s->returning = false;
    char err[512] = "out of memory";
    if (take_devices(a, true, err, sizeof(err)) < 0) {
        fprintf(stderr, "tam-balm: %s\n", err);
        tb_app_end(a, 1);
        return;
    }
    tb_input_set_leds(&s->input, a->keyboard.kbd.caps, a->keyboard.kbd.num);
    tb_app_clock_start(a);
    tb_seat_show(a);
}

bool tb_seat_reopen(struct tb_app *a, bool fatal) {
    struct tb_seat *s = &a->seat;
    char err[512] = "out of memory";
    if (open_session(a, err, sizeof(err)) < 0) {
        if (fatal) {
            fprintf(stderr, "tam-balm: %s\n", err);
            tb_app_end(a, 1);
        }
        return false;
    }
    s->returning = true;
    if (s->session.active) {
        return_to_screen(a);
    }
    return true;
}

void tb_seat_close(struct tb_app *a) {
    struct tb_seat *s = &a->seat;
    stop_blanking(a);
    tam_loop_defer_cancel(a->loop, resume_input, a);
    if (s->uevent_fd >= 0) {
        tam_loop_unwatch(a->loop, s->uevent_fd);
        close(s->uevent_fd);
        s->uevent_fd = -1;
    }
    if (s->have_input) {
        tb_input_close(&s->input);
        s->have_input = false;
    }
    if (s->have_card) {
        tam_loop_unwatch(a->loop, s->card_fd);
        tb_card_free(&s->card);
        tb_session_release(&s->session, s->card_fd);
        s->card_fd = -1;
        s->have_card = false;
    }
    if (s->have_session) {
        tb_session_close(&s->session);
        s->have_session = false;
    }
    s->session.active = false;
    s->waiting_for_card = false;
    s->returning = false;
}
