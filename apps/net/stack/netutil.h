#ifndef NETUTIL_WAND_H
#define NETUTIL_WAND_H

#include "../../../include/types.h"

u32 net_bswap16(u32 x);
u32 net_bswap32(u32 x);
u32 net_checksum_bytes(u8* data, u32 len);
u32 net_checksum_finish(u32 sum);
u32 net_checksum_add_bytes(u32 sum, u8* data, u32 len);
u32 net_checksum_ok(u8* data, u32 len);
u32 net_arp_lookup(u32* ips, u32* mac_hi, u32* mac_lo, u32 count,
                   u32 ip, u32* out_hi, u32* out_lo);
u32 net_arp_put(u32* ips, u32* mac_hi, u32* mac_lo, u32 count, u32 max,
                u32 ip, u32 hi, u32 lo);
u32 net_ip_version(u8* hdr);
u32 net_ip_hlen(u8* hdr);
u32 net_ip_total_len(u8* hdr);
u32 net_ip_proto(u8* hdr);
u32 net_ip_src(u8* hdr);
u32 net_ip_dst(u8* hdr);
u32 net_ip_accept(u8* hdr, u32 len, u32 local_ip);
u32 net_icmp_is_echo_request(u8* pkt, u32 len);
u32 net_icmp_is_echo_reply(u8* pkt, u32 len, u32 id, u32 seq);
u32 net_arp_get_op(u8* pkt, u32 len);
u32 net_arp_get_spa(u8* pkt, u32 len);
u32 net_arp_get_tpa(u8* pkt, u32 len);
u32 net_arp_is_valid(u8* pkt, u32 len);
u32 net_arp_build(u8* pkt, u32 op, u8* sha, u32 spa, u8* tha, u32 tpa);
u32 net_icmp_build_echo(u8* pkt, u32 type, u32 id, u32 seq, u8* payload, u32 payload_len);
u32 net_ip_build_header(u8* pkt, u32 total_len, u32 id, u32 ttl, u32 proto, u32 src, u32 dst);
u32 net_transport_checksum(u32 src, u32 dst, u32 proto, u8* seg, u32 seg_len);
u32 net_tcp_get_src_port(u8* hdr);
u32 net_tcp_get_dst_port(u8* hdr);
u32 net_tcp_get_seq(u8* hdr);
u32 net_tcp_get_ack(u8* hdr);
u32 net_tcp_get_data_off(u8* hdr);
u32 net_tcp_get_flags(u8* hdr);
u32 net_tcp_get_window(u8* hdr);
u32 net_tcp_has_flag(u32 flags, u32 bit);
u32 net_tcp_build_header(u8* hdr, u32 src_port, u32 dst_port, u32 seq, u32 ack, u32 flags, u32 window);
u32 net_tcp_input_action(u32 state, u32 flags, u32 has_payload);
u32 net_udp_build_header(u8* hdr, u32 src_port, u32 dst_port, u32 len);
u32 net_udp_get_src_port(u8* hdr);
u32 net_udp_get_dst_port(u8* hdr);
u32 net_udp_get_len(u8* hdr);
u32 net_dns_build_query_header(u8* hdr, u32 id);
u32 net_ip_checksum_ok(u8* hdr, u32 hlen);
u32 net_tcp_checksum_ok(u32 src, u32 dst, u8* seg, u32 seg_len);
u32 net_udp_checksum_ok(u32 src, u32 dst, u8* seg, u32 seg_len);

u32 net_dhcp_build_discover(u8 *pkt, u32 xid, u8 *mac);
u32 net_dhcp_build_request(u8 *pkt, u32 xid, u8 *mac, u32 requested_ip, u32 server_ip);
#endif
