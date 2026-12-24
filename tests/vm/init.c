/* SPDX-License-Identifier: GPL-3.0-or-later */
/* First program in the test machine: load what is needed to mount the host's
 * /usr read-only, then hand over to setup.sh. Linked statically. */
#include <fcntl.h>
#include <linux/module.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void) {
    char name[256];
    FILE *list = fopen("/modules/order", "r");
    while (list != NULL && fgets(name, sizeof(name), list) != NULL) {
        name[strcspn(name, "\n")] = '\0';
        int fd = open(name, O_RDONLY | O_CLOEXEC);
        if (fd < 0 || syscall(SYS_finit_module, fd, "",
                MODULE_INIT_COMPRESSED_FILE) != 0) {
            perror(name);
        }
    }
    if (mount("usr", "/usr", "9p", MS_RDONLY, "trans=virtio,version=9p2000.L,"
            "cache=loose,msize=262144") != 0) {
        perror("mount /usr");
        return 1;
    }
    execl("/usr/bin/bash", "bash", "/setup.sh", (char *)NULL);
    perror("bash");
    return 1;
}
