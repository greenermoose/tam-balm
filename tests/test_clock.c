/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/clock.h"
#include "tam-balm/config.h"

static void put(const char *path, const char *text, size_t len) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fwrite(text, 1, len, f) == len);
        fclose(f);
    }
}

static struct tm make_tm(int year, int mon1, int mday, int wday,
    int hour, int min, int sec) {
    struct tm t;
    memset(&t, 0, sizeof(t));
    t.tm_year = year - 1900;
    t.tm_mon = mon1 - 1;
    t.tm_mday = mday;
    t.tm_wday = wday;
    t.tm_hour = hour;
    t.tm_min = min;
    t.tm_sec = sec;
    /* Set tm_yday so strftime("%V") is accurate across libc implementations. */
    static const int before[12] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334,
    };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    t.tm_yday = before[mon1 - 1] + (mday - 1) + (leap && mon1 > 2 ? 1 : 0);
    return t;
}

static void check_formats(void) {
    /* Tuesday, 29 December 2026, 13:02 (ISO week 53). */
    struct tm t = make_tm(2026, 12, 29, 2, 13, 2, 0);
    char buf[TB_VIEW_CLOCK_MAX];

    tb_clock_format(TB_CLOCK_SHORT_DATE_24, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "Tue 29 Dec 13:02") == 0);

    tb_clock_format(TB_CLOCK_SHORT_DATE_12, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "Tue 29 Dec 1:02 PM") == 0);

    tb_clock_format(TB_CLOCK_LONG_DAY_24, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "Tuesday 13:02") == 0);

    tb_clock_format(TB_CLOCK_LONG_DAY_12, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "Tuesday 1:02 PM") == 0);

    tb_clock_format(TB_CLOCK_TIME_24, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "13:02") == 0);

    tb_clock_format(TB_CLOCK_TIME_12, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "1:02 PM") == 0);

    tb_clock_format(TB_CLOCK_WEEK_DATE, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "29 December W53 2026") == 0);

    tb_clock_format(TB_CLOCK_ISO, &t, buf, sizeof(buf));
    CHECK(strcmp(buf, "2026-12-29 13:02") == 0);

    /* Midnight (12:00 AM) and noon (12:00 PM) with single-digit day. */
    struct tm mid = make_tm(2026, 1, 5, 1, 0, 5, 0);
    tb_clock_format(TB_CLOCK_SHORT_DATE_12, &mid, buf, sizeof(buf));
    CHECK(strcmp(buf, "Mon 5 Jan 12:05 AM") == 0);

    struct tm noon = make_tm(2026, 1, 5, 1, 12, 0, 0);
    tb_clock_format(TB_CLOCK_TIME_12, &noon, buf, sizeof(buf));
    CHECK(strcmp(buf, "12:00 PM") == 0);
}

static void check_cycle_and_persistence(void) {
    enum tb_clock_format f = TB_CLOCK_SHORT_DATE_24;
    for (int i = 0; i < TB_CLOCK_FORMAT_COUNT; i++) {
        f = tb_clock_next(f);
    }
    CHECK(f == TB_CLOCK_SHORT_DATE_24);

    char dir[] = "/tmp/tam-balm-clock-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_STATE_HOME", dir, 1);
    char *path = tb_path(TAM_XDG_STATE, "clock-format");
    CHECK(path != NULL);

    CHECK(tb_clock_load(path) == TB_CLOCK_SHORT_DATE_24);
    CHECK(tb_clock_load(NULL) == TB_CLOCK_SHORT_DATE_24);

    CHECK(tb_clock_save(path, TB_CLOCK_ISO) == 0);
    CHECK(tb_clock_load(path) == TB_CLOCK_ISO);
    CHECK(tb_clock_save(path, TB_CLOCK_WEEK_DATE) == 0);
    CHECK(tb_clock_load(path) == TB_CLOCK_WEEK_DATE);

    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    put(path, "bogus\n", 6);
    CHECK(tb_clock_load(path) == TB_CLOCK_SHORT_DATE_24);
    put(path, "iso\0x", 5);
    CHECK(tb_clock_load(path) == TB_CLOCK_SHORT_DATE_24);
    CHECK(tb_clock_save(NULL, TB_CLOCK_ISO) == -1);

    CHECK(unlink(path) == 0);
    CHECK(mkfifo(path, 0600) == 0);
    CHECK(tb_clock_load(path) == TB_CLOCK_SHORT_DATE_24);
    CHECK(unlink(path) == 0);
    path[strlen(path) - strlen("/clock-format")] = '\0';
    CHECK(rmdir(path) == 0 && rmdir(dir) == 0);
    free(path);
}

static void check_tick_ms(void) {
    struct timespec ts = { .tv_sec = 120, .tv_nsec = 0 };
    CHECK(tb_clock_next_tick_ms(&ts) == 60000);

    ts.tv_sec = 150;
    ts.tv_nsec = 500000000;
    CHECK(tb_clock_next_tick_ms(&ts) == 29500);

    ts.tv_sec = 179;
    ts.tv_nsec = 999000000;
    CHECK(tb_clock_next_tick_ms(&ts) == 1);

    CHECK(tb_clock_next_tick_ms(NULL) == 60000);
}

static void check_calendar(void) {
    char tip[TB_VIEW_TIP_LINES][TB_VIEW_TIP_MAX];

    /* December 2026: starts on Tuesday (col 2), 31 days, today = 29. */
    struct tm dec = make_tm(2026, 12, 29, 2, 13, 2, 0);
    tb_clock_calendar(&dec, tip);
    CHECK(strstr(tip[0], "December 2026") != NULL);
    CHECK(strcmp(tip[1], "Su Mo Tu We Th Fr Sa") == 0);
    CHECK(strcmp(tip[2], "       1  2  3  4  5") == 0);
    CHECK(strcmp(tip[3], " 6  7  8  9 10 11 12") == 0);
    CHECK(strcmp(tip[4], "13 14 15 16 17 18 19") == 0);
    CHECK(strcmp(tip[5], "20 21 22 23 24 25 26") == 0);
    CHECK(strstr(tip[6], "\033[1;30;46m29\033[22;97;48;5;238m") != NULL);
    CHECK(strstr(tip[6], "31") != NULL);
    CHECK(strcmp(tip[7], "Right-click: format") == 0);
    CHECK(tip[8][0] == '\0');

    /* Leap February 2024: starts on Thursday (col 4), 29 days, today = 29. */
    struct tm feb_leap = make_tm(2024, 2, 29, 4, 9, 0, 0);
    tb_clock_calendar(&feb_leap, tip);
    CHECK(strstr(tip[0], "February 2024") != NULL);
    CHECK(strcmp(tip[2], "             1  2  3") == 0);
    CHECK(strstr(tip[6], "\033[1;30;46m29\033[22;97;48;5;238m") != NULL);
    CHECK(strcmp(tip[7], "Right-click: format") == 0);

    /* Non-leap February 2026: starts on Sunday (col 0), 28 days -> 4 week rows. */
    struct tm feb26 = make_tm(2026, 2, 1, 0, 9, 0, 0);
    tb_clock_calendar(&feb26, tip);
    CHECK(strstr(tip[0], "February 2026") != NULL);
    CHECK(strstr(tip[2], "\033[1;30;46m 1\033[22;97;48;5;238m") != NULL);
    CHECK(strcmp(tip[5], "22 23 24 25 26 27 28") == 0);
    CHECK(strcmp(tip[6], "Right-click: format") == 0);
    CHECK(tip[7][0] == '\0');
}

int main(void) {
    check_formats();
    check_cycle_and_persistence();
    check_tick_ms();
    check_calendar();
    CHECK_DONE("test_clock");
}
