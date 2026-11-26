#ifndef NET_H
#define NET_H

#include <stdint.h>
#include <stddef.h>
#include "types.h"

int net_init(const char *dev_path);
int net_get_fd(void);
void net_handle_packet(u8 *packet, int len);
void net_eth_send(u8 *dst_mac, u16 type, u8 *data, int len);
u8* net_get_mac(void);
u32 net_get_ip(void);
u32 net_get_gateway(void);
u32 net_get_netmask(void);
void net_set_ip(u32 ip);
void net_set_netmask(u32 mask);
void net_set_gateway(u32 gw);
void net_set_dns(u32 dns);
u32 net_get_dns(void);
int net_is_ready(void);

int netdev_get_mac(const char *dev_path, u8 *mac);
#endif
