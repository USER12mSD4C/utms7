#ifndef NETDEV_H
#define NETDEV_H

#include "../../../include/types.h"

#define NETDEV_NAME_MAX 16
#define NETDEV_MAX_DEVICES 8
#define NETDEV_RX_RING_SIZE 32
#define NETDEV_MAX_PKT_SIZE 2048

typedef struct {
    u8 data[NETDEV_MAX_PKT_SIZE];
    u16 len;
    int used;
} netdev_rx_slot_t;

typedef struct net_device {
    char name[NETDEV_NAME_MAX];
    u8 mac[6];
    u32 mtu;
    int flags;
    void *priv;

    int (*send)(struct net_device *dev, const u8 *data, u16 len);
    int (*recv)(struct net_device *dev, u8 *buffer, u16 max_len);
    void (*set_promisc)(struct net_device *dev, int enable);

    u64 rx_packets;
    u64 tx_packets;
    u64 rx_bytes;
    u64 tx_bytes;
    u64 rx_errors;
    u64 tx_errors;

    netdev_rx_slot_t *rx_ring;
    int rx_head;
    int rx_tail;

    struct net_device *next;
} net_device_t;

#define NETDEV_FLAG_UP          (1 << 0)
#define NETDEV_FLAG_RUNNING     (1 << 1)
#define NETDEV_FLAG_PROMISC     (1 << 2)

#define NETDEV_IOCTL_GET_MAC 0x4E01

int netdev_register(net_device_t *dev);
int netdev_unregister(net_device_t *dev);
net_device_t *netdev_find(const char *name);
net_device_t *netdev_get_first(void);
int netdev_send(net_device_t *dev, const u8 *data, u16 len);
void netdev_receive(net_device_t *dev, const u8 *data, u16 len);
void netdev_init(void);

#endif
