#ifndef KERNEL_DEVFS_H
#define KERNEL_DEVFS_H

#include "../core/vfs.h"

int devfs_register(void);
struct vfs_node* devfs_register_node(const char *path, u32 type, struct vfs_fs_ops *ops, void *private);
int devfs_register_device(vfs_node_t* node);
int devfs_register_netdev(const char *path, void *netdev);
int devfs_unregister_netdev(const char *path);
int devfs_is_drm_node(const vfs_node_t* node);
int devfs_is_fb0_node(const vfs_node_t* node);

#endif
