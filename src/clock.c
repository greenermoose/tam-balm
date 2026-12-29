/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "tam-balm/clock.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tam.h>

static const char *const format_names[TB_CLOCK_FORMAT_COUNT] = {
    [TB_CLOCK_SHORT_DATE_24] = "short-date-24",
    [TB_CLOCK_SHORT_DATE_12] = "short-date-12",
    [TB_CLOCK_LONG_DAY_24]   = "long-day-24",
    [TB_CLOCK_LONG_DAY_12]   = "long-day-12",
    [TB_CLOCK_TIME_24]       = "time-24",
    [TB_CLOCK_TIME_12]       = "time-12",
    [TB_CLOCK_WEEK_DATE]     = "week-date",
    [TB_CLOCK_ISO]           = "iso",
};

static const char *const wdays_long[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday",
    "Thursday", "Friday", "Saturday",
};

static const char *const wdays_short[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
};

static const char *const months_long[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December",
};

static const char *const months_short[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
};

enum tb_clock_format tb_clock_next(enum tb_clock_format fmt) {
    unsigned n = (unsigned)fmt;
    return n < TB_CLOCK_FORMAT_COUNT
        ? (enum tb_clock_format)((n + 1u) % TB_CLOCK_FORMAT_COUNT)
        : TB_CLOCK_SHORT_DATE_24;
}

const char *tb_clock_format_name(enum tb_clock_format fmt) {
    unsigned n = (unsigned)fmt;
    return n < TB_CLOCK_FORMAT_COUNT
        ? format_names[n] : format_names[TB_CLOCK_SHORT_DATE_24];
}

bool tb_clock_format_parse(const char *text, enum tb_clock_format *out) {
    if (text == NULL) {
        return false;
    }
    size_t len = strlen(text);
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r' ||
            text[len - 1] == ' ' || text[len - 1] == '\t')) {
        len--;
    }
    for (unsigned i = 0; i < TB_CLOCK_FORMAT_COUNT; i++) {
        if (strlen(format_names[i]) == len &&
            memcmp(text, format_names[i], len) == 0) {
            if (out != NULL) {
                *out = (enum tb_clock_format)i;
            }
            return true;
        }
    }
    return false;
}

enum tb_clock_format tb_clock_load(const char *path) {
    enum tb_clock_format fmt = TB_CLOCK_SHORT_DATE_24;
    size_t len = 0;
    char *text = path != NULL ? tam_fs_read(path, 32, &len) : NULL;
    if (text != NULL && strlen(text) == len) {
        (void)tb_clock_format_parse(text, &fmt);
    }
    free(text);
    return fmt;
}

int tb_clock_save(const char *path, enum tb_clock_format fmt) {
    if (path == NULL) {
        errno = ENOENT;
        return -1;
    }
    char *dir = strdup(path);
    char *slash = dir != NULL ? strrchr(dir, '/') : NULL;
    if (slash == NULL) {
        free(dir);
        errno = EINVAL;
        return -1;
    }
    *slash = '\0';
    bool made = tam_fs_mkdir_p(dir, 0700);
    free(dir);
    if (!made) {
        return -1;
    }
    char text[32];
    int n = snprintf(text, sizeof(text), "%s\n", tb_clock_format_name(fmt));
    return tam_fs_write_atomic(path, text, (size_t)n, TAM_FS_REPLACE_LINK,
        0600) < 0 ? -1 : 0;
}

void tb_clock_format(enum tb_clock_format fmt, const struct tm *tm,
    char *out, size_t cap) {
    if (out == NULL || cap == 0) {
        return;
    }
    if (tm == NULL) {
        out[0] = '\0';
        return;
    }
    int wday = (tm->tm_wday >= 0 && tm->tm_wday < 7) ? tm->tm_wday : 0;
    int mon = (tm->tm_mon >= 0 && tm->tm_mon < 12) ? tm->tm_mon : 0;
    int year = tm->tm_year + 1900;
    int mday = tm->tm_mday;
    int hour24 = (tm->tm_hour >= 0 && tm->tm_hour < 24) ? tm->tm_hour : 0;
    int hour12 = (hour24 + 11) % 12 + 1;
    const char *ap = hour24 < 12 ? "AM" : "PM";
    int min = (tm->tm_min >= 0 && tm->tm_min < 60) ? tm->tm_min : 0;

    switch (fmt) {
    case TB_CLOCK_SHORT_DATE_12:
        snprintf(out, cap, "%s %d %s %d:%02d %s", wdays_short[wday], mday,
            months_short[mon], hour12, min, ap);
        break;
    case TB_CLOCK_LONG_DAY_24:
        snprintf(out, cap, "%s %02d:%02d", wdays_long[wday], hour24, min);
        break;
    case TB_CLOCK_LONG_DAY_12:
        snprintf(out, cap, "%s %d:%02d %s", wdays_long[wday], hour12, min, ap);
        break;
    case TB_CLOCK_TIME_24:
        snprintf(out, cap, "%02d:%02d", hour24, min);
        break;
    case TB_CLOCK_TIME_12:
        snprintf(out, cap, "%d:%02d %s", hour12, min, ap);
        break;
    case TB_CLOCK_WEEK_DATE: {
        char week[8] = "01";
        if (strftime(week, sizeof(week), "%V", tm) == 0) {
            snprintf(week, sizeof(week), "01");
        }
        snprintf(out, cap, "%d %s W%s %04d", mday, months_long[mon], week,
            year);
        break;
    }
    case TB_CLOCK_ISO:
        snprintf(out, cap, "%04d-%02d-%02d %02d:%02d", year, mon + 1, mday,
            hour24, min);
        break;
    case TB_CLOCK_SHORT_DATE_24:
    default:
        snprintf(out, cap, "%s %d %s %02d:%02d", wdays_short[wday], mday,
            months_short[mon], hour24, min);
        break;
    }
}

uint64_t tb_clock_next_tick_ms(const struct timespec *now) {
    if (now == NULL) {
        return 60000;
    }
    long sec = now->tv_sec % 60;
    if (sec < 0) {
        sec += 60;
    }
    long ms = now->tv_nsec / 1000000;
    if (ms < 0) {
        ms = 0;
    } else if (ms > 999) {
        ms = 999;
    }
    uint64_t rem = (uint64_t)(60 - sec) * 1000u - (uint64_t)ms;
    return rem == 0 ? 60000u : rem;
}

static bool is_leap_year(int y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int days_in_month(int y, int mon0) {
    static const int days[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
    };
    if (mon0 == 1 && is_leap_year(y)) {
        return 29;
    }
    return (mon0 >= 0 && mon0 < 12) ? days[mon0] : 30;
}

/* Sakamoto's algorithm: 0 = Sunday .. 6 = Saturday. */
static int day_of_week(int y, int m1, int d) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m1 < 3) {
        y -= 1;
    }
    return (y + y / 4 - y / 100 + y / 400 + t[m1 - 1] + d) % 7;
}

void tb_clock_calendar(const struct tm *tm,
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX]) {
    memset(tip, 0, TB_VIEW_TIP_LINES * TB_VIEW_TIP_MAX);
    if (tm == NULL) {
        return;
    }
    int year = tm->tm_year + 1900;
    int mon = (tm->tm_mon >= 0 && tm->tm_mon < 12) ? tm->tm_mon : 0;
    int today = tm->tm_mday;
    int total = days_in_month(year, mon);
    int first = day_of_week(year, mon + 1, 1);

    /* Line 0: month and year centered in the 20-column calendar grid. */
    char title[32];
    int tlen = snprintf(title, sizeof(title), "%s %d", months_long[mon], year);
    int pad = (tlen > 0 && tlen < 20) ? (20 - tlen) / 2 : 0;
    snprintf(tip[0], TB_VIEW_TIP_MAX, "%*s%s", pad, "", title);

    /* Line 1: Sunday-first weekday header (20 columns). */
    snprintf(tip[1], TB_VIEW_TIP_MAX, "Su Mo Tu We Th Fr Sa");

    /* Lines 2..7: week rows (4 to 6 rows). */
    size_t row = 2;
    int day = 1;
    for (; day <= total && row + 1 < TB_VIEW_TIP_LINES; row++) {
        size_t pos = 0;
        for (int col = 0; col < 7; col++) {
            if (row == 2 && col < first) {
                int added = snprintf(tip[row] + pos, TB_VIEW_TIP_MAX - pos,
                    "%s  ", col > 0 ? " " : "");
                if (added > 0 && (size_t)added < TB_VIEW_TIP_MAX - pos) {
                    pos += (size_t)added;
                }
                continue;
            }
            if (day > total) {
                break;
            }
            int added;
            if (day == today) {
                added = snprintf(tip[row] + pos, TB_VIEW_TIP_MAX - pos,
                    "%s\033[1;30;46m%2d\033[22;97;48;5;238m",
                    col > 0 ? " " : "", day);
            } else {
                added = snprintf(tip[row] + pos, TB_VIEW_TIP_MAX - pos,
                    "%s%2d", col > 0 ? " " : "", day);
            }
            if (added > 0 && (size_t)added < TB_VIEW_TIP_MAX - pos) {
                pos += (size_t)added;
            }
            day++;
        }
    }

    if (row < TB_VIEW_TIP_LINES) {
        snprintf(tip[row], TB_VIEW_TIP_MAX, "Right-click: format");
    }
}
