/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "tam-balm/config.h"
#include "tam-balm/mode.h"

static void put(const char *path, const char *text, size_t len) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(fwrite(text, 1, len, f) == len);
        fclose(f);
    }
}

int main(void) {
    char dir[] = "/tmp/tam-balm-mode-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_STATE_HOME", dir, 1);
    char *path = tb_path(TAM_XDG_STATE, "mode");
    CHECK(path != NULL && strncmp(path, dir, strlen(dir)) == 0 &&
        strcmp(path + strlen(dir), "/tam-balm/mode") == 0);

    CHECK(tb_mode_load(path) == TB_WS_TUPLE); /* nothing saved yet */
    CHECK(tb_mode_load(NULL) == TB_WS_TUPLE);
    CHECK(tb_mode_save(path, TB_WS_MIRROR) == 0);
    CHECK(tb_mode_load(path) == TB_WS_MIRROR);
    CHECK(tb_mode_save(path, TB_WS_WEND) == 0);
    CHECK(tb_mode_load(path) == TB_WS_WEND);
    struct stat st;
    CHECK(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);

    put(path, "sideways\n", 9);
    CHECK(tb_mode_load(path) == TB_WS_TUPLE);
    put(path, "mirror\0x", 8);
    CHECK(tb_mode_load(path) == TB_WS_TUPLE);
    put(path, "mirror mirror mirror\n", 21);
    CHECK(tb_mode_load(path) == TB_WS_TUPLE);
    CHECK(tb_mode_save(NULL, TB_WS_TUPLE) == -1);

    CHECK(unlink(path) == 0);
    CHECK(mkfifo(path, 0600) == 0);
    CHECK(tb_mode_load(path) == TB_WS_TUPLE); /* and does not wait */
    CHECK(unlink(path) == 0);
    path[strlen(path) - strlen("/mode")] = '\0';
    CHECK(rmdir(path) == 0 && rmdir(dir) == 0);
    free(path);
    CHECK_DONE("test_mode");
}
