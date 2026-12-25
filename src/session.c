/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/session.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static void lose(struct tb_session *s) {
    if (s->lost) {
        return;
    }
    s->lost = true;
    tam_loop_unwatch(s->loop, tam_session_fd(s->tam));
    s->events.lost(s->ctx);
}

static void dispatch(struct tb_session *s) {
    struct tam_session_event evs[TAM_SESSION_MAX_EVENTS];
    size_t count = 0;
    struct tam_session_error err;
    enum tam_session_result rc = tam_session_dispatch(s->tam, evs,
        TAM_SESSION_MAX_EVENTS, &count, &err);
    for (size_t i = 0; i < count && !s->lost; i++) {
        switch (evs[i].kind) {
        case TAM_SESSION_EVENT_ACTIVE_CHANGED:
            if (s->active != evs[i].active) {
                s->active = evs[i].active;
                s->events.active(s->ctx, s->active);
            }
            break;
        case TAM_SESSION_EVENT_DEVICE_RESUMED:
            s->events.resumed(s->ctx, evs[i].major, evs[i].minor);
            break;
        case TAM_SESSION_EVENT_DISCONNECTED:
            lose(s);
            break;
        case TAM_SESSION_EVENT_DEVICE_PAUSED:
        case TAM_SESSION_EVENT_DEVICE_GONE:
            break;
        }
    }
    if (rc == TAM_SESSION_DISCONNECTED) {
        lose(s);
    }
}

static void on_deferred(void *data) {
    struct tb_session *s = data;
    if (!s->lost) {
        dispatch(s);
    }
}

static void on_readable(int fd, unsigned mask, void *data) {
    struct tb_session *s = data;
    (void)fd;
    if (mask & TAM_FD_ERROR) {
        lose(s);
        return;
    }
    dispatch(s);
}

/* libtam's blocking calls read the bus while they wait, and keep the signals
 * they meet there in a queue. The socket is then empty, so nothing would
 * wake us for them: collect them on the next pass of the loop. */
static void after_blocking_call(struct tb_session *s) {
    if (!s->lost && tam_loop_defer(s->loop, on_deferred, s) < 0) {
        fprintf(stderr, "tam-balm: out of memory in the event loop\n");
    }
}

int tb_session_open(struct tb_session *s, tam_loop_t *loop,
    const struct tb_session_events *events, void *ctx, char *err,
    size_t errlen) {
    memset(s, 0, sizeof(*s));
    s->loop = loop;
    s->events = *events;
    s->ctx = ctx;
    struct tam_session_error serr;
    if (tam_session_open(NULL, &s->tam, &serr) != TAM_SESSION_OK) {
        snprintf(err, errlen, "cannot take the login session: %s",
            serr.message);
        return -1;
    }
    s->active = tam_session_is_active(s->tam);
    if (tam_loop_watch(loop, tam_session_fd(s->tam), TAM_FD_READ, on_readable,
            s) < 0) {
        snprintf(err, errlen, "cannot watch the login session: %s",
            strerror(errno));
        tam_session_close(s->tam);
        s->tam = NULL;
        return -1;
    }
    /* The VT may have changed while we were asking for control. */
    after_blocking_call(s);
    return 0;
}

void tb_session_close(struct tb_session *s) {
    if (s->tam == NULL) {
        return;
    }
    tam_loop_defer_cancel(s->loop, on_deferred, s);
    if (!s->lost) {
        tam_loop_unwatch(s->loop, tam_session_fd(s->tam));
    }
    tam_session_close(s->tam);
    s->tam = NULL;
    s->lost = true;
}

int tb_session_take(struct tb_session *s, const char *path) {
    if (s->tam == NULL || s->lost) {
        errno = ENOTCONN;
        return -1;
    }
    int fd = -1;
    struct tam_session_error err;
    enum tam_session_result rc =
        tam_session_open_device(s->tam, path, &fd, &err);
    after_blocking_call(s);
    if (rc != TAM_SESSION_OK) {
        errno = err.system_errno != 0 ? err.system_errno : EACCES;
        return -1;
    }
    return fd;
}

void tb_session_release(struct tb_session *s, int fd) {
    if (s->tam == NULL || fd < 0) {
        return;
    }
    struct tam_session_error err;
    (void)tam_session_close_device(s->tam, fd, &err);
    after_blocking_call(s);
}

bool tb_session_switch_vt(struct tb_session *s, unsigned vt) {
    if (s->tam == NULL || s->lost) {
        return false;
    }
    struct tam_session_error err;
    enum tam_session_result rc = tam_session_switch_vt(s->tam, vt, &err);
    after_blocking_call(s);
    if (rc != TAM_SESSION_OK) {
        fprintf(stderr, "tam-balm: cannot switch to VT %u: %s\n", vt,
            err.message);
    }
    return rc == TAM_SESSION_OK;
}
