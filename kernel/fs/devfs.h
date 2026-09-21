#ifndef KERNEL_DEVFS_H
#define KERNEL_DEVFS_H

#include "../core/vfs.h"

int devfs_register(void);
int devfs_register_device(vfs_node_t* node);
int devfs_register_netdev(const char *path, void *netdev);
int devfs_unregister_netdev(const char *path);

#endif
