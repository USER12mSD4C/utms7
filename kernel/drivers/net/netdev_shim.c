#include "../../../include/types.h"
#include "netdev.h"
#include "../../../include/string.h"
#include "../../fs/devfs.h"
#include "../../core/memory.h"

extern u64 netdev_state_ptr(void);

static net_device_t *netdev_list_head = NULL;
static int netdev_count_legacy = 0;

extern i32 nd_register(u64 name, u64 dev);
extern i32 nd_unregister(u64 dev);
extern u64 nd_get(u64 name);
extern u32 nd_count(void);
int netdev_register(net_device_t *dev) {
    if (!dev) return -1;
    if (netdev_find(dev->name)) return -1;
    if (!dev->rx_ring) {
        dev->rx_ring = (netdev_rx_slot_t*)kmalloc(sizeof(netdev_rx_slot_t) * NETDEV_RX_RING_SIZE);
        if (!dev->rx_ring) return -1;
        memset(dev->rx_ring, 0, sizeof(netdev_rx_slot_t) * NETDEV_RX_RING_SIZE);
    }
    dev->rx_packets=0; dev->tx_packets=0; dev->rx_bytes=0; dev->tx_bytes=0; dev->rx_errors=0; dev->tx_errors=0; dev->rx_head=0; dev->rx_tail=0;
    dev->next = netdev_list_head; netdev_list_head = dev; netdev_count_legacy++;
    nd_register((u64)dev->name, (u64)dev);
    char devpath[32]; snprintf(devpath,sizeof(devpath),"/dev/net/%s",dev->name); devfs_register_netdev(devpath, dev);
    return 0;
}

int netdev_unregister(net_device_t *dev) {
    if (!dev) return -1;
    net_device_t **pp=&netdev_list_head;
    while(*pp){ if(*pp==dev){ *pp=dev->next; netdev_count_legacy--; nd_unregister((u64)dev); if(dev->rx_ring){kfree(dev->rx_ring); dev->rx_ring=NULL;} char devpath[32]; snprintf(devpath,sizeof(devpath),"/dev/net/%s",dev->name); devfs_unregister_netdev(devpath); return 0; } pp=&(*pp)->next; }
    return -1;
}
net_device_t *netdev_find(const char *name){ if(!name) return NULL; return (net_device_t*)nd_get((u64)name); }
net_device_t *netdev_get_first(void){ return netdev_list_head; }
int netdev_count(void){ return (int)nd_count(); }
int netdev_send(net_device_t *dev, const u8 *data, u16 len){ if(!dev||!dev->send||!(dev->flags&NETDEV_FLAG_UP)) return -1; int ret=dev->send(dev,data,len); if(ret>=0){dev->tx_packets++; dev->tx_bytes+=len;} else dev->tx_errors++; return ret; }
void netdev_receive(net_device_t *dev, const u8 *data, u16 len){
    if(!dev||!data||len==0) return; dev->rx_packets++; dev->rx_bytes+=len;
    if(dev->rx_ring){ int next=(dev->rx_head+1)%NETDEV_RX_RING_SIZE; if(next!=dev->rx_tail){ u16 copy=len>NETDEV_MAX_PKT_SIZE?NETDEV_MAX_PKT_SIZE:len; memcpy(dev->rx_ring[dev->rx_head].data,data,copy); dev->rx_ring[dev->rx_head].len=copy; dev->rx_ring[dev->rx_head].used=1; dev->rx_head=next; } else dev->rx_errors++; }
}
int netdev_get_packet(net_device_t *dev, u8 *buf, u16 max_len){
    if(!dev||!buf) return 0;
    if(dev->rx_ring){ if(dev->rx_tail==dev->rx_head) return 0; netdev_rx_slot_t *pkt=&dev->rx_ring[dev->rx_tail]; if(!pkt->used) return 0; u16 copy=pkt->len<max_len?pkt->len:max_len; memcpy(buf,pkt->data,copy); pkt->used=0; dev->rx_tail=(dev->rx_tail+1)%NETDEV_RX_RING_SIZE; return copy; }
    return 0;
}
void netdev_init(void){}
