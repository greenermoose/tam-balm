/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Status-line date and time formatting, current-month calendar popup,
 * minute-boundary scheduling, and format persistence. */
#ifndef TAM_BALM_CLOCK_H
#define TAM_BALM_CLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "tam-balm/view.h"

/* Same 8 formats as tam-dock's clock widget, starting with the default
 * "Tue 29 Dec 13:02". */
enum tb_clock_format {
    TB_CLOCK_SHORT_DATE_24 = 0, /* Tue 29 Dec 13:02 */
    TB_CLOCK_SHORT_DATE_12,     /* Tue 29 Dec 1:02 PM */
    TB_CLOCK_LONG_DAY_24,       /* Tuesday 13:02 */
    TB_CLOCK_LONG_DAY_12,       /* Tuesday 1:02 PM */
    TB_CLOCK_TIME_24,           /* 13:02 */
    TB_CLOCK_TIME_12,           /* 1:02 PM */
    TB_CLOCK_WEEK_DATE,         /* 29 December W53 2026 */
    TB_CLOCK_ISO,               /* 2026-12-29 13:02 */
    TB_CLOCK_FORMAT_COUNT
};

/* The next format in the right-click cycle. */
enum tb_clock_format tb_clock_next(enum tb_clock_format fmt);
/* The name written to the state file. */
const char *tb_clock_format_name(enum tb_clock_format fmt);
/* Parse a saved format name (trailing whitespace ignored). */
bool tb_clock_format_parse(const char *text, enum tb_clock_format *out);

/* Read the saved format from path. Missing, unreadable, or unknown values
 * return TB_CLOCK_SHORT_DATE_24. */
enum tb_clock_format tb_clock_load(const char *path);
/* Write the format to path, creating parent directories if needed.
 * Returns -1 with errno set on failure. */
int tb_clock_save(const char *path, enum tb_clock_format fmt);

/* Format tm for the status line into out. */
void tb_clock_format(enum tb_clock_format fmt, const struct tm *tm,
    char *out, size_t cap);

/* Milliseconds from now until the next minute boundary (1 to 60000). */
uint64_t tb_clock_next_tick_ms(const struct timespec *now);

/* Fill tip with a Sunday-first calendar for tm's month, highlighting tm's
 * day in the accent color, followed by a right-click hint line. */
void tb_clock_calendar(const struct tm *tm,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]);

#endif
