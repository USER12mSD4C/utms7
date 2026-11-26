#include "../../../lib/libc.h"
// net/icmp.c
#include "ip.h"
#include "net.h"
#include "string.h"
#include "endian.h"
#include "netutil.h"

static u16 icmp_id = 0x1234;
static u16 icmp_seq = 0;
static u32 ping_target = 0;
static int icmp_ping_received = 0;
int icmp_get_ping_received(void){return icmp_ping_received;}
void icmp_clear_ping_received(void){icmp_ping_received=0;}

static u16 icmp_checksum(u16 *data, int len) {
    return (u16)net_checksum_bytes((u8*)data, (u32)len);
}

void icmp_set_ping_target(u32 dst) { ping_target = dst; }

int icmp_send_request(u32 dst, u16 id, u16 seq) {
    u8 pkt[64];
    char *data = "UTMS ping";
    u32 len = net_icmp_build_echo(pkt, ICMP_ECHO_REQUEST, id, seq, (u8*)data, 9);
    ping_target = dst;
    icmp_id = id;
    return ip_send_packet(dst, IP_PROTO_ICMP, pkt, (int)len);
}

void icmp_handle_packet(u8 *pkt, int len, u32 src, u32 dst) {
    (void)dst;
    if (len < (int)sizeof(icmp_hdr_t)) return;
    icmp_hdr_t *icmp = (icmp_hdr_t*)pkt;
    u32 src_host = ntohl(src);

    if (net_icmp_is_echo_request(pkt, (u32)len)) {
        icmp->type = ICMP_ECHO_REPLY;
        icmp->checksum = 0;
        icmp->checksum = icmp_checksum((u16*)pkt, len);
        ip_send_packet(src_host, IP_PROTO_ICMP, pkt, len);
    } else if (icmp->type == ICMP_ECHO_REPLY) {
        u16 id = ntohs(icmp->id);
        u16 seq = ntohs(icmp->seq);
        printf("ICMP: reply id=%x seq=%d src=%x tgt=%x\n", (unsigned)id, (int)seq, (unsigned)src_host, (unsigned)ping_target);
        if (src_host == ping_target && net_icmp_is_echo_reply(pkt, (u32)len, id, seq) && id == icmp_id) {
            icmp_ping_received = 1;
        }
    }
}

int icmp_ping(u32 dst, int timeout) {
    ping_target = dst;
    icmp_ping_received = 0;
    icmp_send_request(dst, icmp_id, icmp_seq++);
    int waited = 0;
    while (waited < timeout) {
        if (icmp_ping_received) return 0;
        for (int i = 0; i < 1000; i++) __asm__ volatile ("pause");
        waited++;
    }
    return -1;
}
