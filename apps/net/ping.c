#include "../lib/libc.h"
#include "stack/icmp.h"
#include "stack/net.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("Usage: ping <ip>\n");
        return 1;
    }

    int a, b, c, d;
    if (sscanf(argv[1], "%d.%d.%d.%d", &a, &b, &c, &d) != 4) {
        printf("Invalid IP\n");
        return 1;
    }

    u32 target = (a << 24) | (b << 16) | (c << 8) | d;

    if (!net_is_ready()) {
        printf("Network not ready\n");
        return 1;
    }

    printf("PING %d.%d.%d.%d\n", a, b, c, d);

    for (int i = 0; i < 4; i++) {
        if (icmp_ping(target, 2000) == 0) {
            printf("Reply from %d.%d.%d.%d\n", a, b, c, d);
        } else {
            printf("Timeout\n");
        }
        sleep(1);
    }

    return 0;
}
