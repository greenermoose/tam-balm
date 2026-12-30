/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lending the screen to tam-desktop: listen on a private socket, give the
 * displays, input devices and login session back, run tam-desktop on our VT,
 * and take them again when it ends. The terminals run on meanwhile. */
#ifndef TAM_BALM_HANDOFF_H
#define TAM_BALM_HANDOFF_H

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include <tam.h>

#define TB_HANDOFF_MAX_CLIENTS 16

struct tb_handoff_ops {
    void (*give)(void *ctx);
    bool (*take)(void *ctx);
    void (*cover)(void *ctx); /* optional: cover if desktop died while covered */
    void (*ended)(void *ctx, int status);
    const char *(*refuse)(void *ctx); /* optional: why not now, or NULL */
    void (*lock)(void *ctx, int fd); /* optional: reply on fd once covered,
                                      * and close it */
    void (*notice)(void *ctx, const char *text); /* optional: internal errors */
    const char *command; /* NULL runs "tam-desktop" from PATH */
};

struct tb_handoff_client {
    struct tb_handoff *handoff;
    int fd;
    char buf[128];
    size_t len;
    int timer;
};

struct tb_handoff {
    tam_loop_t *loop;
    struct tb_handoff_ops ops;
    void *ctx;
    sigset_t child_mask;
    char *path;
    int listen_fd;
    struct tb_handoff_client clients[TB_HANDOFF_MAX_CLIENTS];
    int reply_fd;
    int report_fd;
    int link_fd;
    char link_buf[128];
    size_t link_len;
    char report[512];
    size_t report_len;
    pid_t child;
    bool desktop_has_screen;
    bool desktop_ready;
    bool desktop_covered;
    int take_retry_timer;
    int take_retry_left;
    bool take_retry_cover;
    bool stopping;
    int stop_status;
};

void tb_handoff_init(struct tb_handoff *h);
/* Return a fresh private socket path under $XDG_RUNTIME_DIR/tam-balm, which
 * the caller frees, or NULL with the reason in err. */
char *tb_handoff_socket_path(char *err, size_t errlen);
/* Bind and listen on path (mode 0600) and watch it on loop. */
int tb_handoff_open(struct tb_handoff *h, tam_loop_t *loop, const char *path,
    const sigset_t *child_mask, const struct tb_handoff_ops *ops, void *ctx,
    char *err, size_t errlen);
/* Stop watching, close every descriptor and unlink the socket. */
void tb_handoff_close(struct tb_handoff *h);

/* From another process: send the request to the tam-balm listening on path,
 * and wait for its reply. Returns 0 for "ok", or -1 with the reason in err. */
int tb_handoff_ask(const char *path, const char *request, char *err,
    size_t errlen);

/* True while tam-desktop is running (in front or behind us). */
bool tb_handoff_running(const struct tb_handoff *h);
/* True while the desktop holds the displays. */
bool tb_handoff_has_screen(const struct tb_handoff *h);
/* Start tam-desktop, or switch to it if it is running behind us.
 * Returns 0 once started or switched, or -1 with the reason in err. */
int tb_handoff_start_desktop(struct tb_handoff *h, char *err, size_t errlen);
/* Forward SIGTERM to the running child and end with status once it exits. */
void tb_handoff_stop(struct tb_handoff *h, int status);

#endif
