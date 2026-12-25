/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Screenshots: write a display's pixels to a PNG file. */
#ifndef TAM_BALM_SHOT_H
#define TAM_BALM_SHOT_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Resolve the screenshot directory: TAMLINUX_SCREENSHOT_DIR, else
 * XDG_PICTURES_DIR, else $HOME/Pictures. Returns a heap string or NULL. */
char *tb_shot_dir(void);

/* Create the directory if needed and open a unique PNG file named
 * screenshot-YYYY-MM-DD_HH-MM-SS-XXXXXX.png in dir (or tb_shot_dir() when
 * dir is NULL), using now (or time(NULL) when now is 0). Writes the path
 * into path_out and returns the open file descriptor, or -1 on error. */
int tb_shot_create(const char *dir, time_t now, char *path_out,
    size_t path_len, char *err, size_t errlen);

/* Copy width x height XRGB8888 pixels (pitch bytes per row) into a newly
 * allocated tightly packed RGB24 buffer (width * height * 3 bytes). Returns
 * NULL on invalid dimensions or out of memory. */
uint8_t *tb_shot_copy_xrgb(const void *map, int width, int height,
    size_t pitch);

/* Write a tightly packed RGB24 image (width * height * 3 bytes) as a PNG to
 * fd. Returns 0 on success, -1 on error (errno set). */
int tb_shot_write_png(int fd, const uint8_t *rgb, int width, int height);

#endif
