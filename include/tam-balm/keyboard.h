/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What a key does: ours, the answer to a question, or the program's. keys.h
 * says which keys are ours. */
#ifndef TAM_BALM_KEYBOARD_H
#define TAM_BALM_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

#include <tam_vte_keys.h>

#include "tam-balm/config.h"
#include "tam-balm/keys.h"

struct tb_app;

struct tb_keyboard {
    struct tam_vte_kbd kbd;
    int repeat_timer;
    uint32_t repeat_code;
    struct tb_repeat repeat; /* the defaults until main reads the file */
    unsigned char ours[TAM_VTE_KEY_COUNT / 8]; /* held keys we kept */
};

/* With the layout called layout, or the usual one when that is NULL. */
void tb_keyboard_init(struct tb_keyboard *k, const char *layout);

/* A key went down or up. ctx is the struct tb_app; see input.h. */
void tb_keyboard_key(void *ctx, uint32_t code, bool pressed);
/* We will not hear the held keys go up: forget them. */
void tb_keyboard_leave(struct tb_app *a);
/* A held key must not go on repeating, such as into another terminal. */
void tb_keyboard_stop_repeat(struct tb_app *a);

/* Do what one of our keys does. */
void tb_keyboard_run(struct tb_app *a, struct tb_action action);
/* The macros were read again. Says so on the status line when they have a
 * mistake. ctx is the struct tb_app. */
void tb_keyboard_macros_changed(void *ctx);
/* Put what was last marked into the terminal with the keyboard. */
void tb_keyboard_paste(struct tb_app *a);

#endif
