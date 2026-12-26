/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The hotplug listener follows tam-pane's: see UPSTREAM.md. */
#define _GNU_SOURCE /* struct ucred */
#include "tam-balm/input.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <libinput.h>
#include <linux/netlink.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "tam-balm/session.h"

/* udevd's group. The kernel's own (1) speaks too early: a device is not
 * usable until udevd has described it, and libinput would wait for that. */
#define UEVENT_GROUP_UDEV 2u
#define UDEV_MONITOR_MAGIC 0xfeedcafeu
#define UEVENT_BUF 8192
#define ABSOLUTE_RANGE 65536.0

static int open_restricted(const char *path, int flags, void *data) {
    struct tb_input *in = data;
    (void)flags;
    int fd = tb_session_take(in->session, path);
    return fd >= 0 ? fd : -errno;
}

static void close_restricted(int fd, void *data) {
    struct tb_input *in = data;
    tb_session_release(in->session, fd);
}

static const struct libinput_interface interface = {
    .open_restricted = open_restricted,
    .close_restricted = close_restricted,
};

/* Turn on tapping and disable-while-typing on devices that support them,
 * as tam-pane does. */
static void configure_device(struct libinput_device *dev) {
    if (libinput_device_config_tap_get_finger_count(dev) > 0) {
        (void)libinput_device_config_tap_set_enabled(dev,
            LIBINPUT_CONFIG_TAP_ENABLED);
    }
    if (libinput_device_config_dwt_is_available(dev)) {
        (void)libinput_device_config_dwt_set_enabled(dev,
            LIBINPUT_CONFIG_DWT_ENABLED);
    }
}

static void light_leds(struct tb_input *in, struct libinput_device *dev) {
    unsigned leds = 0;
    if (in->caps) {
        leds |= LIBINPUT_LED_CAPS_LOCK;
    }
    if (in->num) {
        leds |= LIBINPUT_LED_NUM_LOCK;
    }
    libinput_device_led_update(dev, (enum libinput_led)leds);
}

static struct tb_input_device *find_device(struct tb_input *in,
    const char *path) {
    for (size_t i = 0; i < TB_INPUT_MAX_DEVICES; i++) {
        if (strcmp(in->devices[i].path, path) == 0) {
            return &in->devices[i];
        }
    }
    return NULL;
}

static void add_device(struct tb_input *in, const char *path) {
    if (find_device(in, path) != NULL) {
        return;
    }
    struct tb_input_device *slot = find_device(in, "");
    if (slot == NULL) {
        fprintf(stderr, "tam-balm: too many input devices; ignoring %s\n",
            path);
        return;
    }
    /* NULL is normal: not every event device is a keyboard or pointer. */
    struct libinput_device *dev = libinput_path_add_device(in->li, path);
    if (dev != NULL) {
        snprintf(slot->path, sizeof(slot->path), "%s", path);
        slot->dev = libinput_device_ref(dev);
    }
}

static void forget_device(struct tb_input_device *slot) {
    if (slot->dev != NULL) {
        libinput_device_unref(slot->dev);
    }
    memset(slot, 0, sizeof(*slot));
}

static void remove_device(struct tb_input *in, const char *path) {
    struct tb_input_device *slot = find_device(in, path);
    if (path[0] != '\0' && slot != NULL) {
        libinput_path_remove_device(slot->dev);
        forget_device(slot);
    }
}

/* libinput makes a new object for every device when it resumes, so the one
 * we hold must follow, or a later unplug would not find it. */
static void track_device(struct tb_input *in, struct libinput_device *dev) {
    char path[TB_INPUT_PATH_MAX];
    int n = snprintf(path, sizeof(path), "/dev/input/%s",
        libinput_device_get_sysname(dev));
    if (n <= 0 || (size_t)n >= sizeof(path)) {
        return;
    }
    struct tb_input_device *slot = find_device(in, path);
    if (slot != NULL && slot->dev != dev) {
        libinput_device_unref(slot->dev);
        slot->dev = libinput_device_ref(dev);
    }
}

/* The same key on two keyboards is one key, and so with buttons: only the
 * first press and the last release count. held says how many are down. */
static bool counts(uint32_t held, bool pressed) {
    return held == (pressed ? 1u : 0u);
}

static void on_event(struct tb_input *in, struct libinput_event *ev) {
    enum libinput_event_type type = libinput_event_get_type(ev);
    switch (type) {
    case LIBINPUT_EVENT_DEVICE_ADDED: {
        struct libinput_device *dev = libinput_event_get_device(ev);
        track_device(in, dev);
        configure_device(dev);
        light_leds(in, dev);
        break;
    }
    case LIBINPUT_EVENT_KEYBOARD_KEY: {
        struct libinput_event_keyboard *key =
            libinput_event_get_keyboard_event(ev);
        bool pressed = libinput_event_keyboard_get_key_state(key) ==
            LIBINPUT_KEY_STATE_PRESSED;
        if (counts(libinput_event_keyboard_get_seat_key_count(key),
                pressed)) {
            in->events->key(in->ctx, libinput_event_keyboard_get_key(key),
                pressed);
        }
        break;
    }
    case LIBINPUT_EVENT_POINTER_MOTION: {
        struct libinput_event_pointer *p =
            libinput_event_get_pointer_event(ev);
        in->events->motion(in->ctx, libinput_event_pointer_get_dx(p),
            libinput_event_pointer_get_dy(p));
        break;
    }
    case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE: {
        struct libinput_event_pointer *p =
            libinput_event_get_pointer_event(ev);
        in->events->jump(in->ctx,
            libinput_event_pointer_get_absolute_x_transformed(p,
                ABSOLUTE_RANGE) / ABSOLUTE_RANGE,
            libinput_event_pointer_get_absolute_y_transformed(p,
                ABSOLUTE_RANGE) / ABSOLUTE_RANGE);
        break;
    }
    case LIBINPUT_EVENT_POINTER_BUTTON: {
        struct libinput_event_pointer *p =
            libinput_event_get_pointer_event(ev);
        bool pressed = libinput_event_pointer_get_button_state(p) ==
            LIBINPUT_BUTTON_STATE_PRESSED;
        if (counts(libinput_event_pointer_get_seat_button_count(p),
                pressed)) {
            in->events->button(in->ctx,
                libinput_event_pointer_get_button(p), pressed,
                libinput_event_pointer_get_time(p));
        }
        break;
    }
    case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL: {
        struct libinput_event_pointer *p =
            libinput_event_get_pointer_event(ev);
        if (libinput_event_pointer_has_axis(p,
                LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL)) {
            in->events->wheel(in->ctx,
                (int)libinput_event_pointer_get_scroll_value_v120(p,
                    LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL));
        }
        break;
    }
    case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
    case LIBINPUT_EVENT_POINTER_SCROLL_CONTINUOUS: {
        struct libinput_event_pointer *p =
            libinput_event_get_pointer_event(ev);
        if (libinput_event_pointer_has_axis(p,
                LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL) &&
            in->events->scroll != NULL) {
            in->events->scroll(in->ctx,
                libinput_event_pointer_get_scroll_value(p,
                    LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL));
        }
        break;
    }
    default:
        break;
    }
}

static void dispatch(struct tb_input *in) {
    if (libinput_dispatch(in->li) != 0) {
        return;
    }
    struct libinput_event *ev;
    while ((ev = libinput_get_event(in->li)) != NULL) {
        on_event(in, ev);
        libinput_event_destroy(ev);
    }
}

static void on_libinput(int fd, unsigned mask, void *data) {
    struct tb_input *in = data;
    if (mask & TAM_FD_ERROR) {
        tam_loop_unwatch(in->loop, fd);
        return;
    }
    dispatch(in);
}

static bool event_node(const char *name) {
    if (strncmp(name, "event", 5) != 0 || name[5] == '\0') {
        return false;
    }
    return name[5 + strspn(name + 5, "0123456789")] == '\0' &&
        strlen(name) < 16;
}

/* Match our devices to what is in /dev/input now. */
static void rescan(struct tb_input *in) {
    DIR *dir = opendir("/dev/input");
    if (dir == NULL) {
        return;
    }
    bool present[TB_INPUT_MAX_DEVICES] = {false};
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (!event_node(de->d_name)) {
            continue;
        }
        char path[TB_INPUT_PATH_MAX];
        snprintf(path, sizeof(path), "/dev/input/%.15s", de->d_name);
        add_device(in, path);
        struct tb_input_device *slot = find_device(in, path);
        if (slot != NULL) {
            present[slot - in->devices] = true;
        }
    }
    closedir(dir);
    for (size_t i = 0; i < TB_INPUT_MAX_DEVICES; i++) {
        if (in->devices[i].path[0] != '\0' && !present[i]) {
            remove_device(in, in->devices[i].path);
        }
    }
    dispatch(in);
}

struct monitor_header {
    char prefix[8];
    uint32_t magic; /* big-endian; the rest are in host order */
    uint32_t header_size;
    uint32_t properties_off;
    uint32_t properties_len;
    uint32_t filters[4];
};

bool tb_input_parse_uevent(const char *buf, size_t len, bool *added,
    char *path, size_t path_size) {
    struct monitor_header hdr;
    if (len < sizeof(hdr)) {
        return false;
    }
    memcpy(&hdr, buf, sizeof(hdr));
    if (memcmp(hdr.prefix, "libudev", 8) != 0 ||
        ntohl(hdr.magic) != UDEV_MONITOR_MAGIC ||
        hdr.properties_off < sizeof(hdr) || hdr.properties_off > len ||
        hdr.properties_len > len - hdr.properties_off) {
        return false;
    }
    const char *p = buf + hdr.properties_off;
    const char *end = p + hdr.properties_len;
    const char *action = "", *subsystem = "", *devname = "";
    while (p < end) {
        const char *nul = memchr(p, '\0', (size_t)(end - p));
        if (nul == NULL) {
            return false;
        }
        if (strncmp(p, "ACTION=", 7) == 0) {
            action = p + 7;
        } else if (strncmp(p, "SUBSYSTEM=", 10) == 0) {
            subsystem = p + 10;
        } else if (strncmp(p, "DEVNAME=", 8) == 0) {
            devname = p + 8;
        }
        p = nul + 1;
    }
    *added = strcmp(action, "add") == 0;
    if ((!*added && strcmp(action, "remove") != 0) ||
        strcmp(subsystem, "input") != 0 ||
        strncmp(devname, "/dev/input/", 11) != 0 ||
        !event_node(devname + 11)) {
        return false;
    }
    int n = snprintf(path, path_size, "%s", devname);
    return n > 0 && (size_t)n < path_size;
}

/* Read one message. Returns its length, 0 for one to ignore, -1 when there
 * are no more. Sets lost when the kernel had to drop some. Only root may
 * speak for udevd. */
static ssize_t read_uevent(int fd, char *buf, size_t size, bool *lost) {
    struct sockaddr_nl from = {0};
    struct iovec iov = {.iov_base = buf, .iov_len = size};
    union {
        struct cmsghdr align;
        char space[CMSG_SPACE(sizeof(struct ucred))];
    } control;
    struct msghdr msg = {
        .msg_name = &from, .msg_namelen = sizeof(from), .msg_iov = &iov,
        .msg_iovlen = 1, .msg_control = &control,
        .msg_controllen = sizeof(control),
    };
    ssize_t n;
    do {
        n = recvmsg(fd, &msg, 0);
    } while (n < 0 && errno == EINTR);
    if (n < 0) {
        *lost |= errno == ENOBUFS;
        return errno == ENOBUFS ? 0 : -1;
    }
    struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
    if ((msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) != 0 ||
        from.nl_groups != UEVENT_GROUP_UDEV || from.nl_pid == 0 ||
        cm == NULL || cm->cmsg_level != SOL_SOCKET ||
        cm->cmsg_type != SCM_CREDENTIALS) {
        return 0;
    }
    struct ucred cred;
    memcpy(&cred, CMSG_DATA(cm), sizeof(cred));
    return cred.uid == 0 ? n : 0;
}

static void on_uevent(int fd, unsigned mask, void *data) {
    struct tb_input *in = data;
    if (mask & TAM_FD_ERROR) {
        tam_loop_unwatch(in->loop, fd);
        return;
    }
    char buf[UEVENT_BUF];
    bool lost = false;
    for (int i = 0; i < 16; i++) {
        ssize_t n = read_uevent(fd, buf, sizeof(buf), &lost);
        if (n < 0) {
            break;
        }
        bool added;
        char path[TB_INPUT_PATH_MAX];
        /* While suspended, resuming rescans everything anyway. */
        if (in->suspended || n == 0 ||
            !tb_input_parse_uevent(buf, (size_t)n, &added, path,
                sizeof(path))) {
            continue;
        }
        if (added) {
            add_device(in, path);
        } else {
            remove_device(in, path);
        }
        dispatch(in);
    }
    if (lost && !in->suspended) {
        rescan(in); /* one of the lost messages may have been a keyboard's */
    }
}

static int open_uevents(void) {
    int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
        NETLINK_KOBJECT_UEVENT);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_nl addr = {
        .nl_family = AF_NETLINK, .nl_groups = UEVENT_GROUP_UDEV,
    };
    int on = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &on, sizeof(on)) < 0 ||
        bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Linux input char devices have major 13; udevd records their tags in
 * /run/udev/data/c13:<minor>. */
bool tb_input_udev_ready(const char *data_dir) {
    const char *path = data_dir != NULL ? data_dir : "/run/udev/data";
    DIR *dir = opendir(path);
    if (dir == NULL) {
        return false;
    }
    bool found = false;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        const char *name = de->d_name;
        if (strncmp(name, "c13:", 4) == 0 && name[4] != '\0' &&
            name[4 + strspn(name + 4, "0123456789")] == '\0') {
            found = true;
            break;
        }
    }
    closedir(dir);
    return found;
}

int tb_input_open(struct tb_input *in, tam_loop_t *loop,
    struct tb_session *session, const struct tb_input_events *events,
    void *ctx, char *err, size_t errlen) {
    memset(in, 0, sizeof(*in));
    in->loop = loop;
    in->session = session;
    in->events = events;
    in->ctx = ctx;
    in->uevent_fd = -1;
    if (!tb_input_udev_ready(NULL)) {
        snprintf(err, errlen,
            "udevd is not running (no input metadata in /run/udev/data); "
            "libinput needs udevd to open keyboards");
        return -1;
    }
    in->li = libinput_path_create_context(&interface, in);
    if (in->li == NULL ||
        tam_loop_watch(loop, libinput_get_fd(in->li), TAM_FD_READ,
            on_libinput, in) < 0) {
        snprintf(err, errlen, "cannot start libinput");
        tb_input_close(in);
        return -1;
    }
    /* Listen before looking, so a device plugged in between is not missed. */
    in->uevent_fd = open_uevents();
    if (in->uevent_fd >= 0) {
        (void)tam_loop_watch(loop, in->uevent_fd, TAM_FD_READ, on_uevent, in);
    }
    rescan(in);
    bool any = false;
    for (size_t i = 0; i < TB_INPUT_MAX_DEVICES; i++) {
        any = any || (in->devices[i].dev != NULL &&
            libinput_device_has_capability(in->devices[i].dev,
                LIBINPUT_DEVICE_CAP_KEYBOARD));
    }
    if (!any) {
        /* Taking the screen with no way to type would trap the user. */
        snprintf(err, errlen, "no keyboard could be opened");
        tb_input_close(in);
        return -1;
    }
    return 0;
}

void tb_input_close(struct tb_input *in) {
    if (in->uevent_fd >= 0) {
        tam_loop_unwatch(in->loop, in->uevent_fd);
        close(in->uevent_fd);
        in->uevent_fd = -1;
    }
    for (size_t i = 0; i < TB_INPUT_MAX_DEVICES; i++) {
        forget_device(&in->devices[i]);
    }
    if (in->li != NULL) {
        tam_loop_unwatch(in->loop, libinput_get_fd(in->li));
        libinput_unref(in->li);
        in->li = NULL;
    }
}

void tb_input_suspend(struct tb_input *in) {
    if (!in->suspended) {
        in->suspended = true;
        libinput_suspend(in->li);
        dispatch(in); /* the releases of keys that were held */
    }
}

void tb_input_resume(struct tb_input *in) {
    if (!in->suspended) {
        return;
    }
    in->suspended = false;
    if (libinput_resume(in->li) != 0) {
        fprintf(stderr, "tam-balm: some input devices did not come back\n");
    }
    rescan(in);
}

void tb_input_set_leds(struct tb_input *in, bool caps, bool num) {
    in->caps = caps;
    in->num = num;
    for (size_t i = 0; i < TB_INPUT_MAX_DEVICES; i++) {
        if (in->devices[i].dev != NULL) {
            light_leds(in, in->devices[i].dev);
        }
    }
}
