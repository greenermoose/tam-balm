/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The login session: who owns the VT, and the devices logind lends us. */
#ifndef TAM_BALM_SESSION_H
#define TAM_BALM_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam.h>
#include <tam_session.h>

struct tb_session_events {
    /* Our VT came to the front or went away. */
    void (*active)(void *ctx, bool active);
    /* logind gave a device back after a VT switch. */
    void (*resumed)(void *ctx, uint32_t major, uint32_t minor);
    /* The connection to logind is gone: we no longer own anything. */
    void (*lost)(void *ctx);
};

struct tb_session {
    tam_loop_t *loop;
    struct tam_session *tam;
    struct tb_session_events events;
    void *ctx;
    bool active;
    bool lost;
};

/* Take control of the login session. s must stay at the same address until
 * tb_session_close(). Returns 0, or -1 with a message in err. */
int tb_session_open(struct tb_session *s, tam_loop_t *loop,
    const struct tb_session_events *events, void *ctx, char *err,
    size_t errlen);
/* Give everything back. logind restores the VT to text mode. */
void tb_session_close(struct tb_session *s);

/* Returns a file descriptor to give back with tb_session_release(), or -1
 * with errno set. */
int tb_session_take(struct tb_session *s, const char *path);
void tb_session_release(struct tb_session *s, int fd);
bool tb_session_switch_vt(struct tb_session *s, unsigned vt);

#endif
