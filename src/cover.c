/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/cover.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tam-balm/app.h"

static void launch(struct tb_app *a);

bool tb_cover_asks(const struct tb_app *a) {
    return a->desk.cover.pty.master >= 0 || a->desk.covered;
}

bool tb_cover_shown(const struct tb_app *a) {
    if (!a->desk.covered || a->cover.starting) {
        return false;
    }
    if (!a->seat.session.active) {
        return true; /* and drawn before we light anything again */
    }
    for (size_t i = 0; i < a->desk.count && i < a->seat.card.count; i++) {
        const struct tb_output *o = &a->seat.card.outputs[i];
        const struct tb_view *v = &a->desk.view[i];
        if (o->lit && !o->blank && (o->flip_pending ||
                v->stale_all[o->front] ||
                v->drawn[o->front] < a->desk.cover.all_serial)) {
            return false;
        }
    }
    return true;
}

static void answer(struct tb_app *a, const char *error) {
    char line[TB_VIEW_NOTICE_MAX + 16];
    if (error == NULL) {
        snprintf(line, sizeof(line), "ok\n");
    } else {
        snprintf(line, sizeof(line), "error %s\n", error);
    }
    for (size_t i = 0; i < a->cover.asked_count; i++) {
        (void)!write(a->cover.asked[i], line, strlen(line));
        close(a->cover.asked[i]);
    }
    a->cover.asked_count = 0;
}

void tb_cover_check(struct tb_app *a) {
    if (a->cover.asked_count > 0 && tb_cover_shown(a)) {
        answer(a, NULL);
    }
}

static void uncover(struct tb_app *a, const char *notice) {
    answer(a, notice[0] != '\0' ? notice : "unlocked again");
    a->cover.starting = false;
    /* The key that ended it may still be down. */
    tb_keyboard_leave(a);
    tb_desk_uncover(&a->desk);
    tb_desk_notice(&a->desk, notice);
    if (a->seat.session.active) {
        tb_seat_use(a, ~0u);
    }
    tb_app_request_draw(a);
    if (a->cover.ended) {
        tb_app_end(a, a->cover.end_status);
    }
}

/* It has taken the alternate screen: it is ready for the password. */
static void check_ready(struct tb_app *a) {
    if (a->cover.starting && a->desk.cover.term.alt_screen) {
        a->cover.starting = false;
        tb_desk_cover(&a->desk);
        tb_app_request_draw(a);
    }
}

static void on_cover(int fd, unsigned mask, void *data);

void tb_cover_flush(struct tb_app *a) {
    struct tb_console *c = &a->desk.cover;
    int more = tb_console_flush(c);
    (void)tam_loop_watch(a->loop, c->pty.master,
        TAM_FD_READ | (more > 0 ? TAM_FD_WRITE : 0u), on_cover, a);
}

static void on_cover(int fd, unsigned mask, void *data) {
    struct tb_app *a = data;
    struct tb_console *c = &a->desk.cover;
    if ((mask & (TAM_FD_READ | TAM_FD_ERROR)) != 0 && tb_console_read(c)) {
        check_ready(a);
        tb_app_request_draw(a);
    }
    if (c->closed) {
        tam_loop_unwatch(a->loop, fd); /* its exit status follows */
        return;
    }
    tb_cover_flush(a);
}

static void on_cover_exit(pid_t pid, int status, void *data) {
    struct tb_app *a = data;
    struct tb_console *c = &a->desk.cover;
    if (c->pty.pid != pid) {
        return;
    }
    c->pty.pid = 0;
    (void)tb_console_read(c); /* it may have been ready for a moment */
    check_ready(a);
    bool was_ready = !a->cover.starting;
    tam_loop_unwatch(a->loop, c->pty.master);
    tb_console_hangup(c);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        uncover(a, "");
    } else if (was_ready) {
        fprintf(stderr, "tam-balm: tam-hide died; starting it again\n");
        launch(a);
    } else {
        char why[TB_VIEW_NOTICE_MAX];
        if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
            snprintf(why, sizeof(why), "Not locked: tam-hide is not installed");
        } else {
            snprintf(why, sizeof(why), "Not locked: tam-hide could not start "
                "(%s %d)", WIFEXITED(status) ? "status" : "signal",
                WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status));
        }
        uncover(a, why);
    }
}

static void launch(struct tb_app *a) {
    static char *const argv[] = {"tam-hide", "--tui", NULL};
    struct tb_console *c = &a->desk.cover;
    char err[200], why[TB_VIEW_NOTICE_MAX];
    a->cover.starting = true;
    if (tb_desk_open_cover(&a->desk, argv, err, sizeof(err)) < 0) {
        snprintf(why, sizeof(why), "Not locked: %s", err);
        uncover(a, why);
        return;
    }
    if (tam_loop_watch(a->loop, c->pty.master, TAM_FD_READ, on_cover, a) < 0 ||
        tam_loop_add_child(a->loop, c->pty.pid, on_cover_exit, a) < 0) {
        snprintf(why, sizeof(why), "Not locked: %s", strerror(errno));
        tam_loop_unwatch(a->loop, c->pty.master);
        tb_console_hangup(c);
        uncover(a, why);
    }
}

void tb_cover_start(struct tb_app *a) {
    if (tb_cover_asks(a)) {
        return;
    }
    a->cover.ended = false;
    tb_gesture_leave(a);
    tb_keyboard_leave(a);
    tb_desk_ask(&a->desk, TB_ASK_NOTHING);
    launch(a);
}

void tb_cover_answer(struct tb_app *a, int fd) {
    if (a->cover.asked_count == TB_COVER_ASKED) {
        (void)!write(fd, "error too many requests\n", 24);
        close(fd);
        return;
    }
    a->cover.asked[a->cover.asked_count++] = fd;
    tb_cover_start(a);
    tb_cover_check(a);
}

void tb_cover_free(struct tb_app *a) {
    answer(a, "tam-balm ended");
    struct tb_console *c = &a->desk.cover;
    if (c->pty.master >= 0) {
        tam_loop_unwatch(a->loop, c->pty.master);
        if (c->pty.pid > 0) {
            tam_loop_remove_child(a->loop, c->pty.pid);
        }
    }
}
