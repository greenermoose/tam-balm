/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/sleep.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tam-balm/app.h"

static long long clock_ns(clockid_t id) {
    struct timespec t = {0};
    (void)clock_gettime(id, &t);
    return (long long)t.tv_sec * 1000000000 + t.tv_nsec;
}

/* How long the computer has slept since it started: only one of the two
 * clocks stops meanwhile. */
static long long slept(void) {
    return clock_ns(CLOCK_BOOTTIME) - clock_ns(CLOCK_MONOTONIC);
}

void tb_sleep_init(struct tb_sleep *s) {
    memset(s, 0, sizeof(*s));
    s->resume_fd = -1;
}

/* Start argv with our socket, so that it asks us and not a desktop. With
 * bound, it ends when we do, however that is. */
static pid_t launch(struct tb_app *a, char *const *argv, bool bound) {
    pid_t parent = getpid();
    pid_t pid = fork();
    if (pid != 0) {
        return pid;
    }
    (void)setsid();
    if (bound) {
        (void)prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != parent) {
            _exit(1);
        }
    }
    sigset_t none;
    sigemptyset(&none);
    signal(SIGPIPE, SIG_DFL);
    sigprocmask(SIG_SETMASK, &none, NULL);
    if (a->desk.socket_path != NULL) {
        setenv("TAM_BALM_SOCKET", a->desk.socket_path, 1);
    }
    int null = open("/dev/null", O_RDWR);
    if (null >= 0) {
        (void)dup2(null, STDIN_FILENO);
        (void)dup2(null, STDOUT_FILENO);
    }
    execvp(argv[0], argv);
    _exit(errno == ENOENT ? 127 : 126);
}

static void notice(struct tb_app *a, const char *text) {
    tb_desk_notice(&a->desk, text);
    tb_app_request_draw(a);
}

static void on_job_exit(pid_t pid, int status, void *data) {
    struct tb_app *a = data;
    for (size_t i = 0; i < TB_SLEEP_JOBS; i++) {
        struct tb_sleep_job *job = &a->sleep.jobs[i];
        if (job->pid != pid) {
            continue;
        }
        job->pid = 0;
        /* What stopped it may have been said already: "Not locked: ...". */
        if ((!WIFEXITED(status) || WEXITSTATUS(status) != 0) &&
            a->desk.notice[0] == '\0') {
            char text[TB_VIEW_NOTICE_MAX];
            snprintf(text, sizeof(text), "%s did not work", job->label);
            notice(a, text);
        }
        return;
    }
}

void tb_sleep_run(struct tb_app *a, const char *label, char *const *argv) {
    struct tb_sleep_job *job = NULL;
    for (size_t i = 0; job == NULL && i < TB_SLEEP_JOBS; i++) {
        if (a->sleep.jobs[i].pid == 0) {
            job = &a->sleep.jobs[i];
        }
    }
    if (job == NULL) {
        return; /* they are still busy with what was asked before */
    }
    pid_t pid = launch(a, argv, false);
    if (pid < 0 || tam_loop_add_child(a->loop, pid, on_job_exit, a) < 0) {
        notice(a, "Out of memory");
        return;
    }
    job->pid = pid;
    snprintf(job->label, sizeof(job->label), "%s", label);
}

void tb_sleep_idle(struct tb_app *a) {
    static char *const argv[] = {"tam-suspend-unless-stay-awake", NULL};
    tb_sleep_run(a, "Suspend", argv);
}

static void on_watcher_exit(pid_t pid, int status, void *data) {
    struct tb_app *a = data;
    if (a->sleep.watcher != pid) {
        return;
    }
    a->sleep.watcher = 0;
    notice(a, WIFEXITED(status) && WEXITSTATUS(status) == 127
        ? "Sleep will not lock the displays: tam-sleep-watch is not installed"
        : "Sleep will not lock the displays: tam-sleep-watch ended");
}

static void arm(struct tb_app *a) {
    /* Never due. Reading it fails with ECANCELED once the wall clock was set,
     * which the kernel also does on waking. */
    struct itimerspec never = {.it_value.tv_sec = (time_t)1 << 32};
    (void)timerfd_settime(a->sleep.resume_fd,
        TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &never, NULL);
}

static void on_clock_set(int fd, unsigned mask, void *data) {
    struct tb_app *a = data;
    uint64_t due;
    (void)mask;
    (void)!read(fd, &due, sizeof(due));
    arm(a);
    long long now = slept();
    bool woke = now - a->sleep.slept > 1000000; /* not just rounding */
    a->sleep.slept = now;
    if (woke && a->seat.session.active) {
        tb_seat_use(a, ~0u);
        tb_app_clock_start(a);
        tb_app_request_draw(a);
    }
}

void tb_sleep_start(struct tb_app *a) {
    struct tb_sleep *s = &a->sleep;
    static char *const argv[] = {"tam-sleep-watch", "tam-system-sleep-lock",
        NULL};
    if (s->watcher == 0 && a->desk.socket_path != NULL) {
        pid_t pid = launch(a, argv, true);
        if (pid > 0 && tam_loop_add_child(a->loop, pid, on_watcher_exit,
                a) == 0) {
            s->watcher = pid;
        }
    }
    if (s->resume_fd < 0) {
        s->slept = slept();
        s->resume_fd = timerfd_create(CLOCK_REALTIME,
            TFD_CLOEXEC | TFD_NONBLOCK);
        if (s->resume_fd >= 0) {
            arm(a);
            (void)tam_loop_watch(a->loop, s->resume_fd, TAM_FD_READ,
                on_clock_set, a);
        }
    }
}

void tb_sleep_stop(struct tb_app *a) {
    struct tb_sleep *s = &a->sleep;
    if (s->watcher > 0) {
        tam_loop_remove_child(a->loop, s->watcher);
        (void)kill(s->watcher, SIGTERM);
        while (waitpid(s->watcher, NULL, 0) < 0 && errno == EINTR) {
        }
        s->watcher = 0;
    }
    if (s->resume_fd >= 0) {
        tam_loop_unwatch(a->loop, s->resume_fd);
        close(s->resume_fd);
        s->resume_fd = -1;
    }
}
