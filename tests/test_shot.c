/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/shot.h"

/* Self-contained PNG decoder (IHDR, CRC-32, zlib Adler-32, RFC 1951 stored
 * and fixed-Huffman DEFLATE, None/Sub/Up row unfilters) so pixel-for-pixel
 * verification works on Alpine/musl without netpbm/pngtopnm. */
static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
        ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t png_crc32(const uint8_t *buf, size_t len) {
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ ((crc & 1u) != 0 ? 0xedb88320u : 0u);
        }
    }
    return ~crc;
}

static uint32_t png_adler32(const uint8_t *buf, size_t len) {
    uint32_t s1 = 1, s2 = 0;
    for (size_t i = 0; i < len; i++) {
        s1 = (s1 + buf[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

struct bit_reader {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    uint32_t bits;
    int nbits;
};

static bool br_need(struct bit_reader *br, int n) {
    while (br->nbits < n) {
        if (br->pos >= br->len) {
            return false;
        }
        br->bits |= (uint32_t)br->buf[br->pos++] << br->nbits;
        br->nbits += 8;
    }
    return true;
}

static uint32_t br_take(struct bit_reader *br, int n, bool *ok) {
    if (!*ok || !br_need(br, n)) {
        *ok = false;
        return 0;
    }
    uint32_t v = br->bits & ((1u << n) - 1u);
    br->bits >>= n;
    br->nbits -= n;
    return v;
}

static uint32_t rev_bits(uint32_t v, int n) {
    uint32_t r = 0;
    for (int i = 0; i < n; i++) {
        r = (r << 1) | ((v >> i) & 1u);
    }
    return r;
}

/* Decode one RFC 1951 fixed-Huffman literal/length symbol (0..287). */
static int decode_fixed_lit(struct bit_reader *br, bool *ok) {
    uint32_t code = 0;
    for (int len = 1; len <= 9; len++) {
        code = (code << 1) | br_take(br, 1, ok);
        if (!*ok) {
            return -1;
        }
        if (len == 7 && code <= 23u) {
            return (int)(256u + code);
        }
        if (len == 8) {
            if (code >= 48u && code <= 191u) {
                return (int)(code - 48u);
            }
            if (code >= 192u && code <= 199u) {
                return (int)(280u + (code - 192u));
            }
        }
        if (len == 9 && code >= 400u && code <= 511u) {
            return (int)(144u + (code - 400u));
        }
    }
    *ok = false;
    return -1;
}

static bool inflate_zlib(const uint8_t *z, size_t zlen, uint8_t *out,
    size_t out_len) {
    static const uint16_t len_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
    };
    static const uint8_t len_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
    };
    static const uint16_t dist_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
        8193, 12289, 16385, 24577,
    };
    static const uint8_t dist_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
    };
    if (zlen < 6 || (z[0] & 0x0fu) != 8u || (z[1] & 0x20u) != 0 ||
        (((uint32_t)z[0] * 256u + z[1]) % 31u) != 0) {
        return false;
    }
    struct bit_reader br = {.buf = z + 2, .len = zlen - 6};
    size_t produced = 0;
    bool ok = true;
    uint32_t bfinal = 0;
    while (ok && !bfinal) {
        bfinal = br_take(&br, 1, &ok);
        uint32_t btype = br_take(&br, 2, &ok);
        if (!ok) {
            return false;
        }
        if (btype == 0) {
            br.bits = 0;
            br.nbits = 0;
            if (br.pos + 4 > br.len) {
                return false;
            }
            uint16_t len = (uint16_t)(br.buf[br.pos] |
                ((uint16_t)br.buf[br.pos + 1] << 8));
            uint16_t nlen = (uint16_t)(br.buf[br.pos + 2] |
                ((uint16_t)br.buf[br.pos + 3] << 8));
            br.pos += 4;
            if ((uint16_t)(len ^ nlen) != 0xffffu ||
                br.pos + len > br.len || produced + len > out_len) {
                return false;
            }
            memcpy(out + produced, br.buf + br.pos, len);
            br.pos += len;
            produced += len;
        } else if (btype == 1) {
            for (;;) {
                int sym = decode_fixed_lit(&br, &ok);
                if (!ok || sym < 0) {
                    return false;
                }
                if (sym < 256) {
                    if (produced >= out_len) {
                        return false;
                    }
                    out[produced++] = (uint8_t)sym;
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    size_t l = (size_t)len_base[sym - 257] +
                        br_take(&br, len_extra[sym - 257], &ok);
                    uint32_t dcode = rev_bits(br_take(&br, 5, &ok), 5);
                    if (!ok || dcode >= 30u) {
                        return false;
                    }
                    size_t d = (size_t)dist_base[dcode] +
                        br_take(&br, dist_extra[dcode], &ok);
                    if (!ok || d == 0 || d > produced ||
                        produced + l > out_len) {
                        return false;
                    }
                    for (size_t k = 0; k < l; k++) {
                        out[produced] = out[produced - d];
                        produced++;
                    }
                } else {
                    return false;
                }
            }
        } else {
            return false;
        }
    }
    return ok && produced == out_len &&
        png_adler32(out, out_len) == read_be32(z + zlen - 4);
}

static void check_png_builtin(const char *path, const uint8_t *expected,
    int width, int height) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    CHECK(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    CHECK(sz > 8);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    if (sz <= 8) {
        fclose(f);
        return;
    }
    uint8_t *raw = malloc((size_t)sz);
    uint8_t *idat = malloc((size_t)sz);
    CHECK(raw != NULL && idat != NULL);
    if (raw == NULL || idat == NULL) {
        free(raw);
        free(idat);
        fclose(f);
        return;
    }
    CHECK(fread(raw, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    CHECK(memcmp(raw, sig, 8) == 0);

    size_t pos = 8, idat_len = 0;
    bool saw_ihdr = false, saw_iend = false;
    while (pos + 12 <= (size_t)sz) {
        uint32_t clen = read_be32(raw + pos);
        const uint8_t *ctype = raw + pos + 4;
        const uint8_t *cdata = raw + pos + 8;
        if (pos + 12 + clen > (size_t)sz) {
            break;
        }
        uint32_t crc = read_be32(cdata + clen);
        CHECK(png_crc32(ctype, 4 + clen) == crc);
        if (memcmp(ctype, "IHDR", 4) == 0) {
            saw_ihdr = true;
            CHECK(clen == 13);
            CHECK(read_be32(cdata) == (uint32_t)width);
            CHECK(read_be32(cdata + 4) == (uint32_t)height);
            CHECK(cdata[8] == 8 && cdata[9] == 2 &&
                cdata[10] == 0 && cdata[11] == 0 && cdata[12] == 0);
        } else if (memcmp(ctype, "IDAT", 4) == 0) {
            memcpy(idat + idat_len, cdata, clen);
            idat_len += clen;
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            saw_iend = true;
            CHECK(clen == 0);
        }
        pos += 12 + clen;
    }
    CHECK(saw_ihdr && saw_iend && pos == (size_t)sz);

    size_t stride = (size_t)width * 3;
    size_t scan_len = (stride + 1) * (size_t)height;
    uint8_t *scan = malloc(scan_len);
    uint8_t *got = malloc(stride * (size_t)height);
    CHECK(scan != NULL && got != NULL);
    if (scan != NULL && got != NULL) {
        CHECK(inflate_zlib(idat, idat_len, scan, scan_len));
        for (int y = 0; y < height; y++) {
            const uint8_t *row = scan + (size_t)y * (stride + 1);
            uint8_t filter = row[0];
            uint8_t *dst = got + (size_t)y * stride;
            const uint8_t *up = y > 0 ? got + (size_t)(y - 1) * stride : NULL;
            CHECK(filter <= 2);
            for (size_t i = 0; i < stride; i++) {
                uint8_t a = i >= 3 ? dst[i - 3] : 0;
                uint8_t b = up != NULL ? up[i] : 0;
                if (filter == 0) {
                    dst[i] = row[1 + i];
                } else if (filter == 1) {
                    dst[i] = (uint8_t)(row[1 + i] + a);
                } else {
                    dst[i] = (uint8_t)(row[1 + i] + b);
                }
            }
        }
        CHECK(memcmp(got, expected, stride * (size_t)height) == 0);
    }
    free(scan);
    free(got);
    free(raw);
    free(idat);
}

/* Decode a PNG file with our own decoder, and also with pngtopnm when it is
 * installed, checking every pixel against expected. */
static void check_png_pixels(const char *path, const uint8_t *expected,
    int width, int height) {
    check_png_builtin(path, expected, width, height);
    if (system("command -v pngtopnm >/dev/null 2>&1") != 0) {
        return;
    }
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
