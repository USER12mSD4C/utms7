#include "../../lib/libc.h"

static void out(const char *s) {
    write(1, s, strlen(s));
}

int main(int argc, char **argv) {
    if (argc < 2) { out("usage: umount <point>\n"); return 1; }

    if (partition_umount(argv[1]) == 0) {
        return 0;
    }

    out("umount failed\n");
    return 1;
}
