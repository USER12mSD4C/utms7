#include "netdev.h"
#include "../../../include/string.h"
#include "../../core/memory.h"
#include "../../fs/devfs.h"

static net_device_t *netdev_list = NULL;
static int netdev_count = 0;

void netdev_init(void) {
    netdev_list = NULL;
    netdev_count = 0;
}

int netdev_register(net_device_t *dev) {
    if (!dev || !dev->name[0]) return -1;

    if (netdev_find(dev->name)) return -1;

    dev->next = netdev_list;
    netdev_list = dev;
    netdev_count++;

    dev->rx_packets = 0;
    dev->tx_packets = 0;
    dev->rx_bytes = 0;
    dev->tx_bytes = 0;
    dev->rx_errors = 0;
    dev->tx_errors = 0;
    dev->flags = 0;

    dev->rx_ring = (netdev_rx_slot_t*)kmalloc(sizeof(netdev_rx_slot_t) * NETDEV_RX_RING_SIZE);
    if (!dev->rx_ring) {
        return -1;
    }
    memset(dev->rx_ring, 0, sizeof(netdev_rx_slot_t) * NETDEV_RX_RING_SIZE);
    dev->rx_head = 0;
    dev->rx_tail = 0;

    char devpath[32];
    snprintf(devpath, sizeof(devpath), "/dev/net/%s", dev->name);
    devfs_register_netdev(devpath, dev);

    return 0;
}

int netdev_unregister(net_device_t *dev) {
    if (!dev) return -1;

    net_device_t **pp = &netdev_list;
    while (*pp) {
        if (*pp == dev) {
            *pp = dev->next;
            netdev_count--;

            if (dev->rx_ring) {
                kfree(dev->rx_ring);
                dev->rx_ring = NULL;
            }

            char devpath[32];
            snprintf(devpath, sizeof(devpath), "/dev/net/%s", dev->name);
            devfs_unregister_netdev(devpath);

            return 0;
        }
        pp = &(*pp)->next;
    }
    return -1;
}

net_device_t *netdev_find(const char *name) {
    net_device_t *dev = netdev_list;
    while (dev) {
        if (strcmp(dev->name, name) == 0) return dev;
        dev = dev->next;
    }
    return NULL;
}

net_device_t *netdev_get_first(void) {
    return netdev_list;
}

int netdev_send(net_device_t *dev, const u8 *data, u16 len) {
    if (!dev || !dev->send || !(dev->flags & NETDEV_FLAG_UP)) return -1;

    int ret = dev->send(dev, data, len);
    if (ret >= 0) {
        dev->tx_packets++;
        dev->tx_bytes += len;
    } else {
        dev->tx_errors++;
    }
    return ret;
}

void netdev_receive(net_device_t *dev, const u8 *data, u16 len) {
    if (!dev || !data || len == 0) return;

    dev->rx_packets++;
    dev->rx_bytes += len;

    if (dev->rx_ring) {
        int next_head = (dev->rx_head + 1) % NETDEV_RX_RING_SIZE;
        if (next_head != dev->rx_tail) {
            u16 copy_len = len > NETDEV_MAX_PKT_SIZE ? NETDEV_MAX_PKT_SIZE : len;
            memcpy(dev->rx_ring[dev->rx_head].data, data, copy_len);
            dev->rx_ring[dev->rx_head].len = copy_len;
            dev->rx_ring[dev->rx_head].used = 1;
            dev->rx_head = next_head;
        } else {
            dev->rx_errors++;
        }
    }
}
