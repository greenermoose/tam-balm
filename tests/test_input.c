/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <arpa/inet.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/input.h"

static void touch(const char *dir, const char *name) {
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s", dir, name);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0);
    if (fd >= 0) {
        CHECK(close(fd) == 0);
    }
}

static void test_udev_ready(void) {
    CHECK(!tb_input_udev_ready("/nonexistent/tam-balm-udev-check"));
    char tmpl[] = "/tmp/tam-balm-udev-XXXXXX";
    char *dir = mkdtemp(tmpl);
    CHECK(dir != NULL);
    if (dir == NULL) {
        return;
    }
    CHECK(!tb_input_udev_ready(dir));
    touch(dir, "+dmi:id");
    touch(dir, "c226:0");
    touch(dir, "c13:");
    touch(dir, "c13:abc");
    CHECK(!tb_input_udev_ready(dir));
    touch(dir, "c13:64");
    CHECK(tb_input_udev_ready(dir));

    char path[256];
    static const char *const files[] = {
        "+dmi:id", "c226:0", "c13:", "c13:abc", "c13:64",
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, files[i]);
        (void)unlink(path);
    }
    (void)rmdir(dir);
}

/* Build a message as udevd sends it. */
static size_t message(char *buf, const char *props, size_t props_len) {
    uint32_t words[8] = {htonl(0xfeedcafeu), 40, 40, (uint32_t)props_len};
    memcpy(buf, "libudev", 8);
    memcpy(buf + 8, words, sizeof(words));
    memcpy(buf + 40, props, props_len);
    return 40 + props_len;
}

int main(void) {
    static const char add[] =
        "ACTION=add\0SUBSYSTEM=input\0DEVNAME=/dev/input/event7";
    static const char removed[] =
        "ACTION=remove\0SUBSYSTEM=input\0DEVNAME=/dev/input/event12";
    char buf[512], path[TB_INPUT_PATH_MAX];
    bool added = false;

    size_t len = message(buf, add, sizeof(add));
    CHECK(tb_input_parse_uevent(buf, len, &added, path, sizeof(path)));
    CHECK(added && strcmp(path, "/dev/input/event7") == 0);
    CHECK(!tb_input_parse_uevent(buf, len, &added, path, 8));

    /* Every cut-off message is refused, never read past its end. */
    for (size_t cut = 0; cut < len; cut++) {
        CHECK(!tb_input_parse_uevent(buf, cut, &added, path, sizeof(path)));
    }

    len = message(buf, removed, sizeof(removed));
    CHECK(tb_input_parse_uevent(buf, len, &added, path, sizeof(path)));
    CHECK(!added && strcmp(path, "/dev/input/event12") == 0);

    static const char *const others[] = {
        "ACTION=add\0SUBSYSTEM=drm\0DEVNAME=/dev/input/event7\0",
        "ACTION=add\0SUBSYSTEM=input\0DEVNAME=/dev/input/mouse0\0",
        "ACTION=add\0SUBSYSTEM=input\0DEVNAME=/dev/input/event\0",
        "ACTION=add\0SUBSYSTEM=input\0DEVNAME=/dev/input/event7/..\0",
        "ACTION=bind\0SUBSYSTEM=input\0DEVNAME=/dev/input/event7\0",
        "ACTION=add\0SUBSYSTEM=input\0DEVNAME=/etc/shadow_padding\0",
    };
    static const size_t lengths[] = {51, 53, 52, 56, 54, 55};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        len = message(buf, others[i], lengths[i]);
        CHECK(!tb_input_parse_uevent(buf, len, &added, path, sizeof(path)));
    }

    /* Wrong magic, and offsets that point outside the message. */
    len = message(buf, add, sizeof(add));
    buf[8] ^= 1;
    CHECK(!tb_input_parse_uevent(buf, len, &added, path, sizeof(path)));
    buf[8] ^= 1;
    uint32_t bad = 0xfffffff0u;
    memcpy(buf + 16, &bad, 4);
    CHECK(!tb_input_parse_uevent(buf, len, &added, path, sizeof(path)));
    test_udev_ready();
    CHECK_DONE("test_input");
}
