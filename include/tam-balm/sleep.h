/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Sleeping and waking while tam-balm has the displays. tam-sleep-watch holds
 * back every sleep, also from the lid or the power key, until the displays
 * are covered. Idle suspend and the menu's sleep and power entries are the
 * desktop's own commands, which know about Stay Awake and hibernation. */
#ifndef TAM_BALM_SLEEP_H
#define TAM_BALM_SLEEP_H

#include <stdbool.h>
#include <sys/types.h>

struct tb_app;

#define TB_SLEEP_JOBS 4

/* A command that shows nothing itself. */
struct tb_sleep_job {
    pid_t pid;
    char label[48]; /* for the notice when it fails */
};

struct tb_sleep {
    pid_t watcher;   /* tam-sleep-watch */
    int resume_fd;   /* readable after waking, or a change of the clock */
    long long slept; /* ns this boot, when we last looked */
    struct tb_sleep_job jobs[TB_SLEEP_JOBS];
};

void tb_sleep_init(struct tb_sleep *s);
/* We have the displays: cover them before any sleep, light them after. */
void tb_sleep_start(struct tb_app *a);
/* We gave them up, or are ending. */
void tb_sleep_stop(struct tb_app *a);
/* Nobody has used any display for the time in idle.ini: suspend, unless Stay
 * Awake is on. */
void tb_sleep_idle(struct tb_app *a);
/* Run argv without a terminal; a notice says when it fails. */
void tb_sleep_run(struct tb_app *a, const char *label, char *const *argv);

#endif
