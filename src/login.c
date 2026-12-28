/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/login.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum { HEARTBEAT_MS = 2000, HANG_MS = 12000, START_MS = 30000 };

static bool beat(void *data) {
    int fd = *(int *)data;
    return send(fd, ".", 1, MSG_NOSIGNAL) == 1 || errno == EAGAIN;
}

int tb_login_watch(tam_loop_t *loop, int *heartbeat) {
    return tam_loop_timer(loop, HEARTBEAT_MS, beat, heartbeat);
}

static int64_t now_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int wait_for_console(pid_t pid, int heartbeat, int signals) {
    int64_t deadline = now_ms() + START_MS;
    struct pollfd fds[] = {{heartbeat, POLLIN, 0}, {signals, POLLIN, 0}};
    int status;
    for (;;) {
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        }
        if (done < 0 && errno != EINTR) {
            perror("tam-balm: wait for console");
            return 1;
        }
        int64_t remaining = deadline - now_ms();
        int ready = poll(fds, 2, remaining > 0 ? (int)remaining : 0);
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0) {
            if (ready < 0) {
                perror("tam-balm: monitor console");
            }
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            fputs("tam-balm: console stopped responding. Returning to your login shell.\n", stderr);
            return 1;
        }
        if (fds[0].revents != 0) {
            char ticks[64];
            if (recv(heartbeat, ticks, sizeof(ticks), 0) > 0) {
                deadline = now_ms() + HANG_MS;
            } else {
                fds[0].fd = -1;
            }
        }
        if (fds[1].revents & POLLIN) {
            struct signalfd_siginfo info;
            if (read(signals, &info, sizeof(info)) == sizeof(info) &&
                info.ssi_signo != SIGCHLD) {
                kill(pid, (int)info.ssi_signo);
            }
        }
    }
}

int tb_login_run(int (*console)(int heartbeat, void *data), void *data) {
    int channel[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, channel) < 0) {
        perror("tam-balm: create console monitor");
        return 1;
    }

    sigset_t mask, old;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGHUP);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGQUIT);
    sigaddset(&mask, SIGTERM);
    sigprocmask(SIG_BLOCK, &mask, &old);
    int signals = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    pid_t parent = getpid();
    pid_t pid = signals < 0 ? -1 : fork();
    if (pid == 0) {
        close(signals);
        close(channel[0]);
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != parent) {
            _exit(1);
        }
        sigprocmask(SIG_SETMASK, &old, NULL);
        _exit(console(channel[1], data));
    }
    int result = 1;
    if (pid < 0) {
        perror("tam-balm: start console monitor");
    } else {
        prctl(PR_SET_NAME, "tam-balm-login");
        close(channel[1]);
        channel[1] = -1;
        result = wait_for_console(pid, channel[0], signals);
    }
    if (signals >= 0) {
        close(signals);
    }
    close(channel[0]);
    if (channel[1] >= 0) {
        close(channel[1]);
    }
    sigprocmask(SIG_SETMASK, &old, NULL);
    return result;
}
