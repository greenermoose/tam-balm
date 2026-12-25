/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/shot.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <tam.h>

char *tb_shot_dir(void) {
    const char *env = getenv("TAMLINUX_SCREENSHOT_DIR");
    if (env != NULL && env[0] != '\0') {
        return strdup(env);
    }
    env = getenv("XDG_PICTURES_DIR");
    if (env != NULL && env[0] != '\0') {
        return strdup(env);
    }
    const char *home = getenv("HOME");
    if (home != NULL && home[0] != '\0') {
        return tam_path_join(home, "Pictures");
    }
    errno = ENOENT;
    return NULL;
}

int tb_shot_create(const char *dir, time_t now, char *path_out,
    size_t path_len, char *err, size_t errlen) {
    char *owned = NULL;
    if (dir == NULL) {
        owned = tb_shot_dir();
        if (owned == NULL) {
            snprintf(err, errlen, "no screenshot directory");
            return -1;
        }
        dir = owned;
    }
    if (!tam_fs_mkdir_p(dir, 0755)) {
        int saved = errno;
        snprintf(err, errlen, "cannot create %.120s: %.80s", dir,
            strerror(saved));
        free(owned);
        errno = saved;
        return -1;
    }
    time_t ts = now != 0 ? now : time(NULL);
    struct tm tm;
    if (localtime_r(&ts, &tm) == NULL) {
        int saved = errno;
        snprintf(err, errlen, "cannot format time");
        free(owned);
        errno = saved;
        return -1;
    }
    char stamp[32];
    if (strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tm) == 0) {
        snprintf(err, errlen, "cannot format time");
        free(owned);
        errno = EINVAL;
        return -1;
    }
    size_t dlen = strlen(dir);
    while (dlen > 1 && dir[dlen - 1] == '/') {
        dlen--;
    }
    int n = snprintf(path_out, path_len, "%.*s%sscreenshot-%s-XXXXXX.png",
        (int)dlen, dir, dlen == 1 && dir[0] == '/' ? "" : "/", stamp);
    free(owned);
    if (n < 0 || (size_t)n >= path_len) {
        snprintf(err, errlen, "screenshot path is too long");
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = mkstemps(path_out, 4);
    if (fd < 0) {
        int saved = errno;
        snprintf(err, errlen, "cannot create screenshot: %.120s",
            strerror(saved));
        errno = saved;
        return -1;
    }
    int flags = fcntl(fd, F_GETFD, 0);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
    return fd;
}

uint8_t *tb_shot_copy_xrgb(const void *map, int width, int height,
    size_t pitch) {
    if (map == NULL || width <= 0 || height <= 0 ||
        pitch < (size_t)width * 4) {
        errno = EINVAL;
        return NULL;
    }
    size_t pixels = (size_t)width * (size_t)height;
    if (pixels / (size_t)width != (size_t)height || pixels > SIZE_MAX / 3) {
        errno = ENOMEM;
        return NULL;
    }
    uint8_t *rgb = malloc(pixels * 3);
    if (rgb == NULL) {
        return NULL;
    }
    const uint8_t *base = map;
    uint8_t *dst = rgb;
    for (int y = 0; y < height; y++) {
        const uint32_t *src =
            (const uint32_t *)(const void *)(base + (size_t)y * pitch);
        for (int x = 0; x < width; x++) {
            uint32_t px = src[x];
            *dst++ = (uint8_t)(px >> 16);
            *dst++ = (uint8_t)(px >> 8);
            *dst++ = (uint8_t)px;
        }
    }
    return rgb;
}

/* ---- Minimal PNG writer (Sub/Up row filter + fixed Huffman DEFLATE) ---- */

static void be32(uint8_t out[4], uint32_t v) {
    out[0] = (uint8_t)(v >> 24);
    out[1] = (uint8_t)(v >> 16);
    out[2] = (uint8_t)(v >> 8);
    out[3] = (uint8_t)v;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *buf, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0 ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

static int write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n > 0) {
            p += (size_t)n;
            len -= (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return -1;
        }
    }
    return 0;
}

static int write_chunk(int fd, const char type[4], const uint8_t *data,
    size_t len) {
    uint8_t head[8];
    be32(head, (uint32_t)len);
    memcpy(head + 4, type, 4);
    uint32_t crc = crc32_update(0, head + 4, 4);
    if (len > 0) {
        crc = crc32_update(crc, data, len);
    }
    uint8_t tail[4];
    be32(tail, crc);
    if (write_all(fd, head, sizeof(head)) < 0 ||
        (len > 0 && write_all(fd, data, len) < 0) ||
        write_all(fd, tail, sizeof(tail)) < 0) {
        return -1;
    }
    return 0;
}

struct png_stream {
    int fd;
    uint8_t buf[16384];
    size_t len;
    uint32_t bits;
    int nbits;
    uint32_t s1, s2;
    int prev;
    unsigned run;
    bool failed;
    int err;
};

static void flush_idat(struct png_stream *s) {
    if (s->failed || s->len == 0) {
        return;
    }
    if (write_chunk(s->fd, "IDAT", s->buf, s->len) < 0) {
        s->failed = true;
        s->err = errno;
    }
    s->len = 0;
}

static void emit_byte(struct png_stream *s, uint8_t b) {
    if (s->failed) {
        return;
    }
    s->buf[s->len++] = b;
    if (s->len == sizeof(s->buf)) {
        flush_idat(s);
    }
}

static void put_bits(struct png_stream *s, uint32_t val, int n) {
    s->bits |= (val & ((1u << n) - 1u)) << s->nbits;
    s->nbits += n;
    while (s->nbits >= 8) {
        emit_byte(s, (uint8_t)(s->bits & 0xffu));
        s->bits >>= 8;
        s->nbits -= 8;
    }
}

static void put_huff(struct png_stream *s, uint32_t code, int n) {
    uint32_t rev = 0;
    for (int i = 0; i < n; i++) {
        rev = (rev << 1) | ((code >> i) & 1u);
    }
    put_bits(s, rev, n);
}

static void put_sym(struct png_stream *s, unsigned sym) {
    if (sym <= 143u) {
        put_huff(s, 0x30u + sym, 8);
    } else if (sym <= 255u) {
        put_huff(s, 0x190u + (sym - 144u), 9);
    } else if (sym <= 279u) {
        put_huff(s, sym - 256u, 7);
    } else {
        put_huff(s, 0xc0u + (sym - 280u), 8);
    }
}

static void put_run(struct png_stream *s, unsigned count) {
    static const uint16_t base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10,
        11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115,
        131, 163, 195, 227, 258
    };
    static const uint8_t extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0,
        1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4,
        5, 5, 5, 5, 0
    };
    unsigned idx = 28;
    while (idx > 0 && base[idx] > count) {
        idx--;
    }
    put_sym(s, 257u + idx);
    if (extra[idx] > 0) {
        put_bits(s, count - base[idx], extra[idx]);
    }
    /* Distance code 0 = distance 1 (repeat the preceding byte). */
    put_bits(s, 0, 5);
}

static void flush_run(struct png_stream *s) {
    while (s->run >= 3u) {
        unsigned take = s->run > 258u ? 258u : s->run;
        put_run(s, take);
        s->run -= take;
    }
    while (s->run > 0u) {
        put_sym(s, (unsigned)s->prev);
        s->run--;
    }
}

static void feed_byte(struct png_stream *s, uint8_t b) {
    s->s1 += b;
    if (s->s1 >= 65521u) {
        s->s1 -= 65521u;
    }
    s->s2 += s->s1;
    if (s->s2 >= 65521u) {
        s->s2 -= 65521u;
    }
    if ((int)b == s->prev) {
        s->run++;
        if (s->run == 258u) {
            put_run(s, 258u);
            s->run = 0;
        }
        return;
    }
    flush_run(s);
    put_sym(s, b);
    s->prev = b;
}

int tb_shot_write_png(int fd, const uint8_t *rgb, int width, int height) {
    if (fd < 0 || rgb == NULL || width <= 0 || height <= 0) {
        errno = EINVAL;
        return -1;
    }
    static const uint8_t sig[8] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'
    };
    if (write_all(fd, sig, sizeof(sig)) < 0) {
        return -1;
    }
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)width);
    be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 2;  /* truecolor RGB */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filter */
    ihdr[12] = 0; /* no interlace */
    if (write_chunk(fd, "IHDR", ihdr, sizeof(ihdr)) < 0) {
        return -1;
    }

    struct png_stream s = {
        .fd = fd,
        .s1 = 1,
        .s2 = 0,
        .prev = -1,
    };
    /* zlib header: CMF=0x78 (DEFLATE, 32K window), FLG=0x01 (FCHECK). */
    emit_byte(&s, 0x78);
    emit_byte(&s, 0x01);
    /* Final DEFLATE block (BFINAL=1) with fixed Huffman codes (BTYPE=01). */
    put_bits(&s, 0x03u, 3);

    size_t row_bytes = (size_t)width * 3;
    for (int y = 0; y < height && !s.failed; y++) {
        const uint8_t *row = rgb + (size_t)y * row_bytes;
        if (y > 0 && memcmp(row, row - row_bytes, row_bytes) == 0) {
            /* Filter 2 (Up): identical to the previous row, so all zeros. */
            feed_byte(&s, 2);
            for (size_t i = 0; i < row_bytes; i++) {
                feed_byte(&s, 0);
            }
        } else {
            /* Filter 1 (Sub): horizontal runs of a color become zero runs. */
            feed_byte(&s, 1);
            for (size_t i = 0; i < row_bytes; i++) {
                uint8_t left = i >= 3 ? row[i - 3] : 0;
                feed_byte(&s, (uint8_t)(row[i] - left));
            }
        }
    }
    flush_run(&s);
    put_sym(&s, 256u); /* end of block */
    if (s.nbits > 0) {
        emit_byte(&s, (uint8_t)(s.bits & 0xffu));
        s.bits = 0;
        s.nbits = 0;
    }
    uint8_t adler[4];
    be32(adler, (s.s2 << 16) | s.s1);
    for (size_t i = 0; i < 4; i++) {
        emit_byte(&s, adler[i]);
    }
    flush_idat(&s);
    if (s.failed) {
        errno = s.err;
        return -1;
    }
    return write_chunk(fd, "IEND", NULL, 0);
}
