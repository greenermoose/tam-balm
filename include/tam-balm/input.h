/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Keyboards and mice, through libinput, on devices borrowed from the login
 * session. Devices may come and go while we run. */
#ifndef TAM_BALM_INPUT_H
#define TAM_BALM_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <tam.h>

#define TB_INPUT_MAX_DEVICES 64
#define TB_INPUT_PATH_MAX 64

struct tb_session;
struct libinput;
struct libinput_device;

typedef void (*tb_input_key_fn)(void *ctx, uint32_t code, bool pressed);
/* A mouse wheel turned: 120 to a notch, positive towards the user. */
typedef void (*tb_input_wheel_fn)(void *ctx, int v120);
/* Continuous or two-finger scrolling: distance in pixels, positive towards
 * the user; 0 when the fingers lift or scrolling stops. */
typedef void (*tb_input_scroll_fn)(void *ctx, double dy);
/* A mouse moved, by so many pixels. */
typedef void (*tb_input_motion_fn)(void *ctx, double dx, double dy);
/* A device that says where it points, such as a virtual machine's mouse:
 * fractions from its top left. */
typedef void (*tb_input_jump_fn)(void *ctx, double fx, double fy);
/* A mouse button, numbered as in linux/input-event-codes.h, and when, in
 * milliseconds. */
typedef void (*tb_input_button_fn)(void *ctx, uint32_t button, bool pressed,
    uint32_t time);

struct tb_input_events {
    tb_input_key_fn key;
    tb_input_wheel_fn wheel;
    tb_input_scroll_fn scroll;
    tb_input_motion_fn motion;
    tb_input_jump_fn jump;
    tb_input_button_fn button;
};

struct tb_input_device {
    char path[TB_INPUT_PATH_MAX]; /* empty: the slot is free */
    struct libinput_device *dev;
};

struct tb_input {
    tam_loop_t *loop;
    struct tb_session *session;
    struct libinput *li;
    int uevent_fd;
    bool suspended;
    bool caps, num; /* keyboard lights */
    struct tb_input_device devices[TB_INPUT_MAX_DEVICES];
    const struct tb_input_events *events;
    void *ctx;
};

/* in must stay at the same address until tb_input_close(). */
int tb_input_open(struct tb_input *in, tam_loop_t *loop,
    struct tb_session *session, const struct tb_input_events *events,
    void *ctx, char *err, size_t errlen);
void tb_input_close(struct tb_input *in);

/* Around a VT switch: logind takes the devices back while we are away. */
void tb_input_suspend(struct tb_input *in);
void tb_input_resume(struct tb_input *in);

void tb_input_set_leds(struct tb_input *in, bool caps, bool num);

/* A message from udevd's netlink broadcast. Returns true for an input event
 * device that was added or removed. */
bool tb_input_parse_uevent(const char *buf, size_t len, bool *added,
    char *path, size_t path_size);

/* True when udevd has populated input-device metadata under data_dir
 * (defaults to "/run/udev/data" when NULL). Without it, libinput blocks for
 * several seconds per event node and refuses every keyboard. */
bool tb_input_udev_ready(const char *data_dir);

#endif
