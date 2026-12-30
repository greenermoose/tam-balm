/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for tb_handoff: private socket protocol, non-blocking reads,
 * concurrent requests, report pipe, child signals/env, and stop forwarding. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <tam.h>

#include "check.h"
#include "tam-balm/handoff.h"

struct mock_ctx {
    int gives;
    int takes;
    int covers;
    int locks;
    int ended;
    int end_status;
    int notices;
    char last_notice[256];
};

static void mock_give(void *ctx) {
    struct mock_ctx *m = ctx;
    m->gives++;
}

static bool mock_take(void *ctx) {
    struct mock_ctx *m = ctx;
    m->takes++;
    return true;
}

static void mock_cover(void *ctx) {
    struct mock_ctx *m = ctx;
    m->covers++;
}

static void mock_lock(void *ctx, int fd) {
    struct mock_ctx *m = ctx;
    m->locks++;
    (void)write(fd, "ok\n", 3);
    close(fd);
}

static void mock_ended(void *ctx, int status) {
    struct mock_ctx *m = ctx;
    m->ended++;
    m->end_status = status;
}

static void mock_notice(void *ctx, const char *text) {
    struct mock_ctx *m = ctx;
    m->notices++;
    snprintf(m->last_notice, sizeof(m->last_notice), "%s", text);
}

static void write_file(const char *path, const char *text, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    CHECK(fd >= 0);
    if (fd >= 0) {
        size_t len = strlen(text);
        CHECK(write(fd, text, len) == (ssize_t)len);
        close(fd);
    }
}

/* Pump the event loop until fd has a full line (or EOF) or timeout expires. */
static int pump_reply(tam_loop_t *loop, int fd, char *buf, size_t size) {
    size_t len = 0;
    buf[0] = '\0';
    for (int round = 0; round < 200; round++) {
        (void)tam_loop_iterate(loop, 15);
        struct pollfd p = {.fd = fd, .events = POLLIN};
        while (poll(&p, 1, 0) > 0) {
            ssize_t n = read(fd, buf + len, size - 1 - len);
            if (n > 0) {
                len += (size_t)n;
                buf[len] = '\0';
                char *nl = strchr(buf, '\n');
                if (nl != NULL) {
                    *nl = '\0';
                    return 0;
                }
            } else {
                return len > 0 ? 0 : -1;
            }
        }
    }
    return -1;
}

/* Wait for a file to appear while pumping the loop. */
static bool wait_file(tam_loop_t *loop, const char *path) {
    for (int round = 0; round < 200; round++) {
        if (access(path, F_OK) == 0) {
            return true;
        }
        (void)tam_loop_iterate(loop, 15);
    }
    return false;
}

static int connect_send(const char *sock, const char *msg) {
    int fd = tam_sock_connect(sock, 2000);
    if (fd >= 0 && msg != NULL) {
        size_t len = strlen(msg);
        (void)write(fd, msg, len);
    }
    return fd;
}

int main(void) {
    char dir_tmpl[] = "/tmp/tb-handoff-XXXXXX";
    char *dir = mkdtemp(dir_tmpl);
    CHECK(dir != NULL);
    if (dir == NULL) {
        CHECK_DONE("test_handoff");
    }

    char sock[256], script[256], mode_path[256], started_path[256];
    char go_path[256], env_path[256], term_path[256];
    snprintf(sock, sizeof(sock), "%s/balm.sock", dir);
    snprintf(script, sizeof(script), "%s/desktop.sh", dir);
    snprintf(mode_path, sizeof(mode_path), "%s/mode", dir);
    snprintf(started_path, sizeof(started_path), "%s/started", dir);
    snprintf(go_path, sizeof(go_path), "%s/go", dir);
    snprintf(env_path, sizeof(env_path), "%s/env", dir);
    snprintf(term_path, sizeof(term_path), "%s/got-term", dir);

    FILE *sf = fopen(script, "w");
    CHECK(sf != NULL);
    if (sf != NULL) {
        fprintf(sf, "#!/bin/sh\nmode=$(cat '%s' 2>/dev/null || echo ok)\n",
            mode_path);
        fputs("case \"$mode\" in\n  ok)\n    exit 0 ;;\n", sf);
        fprintf(sf,
            "  env)\n"
            "    sigign=$(awk '/^SigIgn:/{print $2}' /proc/$$/status)\n"
            "    sigblk=$(awk '/^SigBlk:/{print $2}' /proc/$$/status)\n"
            "    printf 'sock=%%s\\nfd=%%s\\nign=%%s\\nblk=%%s\\n' \\\n"
            "      \"${TAM_BALM_SOCKET-unset}\" \"${TAM_BALM_REPORT_FD-unset}\" \\\n"
            "      \"$sigign\" \"$sigblk\" > '%s'\n"
            "    exit 0 ;;\n", env_path);
        fprintf(sf,
            "  wait)\n"
            "    : > '%s'\n"
            "    while [ ! -e '%s' ]; do sleep 0.02; done\n"
            "    exit 0 ;;\n", started_path, go_path);
        fputs(
            "  report)\n"
            "    printf 'cannot start graphics\\nsecond line\\n' >&\"$TAM_BALM_REPORT_FD\"\n"
            "    exit 1 ;;\n"
            "  fail)\n    exit 5 ;;\n"
            "  signal)\n    kill -TERM $$\n    sleep 1 ;;\n", sf);
        fprintf(sf,
            "  stop)\n"
            "    trap ': > \"%s\"; exit 0' TERM\n"
            "    : > '%s'\n"
            "    while true; do sleep 0.05; done ;;\n"
            "  link)\n"
            "    printf 'mine\\n' >&\"$TAM_BALM_LINK_FD\"\n"
            "    while [ ! -e '%s' ]; do sleep 0.02; done\n"
            "    printf 'yours\\n' >&\"$TAM_BALM_LINK_FD\"\n"
            "    read -r line <&\"$TAM_BALM_LINK_FD\"\n"
            "    [ \"$line\" = mine ] || exit 9\n"
            "    read -r line <&\"$TAM_BALM_LINK_FD\"\n"
            "    [ \"$line\" = yours ] || exit 10\n"
            "    printf 'mine\\n' >&\"$TAM_BALM_LINK_FD\"\n"
            "    exit 0 ;;\n"
            "  covered-die)\n"
            "    printf 'mine\\n' >&\"$TAM_BALM_LINK_FD\"\n"
            "    printf 'covered\\n' >&\"$TAM_BALM_LINK_FD\"\n"
            "    exit 1 ;;\n"
            "esac\n", term_path, started_path, go_path);
        fclose(sf);
        CHECK(chmod(script, 0755) == 0);
    }

    /* Simulate tam-balm's signal setup: SIGPIPE ignored, SIGTERM blocked. */
    sigset_t orig_mask, block_set;
    sigemptyset(&block_set);
    sigaddset(&block_set, SIGTERM);
    sigprocmask(SIG_BLOCK, &block_set, &orig_mask);
    signal(SIGPIPE, SIG_IGN);
    setenv("TAM_BALM_SOCKET", sock, 1);

    tam_loop_t *loop = tam_loop_new();
    CHECK(loop != NULL);

    struct mock_ctx m = {0};
    struct tb_handoff_ops ops = {
        .give = mock_give,
        .take = mock_take,
        .cover = mock_cover,
        .lock = mock_lock,
        .ended = mock_ended,
        .notice = mock_notice,
        .command = script,
    };
    struct tb_handoff h;
    char err[256] = "";
    CHECK(tb_handoff_open(&h, loop, sock, &orig_mask, &ops, &m,
        err, sizeof(err)) == 0);

    struct stat st;
    CHECK(stat(sock, &st) == 0 && (st.st_mode & 0777) == 0600);

    char reply[256];

    /* 1. Bad request. */
    int fd = connect_send(sock, "bogus\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strncmp(reply, "error ", 6) == 0);
    CHECK(m.gives == 0 && m.takes == 0);
    close(fd);

    /* 2. Client that leaves early without sending anything. */
    fd = connect_send(sock, NULL);
    CHECK(fd >= 0);
    close(fd);
    for (int i = 0; i < 5; i++) {
        (void)tam_loop_iterate(loop, 10);
    }
    CHECK(m.gives == 0 && m.takes == 0);

    /* 3. Silent client stays open while another client succeeds. */
    int silent = connect_send(sock, NULL);
    CHECK(silent >= 0);
    write_file(mode_path, "env\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "ok") == 0);
    CHECK(m.gives == 1 && m.takes == 1);
    close(fd);
    close(silent);

    /* Verify child environment and signals from the "env" run. */
    size_t env_len = 0;
    char *env_txt = tam_fs_read(env_path, 4096, &env_len);
    CHECK(env_txt != NULL);
    if (env_txt != NULL) {
        CHECK(strstr(env_txt, "sock=unset\n") != NULL);
        CHECK(strstr(env_txt, "fd=unset\n") == NULL);
        const char *ign = strstr(env_txt, "ign=");
        const char *blk = strstr(env_txt, "blk=");
        CHECK(ign != NULL && blk != NULL);
        if (ign != NULL && blk != NULL) {
            unsigned long long ign_v = strtoull(ign + 4, NULL, 16);
            unsigned long long blk_v = strtoull(blk + 4, NULL, 16);
            CHECK((ign_v & (1ULL << (SIGPIPE - 1))) == 0);
            CHECK((blk_v & (1ULL << (SIGTERM - 1))) == 0);
        }
        free(env_txt);
    }

    /* 4. Second request while desktop is already running. */
    unlink(started_path);
    unlink(go_path);
    write_file(mode_path, "wait\n", 0644);
    int first = connect_send(sock, "desktop\n");
    CHECK(first >= 0);
    CHECK(wait_file(loop, started_path));
    CHECK(tb_handoff_running(&h));

    int second = connect_send(sock, "desktop\n");
    CHECK(second >= 0);
    CHECK(pump_reply(loop, second, reply, sizeof(reply)) == 0);
    CHECK(strstr(reply, "already running") != NULL);
    close(second);

    write_file(go_path, "go\n", 0644);
    CHECK(pump_reply(loop, first, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "ok") == 0);
    CHECK(!tb_handoff_running(&h));
    CHECK(m.gives == 2 && m.takes == 2);
    close(first);

    /* 5. Child exits non-zero with report on TAM_BALM_REPORT_FD. */
    write_file(mode_path, "report\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "error cannot start graphics") == 0);
    CHECK(m.gives == 3 && m.takes == 3);
    close(fd);

    /* 6. Child exits non-zero with no report. */
    write_file(mode_path, "fail\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strstr(reply, "status 5") != NULL);
    CHECK(m.gives == 4 && m.takes == 4);
    close(fd);

    /* 7. Child killed by signal. */
    write_file(mode_path, "signal\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strstr(reply, "signal 15") != NULL);
    CHECK(m.gives == 5 && m.takes == 5);
    close(fd);

    /* 7b. Direct launch (Go menu) without a socket client: success and error notice. */
    char derr[128] = "";
    write_file(mode_path, "ok\n", 0644);
    CHECK(tb_handoff_start_desktop(&h, derr, sizeof(derr)) == 0);
    CHECK(tb_handoff_running(&h));
    CHECK(tb_handoff_start_desktop(&h, derr, sizeof(derr)) < 0);
    CHECK(strstr(derr, "already running") != NULL);
    for (int i = 0; i < 200 && tb_handoff_running(&h); i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(!tb_handoff_running(&h) && m.gives == 6 && m.takes == 6);
    CHECK(m.notices == 0);

    write_file(mode_path, "report\n", 0644);
    CHECK(tb_handoff_start_desktop(&h, derr, sizeof(derr)) == 0);
    for (int i = 0; i < 200 && tb_handoff_running(&h); i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(!tb_handoff_running(&h) && m.gives == 7 && m.takes == 7);
    CHECK(m.notices == 1 && strcmp(m.last_notice, "cannot start graphics") == 0);

    /* 8. Stop forwards SIGTERM, waits for child, and calls ended without take. */
    unlink(started_path);
    unlink(term_path);
    write_file(mode_path, "stop\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(wait_file(loop, started_path));
    int takes_before = m.takes;
    tb_handoff_stop(&h, 128 + SIGTERM);
    for (int i = 0; i < 200 && m.ended == 0; i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(m.ended == 1 && m.end_status == 128 + SIGTERM);
    CHECK(m.takes == takes_before);
    CHECK(access(term_path, F_OK) == 0);
    close(fd);

    /* 8b. Link protocol: mine returns prompt immediately, yours gives back,
     * lock works while desktop is behind, desktop switches back without new child. */
    unlink(go_path);
    int g0 = m.gives, t0 = m.takes;
    write_file(mode_path, "link\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "ok") == 0);
    CHECK(tb_handoff_running(&h) && tb_handoff_has_screen(&h));
    close(fd);
    /* Lock refused while desktop has the screen. */
    fd = connect_send(sock, "lock\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strncmp(reply, "error ", 6) == 0);
    close(fd);
    /* Desktop hands screen back ("yours"). */
    write_file(go_path, "go\n", 0644);
    for (int i = 0; i < 200 && tb_handoff_has_screen(&h); i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(tb_handoff_running(&h) && !tb_handoff_has_screen(&h));
    CHECK(m.gives == g0 + 1 && m.takes == t0 + 1);
    /* Lock succeeds while desktop runs behind us. */
    fd = connect_send(sock, "lock\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "ok") == 0 && m.locks == 1);
    close(fd);
    /* Switch back to running desktop via socket. */
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    CHECK(strcmp(reply, "ok") == 0);
    close(fd);
    for (int i = 0; i < 200 && tb_handoff_running(&h); i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(!tb_handoff_running(&h) && m.gives == g0 + 2 && m.takes == t0 + 2);

    /* 8c. Desktop dies while covered: tam-balm takes screen and covers. */
    write_file(mode_path, "covered-die\n", 0644);
    fd = connect_send(sock, "desktop\n");
    CHECK(fd >= 0);
    CHECK(pump_reply(loop, fd, reply, sizeof(reply)) == 0);
    close(fd);
    for (int i = 0; i < 200 && tb_handoff_running(&h); i++) {
        (void)tam_loop_iterate(loop, 15);
    }
    CHECK(!tb_handoff_running(&h) && m.covers == 1);

    /* 9. Close unlinks the socket. */
    tb_handoff_close(&h);
    CHECK(access(sock, F_OK) != 0);

    tam_loop_free(loop);
    sigprocmask(SIG_SETMASK, &orig_mask, NULL);
    unsetenv("TAM_BALM_SOCKET");

    unlink(script);
    unlink(mode_path);
    unlink(started_path);
    unlink(go_path);
    unlink(env_path);
    unlink(term_path);
    rmdir(dir);

    CHECK_DONE("test_handoff");
}
