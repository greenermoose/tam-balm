/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The graphics card: which displays are plugged in, the buffers we draw for
 * them, and putting those buffers on screen. Drawing is done by the CPU into
 * buffers the kernel provides; there is no GPU library. */
#ifndef TAM_BALM_CARD_H
#define TAM_BALM_CARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam_kms.h>

#include "tam-balm/order.h"

#define TB_CARD_MAX_OUTPUTS 8

struct tb_output {
    uint32_t connector_id;
    char name[40];
    uint32_t mm_width, mm_height;
    struct tam_kms_mode mode;
    struct tam_kms_blob mode_blob;
    uint32_t crtc_id, plane_id; /* 0 until the display is lit */
    struct tam_kms_dumb buf[2];
    uint32_t generation;    /* new each time the buffers are made */
    int front;         /* the buffer on screen, or that will be */
    bool lit;          /* front is on screen */
    bool flip_pending; /* the other buffer is on its way to the screen */
    bool blank;        /* to be turned off; see idle.h */
    uint64_t used_at;  /* when the user last used it, in ms; 0: not yet */
    uint32_t flip_serial;
};

struct tb_card {
    int fd;
    tam_kms_ioctl_fn ioctl_fn;
    void *ioctl_ctx;
    bool active; /* our VT is in front, so we may touch the displays */
    struct tam_kms_snapshot *snap;
    struct tam_kms_request *req;
    struct tb_output outputs[TB_CARD_MAX_OUTPUTS];
    size_t count;
    uint32_t generation;
};

enum tb_light {
    TB_LIGHT_OK = 0,
    TB_LIGHT_WAIT, /* not ours yet; try again when logind gives the card back */
    TB_LIGHT_FAILED
};

/* fd stays the caller's. ioctl_fn NULL uses ioctl(2); tests pass a fake. */
int tb_card_init(struct tb_card *c, int fd, tam_kms_ioctl_fn ioctl_fn,
    void *ioctl_ctx, char *err, size_t errlen);
/* Free the buffers. Leaves the last picture up until the card is closed. */
void tb_card_free(struct tb_card *c);

/* Find a connected display and make its buffers: the one called name, or
 * the one with the most pixels when name is NULL. Returns 0 or -1. */
int tb_card_open_output(struct tb_card *c, const char *name, char *err,
    size_t errlen);

/* Make buffers for every connected display, left to right: the names in
 * order first, then the rest as the kernel lists them. A display that cannot
 * be set up is reported on stderr and left out. Returns 0, or -1 when there
 * is none. */
int tb_card_open_all(struct tb_card *c, const struct tb_order *order,
    char *err, size_t errlen);

/* Read the displays again and make the outputs match: every usable one, in
 * the order tb_card_open_all() uses, or only the one called only when that
 * is not NULL. An output whose display and mode are unchanged keeps its
 * buffers. Sets changed when any was added, dropped, remade or moved. May
 * leave no output at all. Returns -1, changing nothing, when the displays
 * cannot be read. Call tb_card_light() afterwards. */
int tb_card_sync(struct tb_card *c, const char *only,
    const struct tb_order *order, bool *changed, char *err, size_t errlen);
/* Give up the output for this connector. */
void tb_card_drop(struct tb_card *c, uint32_t connector_id);

/* Which buffer to draw into now: 0 or 1, or -1 while the display is busy or
 * not ours. After -1, wait for tb_card_on_flip() or tb_card_light(). */
int tb_card_draw_index(const struct tb_card *c, const struct tb_output *o);
/* Put the buffer from tb_card_draw_index() on screen at the next refresh.
 * Before the display is lit this does nothing. Returns 0 or -1. */
int tb_card_present(struct tb_card *c, struct tb_output *o);

/* Set every display's mode, showing its front buffer, and turn off every
 * display that is blank or has no output here. Used at start, after a VT
 * switch and when a display blanks or wakes. */
enum tb_light tb_card_light(struct tb_card *c, char *err, size_t errlen);

/* Our VT went away. Nothing is sent to the card until tb_card_light(). */
void tb_card_pause(struct tb_card *c);
void tb_card_resume(struct tb_card *c);

/* A page-flip event from the kernel. Returns the output it completed, or
 * NULL for an event we no longer wait for. */
struct tb_output *tb_card_on_flip(struct tb_card *c, uint64_t user_data);

/* Dots per inch from the display's own size, between 96 and 240; 96 when the
 * display does not say, or says something impossible. */
int tb_output_dpi(const struct tb_output *o);

#endif
