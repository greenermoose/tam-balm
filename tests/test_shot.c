/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/shot.h"

/* Decode a PNG file with pngtopnm and check every pixel against expected. */
static void check_png_pixels(const char *path, const uint8_t *expected,
    int width, int height) {
    char cmd[512];
    int n = snprintf(cmd, sizeof(cmd), "pngtopnm '%s'", path);
    CHECK(n > 0 && (size_t)n < sizeof(cmd));
    FILE *pipe = popen(cmd, "r");
    CHECK(pipe != NULL);
    if (pipe == NULL) {
        return;
    }
    char magic[8] = "";
    int pw = 0, ph = 0, maxval = 0;
    CHECK(fscanf(pipe, "%7s %d %d %d", magic, &pw, &ph, &maxval) == 4);
    CHECK(strcmp(magic, "P6") == 0);
    CHECK(pw == width && ph == height && maxval == 255);
    int sep = fgetc(pipe);
    CHECK(sep != EOF);
    size_t total = (size_t)width * (size_t)height * 3;
    uint8_t *got = malloc(total);
    CHECK(got != NULL);
    if (got != NULL) {
        size_t got_n = fread(got, 1, total, pipe);
        CHECK(got_n == total);
        CHECK(memcmp(got, expected, total) == 0);
        free(got);
    }
    CHECK(fgetc(pipe) == EOF);
    CHECK(pclose(pipe) == 0);
}

static void check_roundtrip(const char *dir, const char *name,
    const uint8_t *rgb, int width, int height) {
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    CHECK(n > 0 && (size_t)n < sizeof(path));
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    CHECK(fd >= 0);
    if (fd < 0) {
        return;
    }
    CHECK(tb_shot_write_png(fd, rgb, width, height) == 0);
    CHECK(close(fd) == 0);
    check_png_pixels(path, rgb, width, height);
    (void)unlink(path);
}

static void test_dir_precedence(void) {
    char *saved_shot = getenv("TAMLINUX_SCREENSHOT_DIR");
    char *saved_xdg = getenv("XDG_PICTURES_DIR");
    char *saved_home = getenv("HOME");
    saved_shot = saved_shot != NULL ? strdup(saved_shot) : NULL;
    saved_xdg = saved_xdg != NULL ? strdup(saved_xdg) : NULL;
    saved_home = saved_home != NULL ? strdup(saved_home) : NULL;

    setenv("TAMLINUX_SCREENSHOT_DIR", "/tmp/shot-a", 1);
    setenv("XDG_PICTURES_DIR", "/tmp/shot-b", 1);
    setenv("HOME", "/tmp/shot-home", 1);
    char *d = tb_shot_dir();
    CHECK(d != NULL && strcmp(d, "/tmp/shot-a") == 0);
    free(d);

    unsetenv("TAMLINUX_SCREENSHOT_DIR");
    d = tb_shot_dir();
    CHECK(d != NULL && strcmp(d, "/tmp/shot-b") == 0);
    free(d);

    setenv("XDG_PICTURES_DIR", "", 1);
    d = tb_shot_dir();
    CHECK(d != NULL && strcmp(d, "/tmp/shot-home/Pictures") == 0);
    free(d);

    unsetenv("HOME");
    unsetenv("XDG_PICTURES_DIR");
    CHECK(tb_shot_dir() == NULL);

    if (saved_shot != NULL) {
        setenv("TAMLINUX_SCREENSHOT_DIR", saved_shot, 1);
    } else {
        unsetenv("TAMLINUX_SCREENSHOT_DIR");
    }
    if (saved_xdg != NULL) {
        setenv("XDG_PICTURES_DIR", saved_xdg, 1);
    } else {
        unsetenv("XDG_PICTURES_DIR");
    }
    if (saved_home != NULL) {
        setenv("HOME", saved_home, 1);
    } else {
        unsetenv("HOME");
    }
    free(saved_shot);
    free(saved_xdg);
    free(saved_home);
}

static void test_create_and_copy(const char *root) {
    char sub[256];
    snprintf(sub, sizeof(sub), "%s/nested/shots", root);
    char p1[256], p2[256], err[160];
    struct tm tm = {
        .tm_year = 2026 - 1900,
        .tm_mon = 12 - 1,
        .tm_mday = 25,
        .tm_hour = 14,
        .tm_min = 5,
        .tm_sec = 9,
        .tm_isdst = -1,
    };
    time_t when = mktime(&tm);
    int fd1 = tb_shot_create(sub, when, p1, sizeof(p1), err, sizeof(err));
    CHECK(fd1 >= 0);
    int fd2 = tb_shot_create(sub, when, p2, sizeof(p2), err, sizeof(err));
    CHECK(fd2 >= 0);
    CHECK(strcmp(p1, p2) != 0);
    char prefix[300];
    snprintf(prefix, sizeof(prefix), "%s/screenshot-2026-12-25_14-05-09-", sub);
    CHECK(strncmp(p1, prefix, strlen(prefix)) == 0);
    CHECK(strlen(p1) == strlen(prefix) + 6 + 4);
    CHECK(strcmp(p1 + strlen(p1) - 4, ".png") == 0);
    struct stat st;
    CHECK(fstat(fd1, &st) == 0 && (st.st_mode & 0777) == 0600);
    close(fd1);
    close(fd2);
    (void)unlink(p1);
    (void)unlink(p2);
    (void)rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/nested", root);
    (void)rmdir(sub);

    /* XRGB8888 with pitch > width * 4. */
    uint32_t fb[2][5] = {
        {0xff112233u, 0x00445566u, 0xffabcdefu, 0xdeadbeefu, 0x12345678u},
        {0x00000000u, 0xffffffffu, 0x00ff0000u, 0xdeadbeefu, 0x87654321u},
    };
    uint8_t *rgb = tb_shot_copy_xrgb(fb, 3, 2, sizeof(fb[0]));
    CHECK(rgb != NULL);
    const uint8_t want[18] = {
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0xab, 0xcd, 0xef,
        0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00,
    };
    if (rgb != NULL) {
        CHECK(memcmp(rgb, want, sizeof(want)) == 0);
        free(rgb);
    }
    CHECK(tb_shot_copy_xrgb(fb, 0, 2, 16) == NULL);
    CHECK(tb_shot_copy_xrgb(fb, 3, 2, 8) == NULL);
}

static void test_png_images(const char *root) {
    /* 1x1 pixel. */
    const uint8_t one[3] = {0x1a, 0x1b, 0x26};
    check_roundtrip(root, "one", one, 1, 1);

    /* Solid background: exercises Up filter and long zero runs (> 258). */
    int sw = 300, sh = 120;
    uint8_t *solid = malloc((size_t)sw * (size_t)sh * 3);
    CHECK(solid != NULL);
    for (int i = 0; i < sw * sh; i++) {
        solid[i * 3 + 0] = 0x1a;
        solid[i * 3 + 1] = 0x1b;
        solid[i * 3 + 2] = 0x26;
    }
    check_roundtrip(root, "solid", solid, sw, sh);
    free(solid);

    /* Mixed terminal-like image: status bar, text-like noise, blank bands,
     * and gradient (large enough to span multiple 16 KB IDAT chunks). */
    int mw = 320, mh = 240;
    uint8_t *mix = malloc((size_t)mw * (size_t)mh * 3);
    CHECK(mix != NULL);
    uint32_t rng = 0x12345678u;
    for (int y = 0; y < mh; y++) {
        for (int x = 0; x < mw; x++) {
            uint8_t *p = mix + ((size_t)y * (size_t)mw + (size_t)x) * 3;
            if (y < 16) {
                /* Gray status bar with a highlight block. */
                uint8_t c = (x >= 10 && x < 40) ? 0xe0 : 0x50;
                p[0] = p[1] = p[2] = c;
            } else if (y >= 40 && y < 80) {
                /* Repeated blank rows (Up filter). */
                p[0] = 0x1a;
                p[1] = 0x1b;
                p[2] = 0x26;
            } else if (y >= 100 && y < 180) {
                /* High-entropy noise (all byte values 0..255 + multi-IDAT). */
                rng = rng * 1664525u + 1013904223u;
                p[0] = (uint8_t)(rng >> 24);
                p[1] = (uint8_t)(rng >> 16);
                p[2] = (uint8_t)(rng >> 8);
            } else {
                /* Smooth gradient (Sub filter). */
                p[0] = (uint8_t)(x & 0xff);
                p[1] = (uint8_t)(y & 0xff);
                p[2] = (uint8_t)((x + y) & 0xff);
            }
        }
    }
    check_roundtrip(root, "mixed", mix, mw, mh);
    free(mix);

    /* Invalid arguments. */
    CHECK(tb_shot_write_png(-1, one, 1, 1) < 0);
    CHECK(tb_shot_write_png(STDOUT_FILENO, NULL, 1, 1) < 0);
    CHECK(tb_shot_write_png(STDOUT_FILENO, one, 0, 1) < 0);
}

int main(void) {
    char root[] = "/tmp/tam-balm-shot-XXXXXX";
    CHECK(mkdtemp(root) != NULL);

    test_dir_precedence();
    test_create_and_copy(root);
    test_png_images(root);

    (void)rmdir(root);
    CHECK_DONE("test_shot");
}
