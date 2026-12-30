/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/app.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tam-balm/clock.h"
#include "tam-balm/shot.h"

/* A program that asks us to hold the picture and then dies must not freeze
 * the screen: terminals agree on giving up after a moment. */
#define SYNC_LIMIT_MS 200

static void on_program(int fd, unsigned mask, void *data);
static void on_program_exit(pid_t pid, int status, void *data);

void tb_app_end(struct tb_app *a, int status) {
    a->exit_status = status;
    tam_loop_quit(a->loop, 0);
}

void tb_app_flush(struct tb_app *a, struct tb_console *c) {
    if (c == NULL || c->closed) {
        return;
    }
    if (c == &a->desk.cover) {
        tb_cover_flush(a);
        return;
    }
    int more = tb_console_flush(c);
    (void)tam_loop_watch(a->loop, c->pty.master,
        TAM_FD_READ | (more > 0 ? TAM_FD_WRITE : 0u), on_program,
        &a->slots[c - a->desk.term]);
}

static bool on_sync_limit(void *data) {
    struct tb_slot *s = data;
    s->sync_timer = 0;
    s->app->desk.term[s->index].term.sync_output = false;
    tb_app_request_draw(s->app);
    return false;
}

static void stop_sync(struct tb_slot *s) {
    if (s->sync_timer > 0) {
        tam_loop_timer_cancel(s->app->loop, s->sync_timer);
        s->sync_timer = 0;
    }
}

/* Is the terminal's program still putting its picture together? */
static bool held(struct tb_app *a, struct tb_console *c) {
    if (c == NULL || c == &a->desk.cover) {
        return false; /* the cover is not made to wait */
    }
    struct tb_slot *s = &a->slots[c - a->desk.term];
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

static void sync_go_views(struct tb_app *a) {
    if (a->go.open && (a->go.display >= a->desk.count || a->desk.asking ||
            a->desk.notice[0] != '\0')) {
        tb_go_close(&a->go);
    }
    const char *labels[TB_GO_MAX];
    for (size_t i = 0; i < a->go.count && i < TB_GO_MAX; i++) {
        labels[i] = a->go.entries[i].label;
    }
    for (size_t i = 0; i < a->desk.count; i++) {
        if (a->go.open && i == a->go.display) {
            tb_view_menu(&a->desk.view[i], labels, a->go.count,
                a->go.selected);
        } else {
            tb_view_menu(&a->desk.view[i], NULL, 0, 0);
        }
    }
}

void tb_app_go_toggle(struct tb_app *a) {
    if (a->go.open && a->go.display == a->desk.focus) {
        tb_go_close(&a->go);
    } else if (a->desk.count > 0 && a->go.count > 0) {
        tb_desk_notice(&a->desk, "");
        tb_go_settle(&a->go);
        tb_go_open(&a->go, a->desk.focus);
    }
    tb_app_request_draw(a);
}

void tb_app_go_close(struct tb_app *a) {
    if (a->go.open) {
        tb_go_close(&a->go);
        tb_app_request_draw(a);
    }
}

static void start_desktop(void *data) {
    struct tb_app *a = data;
    char err[TB_VIEW_NOTICE_MAX];
    if (tb_handoff_start_desktop(&a->handoff, err, sizeof(err)) < 0) {
        tb_desk_notice(&a->desk, err);
        tb_app_request_draw(a);
    }
}

void tb_app_request_desktop(struct tb_app *a) {
    /* Giving the seat away closes libinput, which is still handing us the key
     * or click that chose this. Do it once that is over. */
    if (tam_loop_defer(a->loop, start_desktop, a) < 0) {
        tb_desk_notice(&a->desk, "Out of memory");
        tb_app_request_draw(a);
    }
}

void tb_app_go_activate(struct tb_app *a, size_t index) {
    if (index >= a->go.count) {
        tb_app_go_close(a);
        return;
    }
    const struct tb_go_entry *e = &a->go.entries[index];
    tb_go_close(&a->go);
    char err[TB_VIEW_NOTICE_MAX];
    switch (e->kind) {
    case TB_GO_DESKTOP:
        tb_app_request_desktop(a);
        break;
    case TB_GO_COMMAND:
        if (tb_desk_launch(&a->desk, e->argv, err, sizeof(err)) < 0) {
            tb_desk_notice(&a->desk, err);
        }
        break;
    case TB_GO_LOCK:
        tb_cover_start(a);
        return;
    case TB_GO_RUN:
        tb_sleep_run(a, e->label, e->argv);
        break;
    case TB_GO_RESTART:
        tb_desk_ask(&a->desk, TB_ASK_RESTART);
        break;
    case TB_GO_SHUT_DOWN:
        tb_desk_ask(&a->desk, TB_ASK_SHUT_DOWN);
        break;
    case TB_GO_QUIT:
        tb_keyboard_run(a, (struct tb_action){.kind = TB_ACTION_QUIT});
        return;
    }
    tb_app_request_draw(a);
}

void tb_app_draw(struct tb_app *a) {
    tb_gesture_place_pointer(a);
    sync_go_views(a);
    tb_desk_tips(&a->desk);
    for (size_t i = 0; i < a->desk.count && i < a->seat.card.count; i++) {
        struct tb_view *v = &a->desk.view[i];
        struct tb_output *o = &a->seat.card.outputs[i];
        if (o->blank || held(a, v->console)) {
            continue;
        }
        int index = tb_card_draw_index(&a->seat.card, o);
        /* Busy or away: the flip event or our return draws again. */
        if (index < 0 || !tb_view_stale(v, index)) {
            continue;
        }
        tb_view_draw(v, index, o->buf[index].map, o->buf[index].pitch);
        if (tb_card_present(&a->seat.card, o) < 0) {
            fprintf(stderr, "tam-balm: cannot show a frame on %s: %s\n",
                o->name, strerror(errno));
            /* That buffer never reached the screen, so its content is not
             * lost, but nothing would bring it there. Ask again with the
             * next one. */
            v->stale_all[index] = true;
        }
    }
    tb_cover_check(a);
}

static void draw(void *data) {
    tb_app_draw(data);
}

void tb_app_request_draw(struct tb_app *a) {
    (void)tam_loop_defer(a->loop, draw, a);
}

static bool on_clock_tick(void *data) {
    struct tb_app *a = data;
    a->clock_timer = 0;
    tb_app_clock_start(a);
    tb_app_request_draw(a);
    return false;
}

void tb_app_clock_stop(struct tb_app *a) {
    if (a->clock_timer > 0 && a->loop != NULL) {
        tam_loop_timer_cancel(a->loop, a->clock_timer);
    }
    a->clock_timer = 0;
}

void tb_app_clock_start(struct tb_app *a) {
    tb_app_clock_stop(a);
    struct timespec ts = {0};
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        struct tm tm;
        if (localtime_r(&ts.tv_sec, &tm) != NULL) {
            tb_desk_clock(&a->desk, &tm);
        }
    }
    if (a->loop != NULL) {
        a->clock_timer = tam_loop_timer(a->loop, tb_clock_next_tick_ms(&ts),
            on_clock_tick, a);
    }
}

/* A terminal started: listen to it and wait for its program. */
static void on_opened(void *ctx, size_t index) {
    struct tb_app *a = ctx;
    struct tb_console *c = &a->desk.term[index];
    if (tam_loop_watch(a->loop, c->pty.master, TAM_FD_READ, on_program,
            &a->slots[index]) < 0 ||
        tam_loop_add_child(a->loop, c->pty.pid, on_program_exit, a) < 0) {
        fprintf(stderr, "tam-balm: cannot watch a terminal: %s\n",
            strerror(errno));
        a->unwatched = true;
        tb_app_end(a, 1);
    }
}

/* Stop listening to a terminal before it closes. Its child stays watched, so
 * that it is reaped. */
void tb_app_close_terminal(struct tb_app *a, size_t index, int status) {
    stop_sync(&a->slots[index]);
    tb_gesture_forget(a, &a->desk.term[index]);
    tam_loop_unwatch(a->loop, a->desk.term[index].pty.master);
    if (tb_desk_close(&a->desk, index) == 0) {
        if (tb_cover_asks(a)) {
            /* Ending now would uncover the login shell. */
            a->cover.ended = true;
            a->cover.end_status = status;
            return;
        }
        tb_app_end(a, status);
        return;
    }
    tb_app_request_draw(a);
}

static void on_program(int fd, unsigned mask, void *data) {
    struct tb_slot *s = data;
    struct tb_app *a = s->app;
    struct tb_console *c = &a->desk.term[s->index];
    (void)fd;
    if (!a->desk.open[s->index]) {
        return;
    }
    if ((mask & (TAM_FD_READ | TAM_FD_ERROR)) != 0 && tb_console_read(c)) {
        if (c->term.footer_on != c->footer_fitted) {
            tb_desk_refit(&a->desk);
        }
        tb_app_request_draw(a);
    }
    if (c->closed) {
        /* The exit status arrives separately; stop polling a dead end. */
        tam_loop_unwatch(a->loop, c->pty.master);
        return;
    }
    tb_app_flush(a, c);
}

/* What the program of the last terminal leaves us with. A shell that exits
 * has not failed, whatever its last command returned; one that was killed or
 * could not be started has. */
static int end_status(const struct tb_app *a, int status) {
    if (!WIFEXITED(status)) {
        return 128 + WTERMSIG(status);
    }
    int code = WEXITSTATUS(status);
    return a->program || code == 126 || code == 127 ? code : 0;
}

static void on_program_exit(pid_t pid, int status, void *data) {
    struct tb_app *a = data;
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        if (a->desk.open[n] && a->desk.term[n].pty.pid == pid) {
            a->desk.term[n].pty.pid = 0;
            tb_app_close_terminal(a, n, end_status(a, status));
            return;
        }
    }
    /* Else a terminal already closed with Meta+Q. */
}

static void on_shot_exit(pid_t pid, int status, void *data) {
    struct tb_app *a = data;
    if (a->shot.pid != pid) {
        return;
    }
    a->shot.pid = 0;
    bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!ok) {
        (void)unlink(a->shot.path);
        fprintf(stderr, "tam-balm: cannot write %s\n", a->shot.path);
    }
    if (!a->shot.dismissed) {
        char msg[TB_VIEW_NOTICE_MAX];
        if (ok) {
            snprintf(msg, sizeof(msg), "Saved %.240s", a->shot.path);
        } else {
            snprintf(msg, sizeof(msg), "Screenshot failed");
        }
        tb_desk_notice(&a->desk, msg);
        tb_app_request_draw(a);
    }
}

void tb_app_screenshot(struct tb_app *a) {
    if (a->shot.pid > 0 || !a->seat.card.active || a->desk.count == 0 ||
        a->desk.focus >= a->seat.card.count) {
        return;
    }
    const struct tb_output *o = &a->seat.card.outputs[a->desk.focus];
    if (o->blank || !o->lit) {
        return;
    }
    int shown = o->flip_pending ? (o->front ^ 1) : o->front;
    int width = (int)o->mode.hdisplay;
    int height = (int)o->mode.vdisplay;
    uint8_t *rgb = tb_shot_copy_xrgb(o->buf[shown].map, width, height,
        o->buf[shown].pitch);
    if (rgb == NULL) {
        fprintf(stderr, "tam-balm: cannot copy screenshot: %s\n",
            strerror(errno));
        tb_desk_notice(&a->desk, "Screenshot failed: out of memory");
        tb_app_request_draw(a);
        return;
    }
    char path[TB_VIEW_NOTICE_MAX];
    char err[160];
    int fd = tb_shot_create(NULL, 0, path, sizeof(path), err, sizeof(err));
    if (fd < 0) {
        free(rgb);
        fprintf(stderr, "tam-balm: %s\n", err);
        char msg[TB_VIEW_NOTICE_MAX];
        snprintf(msg, sizeof(msg), "Screenshot failed: %.220s", err);
        tb_desk_notice(&a->desk, msg);
        tb_app_request_draw(a);
        return;
    }
    pid_t pid = fork();
    if (pid < 0) {
        int saved = errno;
        close(fd);
        (void)unlink(path);
        free(rgb);
        fprintf(stderr, "tam-balm: cannot fork for screenshot: %s\n",
            strerror(saved));
        tb_desk_notice(&a->desk, "Screenshot failed");
        tb_app_request_draw(a);
        return;
    }
    if (pid == 0) {
        int rc = tb_shot_write_png(fd, rgb, width, height);
        if (close(fd) < 0) {
            rc = -1;
        }
        _exit(rc == 0 ? 0 : 1);
    }
    close(fd);
    free(rgb);
    a->shot.pid = pid;
    snprintf(a->shot.path, sizeof(a->shot.path), "%s", path);
    a->shot.dismissed = false;
    if (tam_loop_add_child(a->loop, pid, on_shot_exit, a) < 0) {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        on_shot_exit(pid, status, a);
    }
}

void tb_app_init(struct tb_app *a, char *const *argv) {
    memset(a, 0, sizeof(*a));
    tb_seat_init(&a->seat);
    tb_go_init(&a->go);
    tb_handoff_init(&a->handoff);
    tb_sleep_init(&a->sleep);
    for (size_t n = 0; n < TB_WS_TERMINALS; n++) {
        a->slots[n] = (struct tb_slot){.app = a, .index = n};
    }
    tb_desk_init(&a->desk, argv, on_opened, a);
}

void tb_app_free(struct tb_app *a) {
    tb_app_clock_stop(a);
    if (a->shot.pid > 0) {
        tam_loop_remove_child(a->loop, a->shot.pid);
        while (waitpid(a->shot.pid, NULL, 0) < 0 && errno == EINTR) {
        }
        a->shot.pid = 0;
    }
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
    tb_sleep_stop(a);
    tb_cover_free(a);
    tb_desk_free(&a->desk);
    tb_go_free(&a->go);
    tb_macros_free(&a->macros);
    free(a->gesture.copied);
    a->gesture.copied = NULL;
}
