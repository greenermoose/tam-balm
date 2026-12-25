/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Minimal client for VM handoff checks: connect to a Unix stream socket,
 * send one request line (default "desktop") and print the reply line. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : getenv("TAM_BALM_SOCKET");
    const char *req = argc > 2 ? argv[2] : "desktop";
    if (path == NULL || path[0] == '\0') {
        fprintf(stderr, "ask-balm: no socket path\n");
        return 2;
    }
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return 2;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        fprintf(stderr, "ask-balm: socket path too long\n");
        close(fd);
        return 2;
    }
    strcpy(addr.sun_path, path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("connect");
        close(fd);
        return 2;
    }
    char line[256];
    int len = snprintf(line, sizeof(line), "%s\n", req);
    if (len < 0 || (size_t)len >= sizeof(line) ||
        write(fd, line, (size_t)len) != len) {
        perror("write");
        close(fd);
        return 2;
    }
    char buf[512];
    size_t got = 0;
    while (got + 1 < sizeof(buf)) {
        ssize_t n = read(fd, buf + got, sizeof(buf) - 1 - got);
        if (n > 0) {
            got += (size_t)n;
            if (memchr(buf, '\n', got) != NULL) {
                break;
            }
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(fd);
    buf[got] = '\0';
    fputs(buf, stdout);
    return strcmp(buf, "ok\n") == 0 ? 0 : 1;
}
