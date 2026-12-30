/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/handoff.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

/* A silent client is dropped after five seconds so it cannot hold a slot
 * forever. The timer runs only while a client is waiting to send a line. */
#define CLIENT_TIMEOUT_MS 5000
#define TAKE_RETRY_MS 50
#define TAKE_RETRY_MAX 20

static int set_nonblock(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return -1;
    }
    return 0;
}

static int set_cloexec(int fd) {
    int flags = fcntl(fd, F_GETFD, 0);
    if (flags < 0 || fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
        return -1;
    }
    return 0;
}

static void write_reply(int fd, const char *line) {
    if (fd < 0 || line == NULL) {
        return;
    }
    size_t len = strlen(line);
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, line + off, len - off);
        if (n > 0) {
            off += (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

static bool send_link(int fd, const char *line) {
    if (fd < 0 || line == NULL) {
        return false;
    }
    size_t len = strlen(line);
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, line + off, len - off, MSG_NOSIGNAL);
        if (n > 0) {
            off += (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return false;
        }
    }
    return true;
}

static void cancel_take_retry(struct tb_handoff *h) {
    if (h->take_retry_timer > 0 && h->loop != NULL) {
        tam_loop_timer_cancel(h->loop, h->take_retry_timer);
    }
    h->take_retry_timer = 0;
    h->take_retry_left = 0;
    h->take_retry_cover = false;
}

static void close_link(struct tb_handoff *h) {
    if (h->link_fd >= 0) {
        if (h->loop != NULL) {
            tam_loop_unwatch(h->loop, h->link_fd);
        }
        close(h->link_fd);
        h->link_fd = -1;
    }
    h->link_len = 0;
}

static bool on_take_retry(void *data) {
    struct tb_handoff *h = data;
    h->take_retry_timer = 0;
    if (h->stopping || h->desktop_has_screen) {
        return false;
    }
    if (h->ops.take == NULL || h->ops.take(h->ctx)) {
        bool cover = h->take_retry_cover;
        h->take_retry_left = 0;
        h->take_retry_cover = false;
        if (cover && h->ops.cover != NULL) {
            h->ops.cover(h->ctx);
        }
        return false;
    }
    if (--h->take_retry_left > 0) {
        h->take_retry_timer = tam_loop_timer(h->loop, TAKE_RETRY_MS,
            on_take_retry, h);
    } else {
        fprintf(stderr, "tam-balm: cannot take the login session back\n");
        if (h->ops.ended != NULL) {
            h->ops.ended(h->ctx, 1);
        }
    }
    return false;
}

static void take_screen(struct tb_handoff *h, bool allow_retry, bool cover) {
    cancel_take_retry(h);
    if (h->ops.take == NULL || h->ops.take(h->ctx)) {
        if (cover && h->ops.cover != NULL) {
            h->ops.cover(h->ctx);
        }
        return;
    }
    if (allow_retry && h->loop != NULL) {
        h->take_retry_left = TAKE_RETRY_MAX;
        h->take_retry_cover = cover;
        h->take_retry_timer = tam_loop_timer(h->loop, TAKE_RETRY_MS,
            on_take_retry, h);
    } else {
        fprintf(stderr, "tam-balm: cannot take the login session back\n");
        if (h->ops.ended != NULL) {
            h->ops.ended(h->ctx, 1);
        }
    }
}

static void handle_link_closed(struct tb_handoff *h) {
    close_link(h);
    if (h->desktop_has_screen && !h->stopping) {
        bool was_covered = h->desktop_covered;
        h->desktop_has_screen = false;
        h->desktop_covered = false;
        take_screen(h, true, was_covered);
        if (h->desktop_ready && h->reply_fd >= 0) {
            write_reply(h->reply_fd, "error desktop ended\n");
            close(h->reply_fd);
            h->reply_fd = -1;
        }
    }
}

static void handle_link_line(struct tb_handoff *h, const char *line) {
    if (strcmp(line, "yours") == 0) {
        if (h->desktop_has_screen && !h->stopping) {
            h->desktop_has_screen = false;
            take_screen(h, false, false);
            (void)send_link(h->link_fd, "mine\n");
            if (h->reply_fd >= 0) {
                write_reply(h->reply_fd, "ok\n");
                close(h->reply_fd);
                h->reply_fd = -1;
            }
        }
    } else if (strcmp(line, "mine") == 0) {
        h->desktop_ready = true;
        if (h->reply_fd >= 0) {
            write_reply(h->reply_fd, "ok\n");
            close(h->reply_fd);
            h->reply_fd = -1;
        }
    } else if (strcmp(line, "covered") == 0) {
        h->desktop_covered = true;
    } else if (strcmp(line, "uncovered") == 0) {
        h->desktop_covered = false;
    }
}

static void on_link_read(int fd, unsigned mask, void *data) {
    struct tb_handoff *h = data;
    (void)fd;
    for (;;) {
        if (h->link_len + 1 >= sizeof(h->link_buf)) {
            h->link_len = 0;
        }
        ssize_t n = read(h->link_fd, h->link_buf + h->link_len,
            sizeof(h->link_buf) - 1 - h->link_len);
        if (n > 0) {
            h->link_len += (size_t)n;
            h->link_buf[h->link_len] = '\0';
            size_t off = 0;
            for (;;) {
                char *nl = memchr(h->link_buf + off, '\n',
                    h->link_len - off);
                if (nl == NULL) {
                    break;
                }
                *nl = '\0';
                if (nl > h->link_buf + off && nl[-1] == '\r') {
                    nl[-1] = '\0';
                }
                handle_link_line(h, h->link_buf + off);
                off = (size_t)(nl - h->link_buf) + 1;
                if (h->link_fd < 0) {
                    return;
                }
            }
            if (off > 0) {
                h->link_len -= off;
                memmove(h->link_buf, h->link_buf + off, h->link_len);
            }
        } else if (n == 0) {
            handle_link_closed(h);
            return;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if ((mask & TAM_FD_ERROR) != 0) {
                handle_link_closed(h);
            }
            return;
        } else {
            handle_link_closed(h);
            return;
        }
    }
}

static void drop_client(struct tb_handoff_client *c) {
    if (c->fd < 0) {
        return;
    }
    if (c->timer > 0) {
        tam_loop_timer_cancel(c->handoff->loop, c->timer);
        c->timer = 0;
    }
    tam_loop_unwatch(c->handoff->loop, c->fd);
    close(c->fd);
    c->fd = -1;
    c->len = 0;
}

static bool on_client_timeout(void *data) {
    struct tb_handoff_client *c = data;
    c->timer = 0;
    drop_client(c);
    return false;
}

static void drain_report(struct tb_handoff *h) {
    if (h->report_fd < 0) {
        return;
    }
    for (;;) {
        char buf[256];
        ssize_t n = read(h->report_fd, buf, sizeof(buf));
        if (n > 0) {
            size_t space = sizeof(h->report) - 1 - h->report_len;
            size_t take = (size_t)n < space ? (size_t)n : space;
            if (take > 0) {
                memcpy(h->report + h->report_len, buf, take);
                h->report_len += take;
                h->report[h->report_len] = '\0';
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

static void on_report(int fd, unsigned mask, void *data) {
    struct tb_handoff *h = data;
    (void)fd;
    drain_report(h);
    if ((mask & TAM_FD_ERROR) != 0 && h->report_fd >= 0) {
        tam_loop_unwatch(h->loop, h->report_fd);
    }
}

static void format_error(const struct tb_handoff *h, int status, char *out,
    size_t outlen) {
    const char *p = h->report;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    size_t len = 0;
    while (p[len] != '\0' && p[len] != '\r' && p[len] != '\n') {
        len++;
    }
    while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) {
        len--;
    }
    if (len > 0) {
        char clean[sizeof(h->report)];
        if (len >= sizeof(clean)) {
            len = sizeof(clean) - 1;
        }
        for (size_t i = 0; i < len; i++) {
            unsigned char ch = (unsigned char)p[i];
            clean[i] = (ch < 0x20 || ch == 0x7f) ? ' ' : (char)ch;
        }
        clean[len] = '\0';
        snprintf(out, outlen, "error %s\n", clean);
        return;
    }
    if (WIFEXITED(status)) {
        snprintf(out, outlen, "error tam-desktop exited with status %d\n",
            WEXITSTATUS(status));
    } else if (WIFSIGNALED(status)) {
        snprintf(out, outlen, "error tam-desktop ended on signal %d\n",
            WTERMSIG(status));
    } else {
        snprintf(out, outlen, "error tam-desktop failed\n");
    }
}

static void on_child_exit(pid_t pid, int status, void *data) {
    struct tb_handoff *h = data;
    if (pid != h->child) {
        return;
    }
    h->child = 0;
    close_link(h);
    drain_report(h);
    if (h->report_fd >= 0) {
        tam_loop_unwatch(h->loop, h->report_fd);
        close(h->report_fd);
        h->report_fd = -1;
    }
    if (h->stopping) {
        cancel_take_retry(h);
        h->desktop_has_screen = false;
        h->desktop_ready = false;
        h->desktop_covered = false;
        write_reply(h->reply_fd, "error interrupted\n");
        if (h->reply_fd >= 0) {
            close(h->reply_fd);
            h->reply_fd = -1;
        }
        int exit_status = h->stop_status;
        h->stopping = false;
        if (h->ops.ended != NULL) {
            h->ops.ended(h->ctx, exit_status);
        }
        return;
    }
    if (h->desktop_has_screen) {
        bool was_covered = h->desktop_covered;
        h->desktop_has_screen = false;
        h->desktop_covered = false;
        take_screen(h, true, was_covered);
    }
    h->desktop_ready = false;
    h->desktop_covered = false;
    char reply[600];
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        snprintf(reply, sizeof(reply), "ok\n");
    } else {
        format_error(h, status, reply, sizeof(reply));
    }
    if (h->reply_fd >= 0) {
        write_reply(h->reply_fd, reply);
        close(h->reply_fd);
        h->reply_fd = -1;
    } else if (strncmp(reply, "error ", 6) == 0 && h->ops.notice != NULL) {
        size_t len = strlen(reply);
        while (len > 6 && (reply[len - 1] == '\n' || reply[len - 1] == '\r')) {
            reply[--len] = '\0';
        }
        h->ops.notice(h->ctx, reply + 6);
    }
}

static int switch_to_desktop(struct tb_handoff *h, int client_fd, char *err,
    size_t errlen) {
    if (h->link_fd < 0) {
        write_reply(client_fd, "error desktop link is closed\n");
        if (client_fd >= 0) {
            close(client_fd);
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "desktop link is closed");
        }
        return -1;
    }
    h->reply_fd = client_fd;
    h->desktop_has_screen = true;
    if (h->ops.give != NULL) {
        h->ops.give(h->ctx);
    }
    if (!send_link(h->link_fd, "yours\n")) {
        handle_link_closed(h);
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "desktop ended");
        }
        return -1;
    }
    return 0;
}

static int start_desktop(struct tb_handoff *h, int client_fd, char *err,
    size_t errlen) {
    int p[2];
    if (pipe(p) < 0) {
        write_reply(client_fd, "error cannot create report pipe\n");
        if (client_fd >= 0) {
            close(client_fd);
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "cannot create report pipe");
        }
        return -1;
    }
    if (set_cloexec(p[0]) < 0 || set_nonblock(p[0]) < 0) {
        close(p[0]);
        close(p[1]);
        write_reply(client_fd, "error cannot configure report pipe\n");
        if (client_fd >= 0) {
            close(client_fd);
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "cannot configure report pipe");
        }
        return -1;
    }
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0 ||
        set_nonblock(sv[0]) < 0) {
        close(p[0]);
        close(p[1]);
        if (sv[0] >= 0) {
            close(sv[0]);
            close(sv[1]);
        }
        write_reply(client_fd, "error cannot create desktop link\n");
        if (client_fd >= 0) {
            close(client_fd);
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "cannot create desktop link");
        }
        return -1;
    }
    h->reply_fd = client_fd;
    h->report_len = 0;
    h->report[0] = '\0';
    h->desktop_has_screen = true;
    h->desktop_ready = false;
    h->desktop_covered = false;
    if (h->ops.give != NULL) {
        h->ops.give(h->ctx);
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        close(sv[0]);
        close(sv[1]);
        h->desktop_has_screen = false;
        take_screen(h, false, false);
        write_reply(h->reply_fd, "error cannot start tam-desktop\n");
        if (h->reply_fd >= 0) {
            close(h->reply_fd);
            h->reply_fd = -1;
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "cannot start tam-desktop");
        }
        return -1;
    }
    if (pid == 0) {
        close(p[0]);
        close(sv[0]);
        (void)fcntl(sv[1], F_SETFD, 0);
        signal(SIGPIPE, SIG_DFL);
        sigprocmask(SIG_SETMASK, &h->child_mask, NULL);
        unsetenv("TAM_BALM_SOCKET");
        char fdstr[16];
        snprintf(fdstr, sizeof(fdstr), "%d", p[1]);
        setenv("TAM_BALM_REPORT_FD", fdstr, 1);
        snprintf(fdstr, sizeof(fdstr), "%d", sv[1]);
        setenv("TAM_BALM_LINK_FD", fdstr, 1);
        const char *cmd = h->ops.command != NULL ? h->ops.command
                                                 : "tam-desktop";
        char *const argv[] = {(char *)cmd, NULL};
        execvp(cmd, argv);
        const char *msg = errno == ENOENT ? "tam-desktop not found\n"
                                          : "cannot start tam-desktop\n";
        (void)write(p[1], msg, strlen(msg));
        _exit(errno == ENOENT ? 127 : 126);
    }
    close(p[1]);
    close(sv[1]);
    h->child = pid;
    h->report_fd = p[0];
    h->link_fd = sv[0];
    h->link_len = 0;
    (void)tam_loop_watch(h->loop, h->report_fd, TAM_FD_READ, on_report, h);
    (void)tam_loop_watch(h->loop, h->link_fd, TAM_FD_READ, on_link_read, h);
    if (tam_loop_add_child(h->loop, pid, on_child_exit, h) < 0) {
        kill(pid, SIGTERM);
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        }
        h->child = 0;
        close_link(h);
        tam_loop_unwatch(h->loop, h->report_fd);
        close(h->report_fd);
        h->report_fd = -1;
        h->desktop_has_screen = false;
        take_screen(h, false, false);
        write_reply(h->reply_fd, "error cannot watch tam-desktop\n");
        if (h->reply_fd >= 0) {
            close(h->reply_fd);
            h->reply_fd = -1;
        }
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "cannot watch tam-desktop");
        }
        return -1;
    }
    return 0;
}

int tb_handoff_start_desktop(struct tb_handoff *h, char *err, size_t errlen) {
    if (h->loop == NULL) {
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "handoff is not available");
        }
        return -1;
    }
    if (h->stopping) {
        if (err != NULL && errlen > 0) {
            snprintf(err, errlen, "tam-balm is stopping");
        }
        return -1;
    }
    if (h->child > 0) {
        if (h->desktop_has_screen) {
            if (err != NULL && errlen > 0) {
                snprintf(err, errlen, "desktop is already running");
            }
            return -1;
        }
        return switch_to_desktop(h, -1, err, errlen);
    }
    return start_desktop(h, -1, err, errlen);
}

static void handle_line(struct tb_handoff_client *c) {
    struct tb_handoff *h = c->handoff;
    int fd = c->fd;
    if (c->timer > 0) {
        tam_loop_timer_cancel(h->loop, c->timer);
        c->timer = 0;
    }
    tam_loop_unwatch(h->loop, fd);
    c->fd = -1;
    c->len = 0;

    if (strcmp(c->buf, "lock") == 0 && h->ops.lock != NULL) {
        if (h->desktop_has_screen) {
            write_reply(fd, "error the desktop has the displays\n");
            close(fd);
        } else {
            h->ops.lock(h->ctx, fd);
        }
        return;
    }
    if (strcmp(c->buf, "desktop") != 0) {
        write_reply(fd, "error unknown request\n");
        close(fd);
        return;
    }
    const char *why = h->ops.refuse != NULL ? h->ops.refuse(h->ctx) : NULL;
    if (why != NULL) {
        write_reply(fd, why);
        close(fd);
        return;
    }
    if (h->stopping) {
        write_reply(fd, "error tam-balm is stopping\n");
        close(fd);
        return;
    }
    if (h->child > 0) {
        if (h->desktop_has_screen) {
            write_reply(fd, "error desktop is already running\n");
            close(fd);
            return;
        }
        (void)switch_to_desktop(h, fd, NULL, 0);
        return;
    }
    (void)start_desktop(h, fd, NULL, 0);
}

static void on_client_read(int fd, unsigned mask, void *data) {
    struct tb_handoff_client *c = data;
    (void)fd;
    for (;;) {
        size_t avail = sizeof(c->buf) - 1 - c->len;
        if (avail == 0) {
            write_reply(c->fd, "error unknown request\n");
            drop_client(c);
            return;
        }
        ssize_t n = read(c->fd, c->buf + c->len, avail);
        if (n > 0) {
            c->len += (size_t)n;
            char *nl = memchr(c->buf, '\n', c->len);
            if (nl != NULL) {
                if (nl > c->buf && nl[-1] == '\r') {
                    nl--;
                }
                *nl = '\0';
                handle_line(c);
                return;
            }
        } else if (n == 0) {
            drop_client(c);
            return;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if ((mask & TAM_FD_ERROR) != 0) {
                drop_client(c);
            }
            return;
        } else {
            drop_client(c);
            return;
        }
    }
}

static void on_accept(int fd, unsigned mask, void *data) {
    struct tb_handoff *h = data;
    (void)mask;
    for (;;) {
        int cfd = accept(fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (set_cloexec(cfd) < 0 || set_nonblock(cfd) < 0) {
            close(cfd);
            continue;
        }
        uid_t uid = (uid_t)-1;
        if (tam_sock_peer_uid(cfd, &uid) < 0 || uid != getuid()) {
            close(cfd);
            continue;
        }
        struct tb_handoff_client *slot = NULL;
        for (size_t i = 0; i < TB_HANDOFF_MAX_CLIENTS; i++) {
            if (h->clients[i].fd < 0) {
                slot = &h->clients[i];
                break;
            }
        }
        if (slot == NULL) {
            write_reply(cfd, "error too many requests\n");
            close(cfd);
            continue;
        }
        slot->handoff = h;
        slot->fd = cfd;
        slot->len = 0;
        slot->timer = tam_loop_timer(h->loop, CLIENT_TIMEOUT_MS,
            on_client_timeout, slot);
        if (tam_loop_watch(h->loop, cfd, TAM_FD_READ, on_client_read,
                slot) < 0) {
            drop_client(slot);
        }
    }
}

int tb_handoff_ask(const char *path, const char *request, char *err,
    size_t errlen) {
    if (path == NULL || path[0] == '\0') {
        snprintf(err, errlen, "not in a terminal of tam-balm");
        return -1;
    }
    int fd = tam_sock_connect(path, 1000);
    if (fd < 0) {
        snprintf(err, errlen, "cannot reach tam-balm: %s", strerror(errno));
        return -1;
    }
    write_reply(fd, request);
    write_reply(fd, "\n");
    char reply[512];
    size_t len = 0;
    while (len + 1 < sizeof(reply)) {
        ssize_t n = read(fd, reply + len, sizeof(reply) - 1 - len);
        if (n > 0) {
            len += (size_t)n;
        } else if (n == 0 || errno != EINTR) {
            break;
        }
    }
    close(fd);
    reply[len] = '\0';
    reply[strcspn(reply, "\n")] = '\0';
    if (strcmp(reply, "ok") == 0) {
        return 0;
    }
    snprintf(err, errlen, "%s", strncmp(reply, "error ", 6) == 0 ? reply + 6
        : "tam-balm ended without an answer");
    return -1;
}

void tb_handoff_init(struct tb_handoff *h) {
    memset(h, 0, sizeof(*h));
    h->listen_fd = -1;
    h->reply_fd = -1;
    h->report_fd = -1;
    h->link_fd = -1;
    for (size_t i = 0; i < TB_HANDOFF_MAX_CLIENTS; i++) {
        h->clients[i].fd = -1;
    }
}

char *tb_handoff_socket_path(char *err, size_t errlen) {
    char *dir = tam_runtime_dir("tam-balm");
    if (dir == NULL) {
        snprintf(err, errlen, "cannot create runtime directory: %s",
            strerror(errno));
        return NULL;
    }
    char leaf[64];
    snprintf(leaf, sizeof(leaf), "balm-%ld.sock", (long)getpid());
    char *path = tam_path_join(dir, leaf);
    free(dir);
    if (path == NULL) {
        snprintf(err, errlen, "out of memory");
    }
    return path;
}

int tb_handoff_open(struct tb_handoff *h, tam_loop_t *loop, const char *path,
    const sigset_t *child_mask, const struct tb_handoff_ops *ops, void *ctx,
    char *err, size_t errlen) {
    tb_handoff_init(h);
    h->loop = loop;
    h->ops = *ops;
    h->ctx = ctx;
    if (child_mask != NULL) {
        h->child_mask = *child_mask;
    } else {
        sigemptyset(&h->child_mask);
    }
    h->path = strdup(path);
    if (h->path == NULL) {
        snprintf(err, errlen, "out of memory");
        return -1;
    }
    h->listen_fd = tam_sock_listen(path, 0600, 8);
    if (h->listen_fd < 0) {
        snprintf(err, errlen, "cannot listen on %s: %s", path,
            strerror(errno));
        free(h->path);
        h->path = NULL;
        return -1;
    }
    if (set_nonblock(h->listen_fd) < 0 ||
        tam_loop_watch(loop, h->listen_fd, TAM_FD_READ, on_accept, h) < 0) {
        snprintf(err, errlen, "cannot watch handoff socket: %s",
            strerror(errno));
        tb_handoff_close(h);
        return -1;
    }
    return 0;
}

void tb_handoff_close(struct tb_handoff *h) {
    cancel_take_retry(h);
    close_link(h);
    for (size_t i = 0; i < TB_HANDOFF_MAX_CLIENTS; i++) {
        drop_client(&h->clients[i]);
    }
    if (h->report_fd >= 0) {
        tam_loop_unwatch(h->loop, h->report_fd);
        close(h->report_fd);
        h->report_fd = -1;
    }
    if (h->reply_fd >= 0) {
        close(h->reply_fd);
        h->reply_fd = -1;
    }
    if (h->child > 0) {
        tam_loop_remove_child(h->loop, h->child);
        h->child = 0;
    }
    if (h->listen_fd >= 0) {
        tam_loop_unwatch(h->loop, h->listen_fd);
        close(h->listen_fd);
        h->listen_fd = -1;
    }
    if (h->path != NULL) {
        unlink(h->path);
        free(h->path);
        h->path = NULL;
    }
    h->desktop_has_screen = false;
    h->desktop_ready = false;
    h->desktop_covered = false;
    h->stopping = false;
}

bool tb_handoff_running(const struct tb_handoff *h) {
    return h->child > 0;
}

bool tb_handoff_has_screen(const struct tb_handoff *h) {
    return h->child > 0 && h->desktop_has_screen;
}

void tb_handoff_stop(struct tb_handoff *h, int status) {
    if (h->child <= 0 || h->stopping) {
        return;
    }
    h->stopping = true;
    h->stop_status = status;
    kill(h->child, SIGTERM);
}
