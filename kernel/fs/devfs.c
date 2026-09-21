#include "../../include/types.h"
#include "../core/vfs.h"
#include "../core/memory.h"
#include "../../include/string.h"
#include "../../include/udisk.h"
#include "../drivers/storage/disk.h"
#include "../drivers/gpu/drm.h"
#include "../drivers/net/netdev.h"

typedef struct {
    int disk_num;
    u64 start_lba;
    u64 sectors;
} devfs_block_private_t;

typedef struct pending_device {
    char path[64];
    void *device;
    struct pending_device *next;
} pending_device_t;

static pending_device_t *pending_list = NULL;

static vfs_node_t* devfs_net_dir = NULL;
static vfs_fs_ops_t devfs_netdev_ops;

static int devfs_attach_netdev(const char *path, void *netdev);

static const char* devfs_basename(const char *path) {
    const char *slash = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/') slash = p + 1;
    }
    return slash;
}

typedef struct {
    void *netdev;
} devfs_netdev_t;

static devfs_netdev_t netdev_list[16];
static int netdev_count = 0;

static int devfs_register_device(vfs_node_t* node);

static vfs_fs_ops_t devfs_ops;
static vfs_node_t* devfs_root_node = NULL;

static int devfs_block_read_block(void* private, u64 lba, u32 count, void* buf) {
    devfs_block_private_t* p = (devfs_block_private_t*)private;
    if (!p) return -1;
    disk_set_disk(p->disk_num);
    return disk_read((u32)(p->start_lba + lba), count, (u8*)buf);
}

static int devfs_block_write_block(void* private, u64 lba, u32 count, const void* buf) {
    devfs_block_private_t* p = (devfs_block_private_t*)private;
    if (!p) return -1;
    disk_set_disk(p->disk_num);
    return disk_write((u32)(p->start_lba + lba), count, (u8*)buf);
}

static u64 devfs_block_get_size(void* private) {
    devfs_block_private_t* p = (devfs_block_private_t*)private;
    if (!p) return 0;
    return p->sectors * 512;
}

static vfs_block_ops_t block_ops = {
    .read = devfs_block_read_block,
    .write = devfs_block_write_block,
    .get_size = devfs_block_get_size
};

static int devfs_block_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_BLOCK_DEVICE || !node->block_ops) return -1;

    u64 lba = offset / 512;
    u64 off = offset % 512;
    u64 copied = 0;

    if (off != 0 || (size % 512) != 0) {
        u8 sector[512] __attribute__((aligned(16)));
        while (copied < size) {
            if (node->block_ops->read(node->private, lba, 1, sector) != 0) break;
            u64 chunk = 512 - off;
            if (chunk > size - copied) chunk = size - copied;
            memcpy((u8*)buf + copied, sector + off, chunk);
            copied += chunk;
            lba++;
            off = 0;
        }
    } else {
        u32 count = size / 512;
        if (node->block_ops->read(node->private, lba, count, buf) != 0) return 0;
        copied = size;
    }

    return (int)copied;
}

static int devfs_block_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_BLOCK_DEVICE || !node->block_ops) return -1;

    u64 lba = offset / 512;
    u64 off = offset % 512;
    u64 written = 0;

    if (off != 0 || (size % 512) != 0) {
        u8 sector[512] __attribute__((aligned(16)));
        while (written < size) {
            if (off != 0 || (size - written) < 512) {
                if (node->block_ops->read(node->private, lba, 1, sector) != 0) break;
            }
            u64 chunk = 512 - off;
            if (chunk > size - written) chunk = size - written;
            memcpy(sector + off, (const u8*)buf + written, chunk);
            if (node->block_ops->write(node->private, lba, 1, sector) != 0) break;
            written += chunk;
            lba++;
            off = 0;
        }
    } else {
        u32 count = size / 512;
        if (node->block_ops->write(node->private, lba, count, (void*)buf) != 0) return 0;
        written = size;
    }

    return (int)written;
}

static int devfs_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || dir->type != VFS_DIR || !name || !out) return -1;

    vfs_node_t* c = dir->children;
    while (c) {
        if (strcmp(c->name, name) == 0) {
            *out = c;
            return 0;
        }
        c = c->next;
    }

    if (name[0] == 's' && name[1] == 'd' && name[2] >= 'a' && name[2] <= 'd') {
        int disk_num = name[2] - 'a';

        if (name[3] == '\0') {
            u8 drive = 0x80 + disk_num;
            u64 sectors = disk_get_sectors(drive);
            if (sectors == 0) return -1;

            vfs_node_t* node = vfs_create_node(name, VFS_BLOCK_DEVICE);
            if (!node) return -1;

            node->mode = 0660;
            node->size = sectors * 512;
            node->fs = &devfs_ops;
            node->block_ops = &block_ops;
            node->parent = dir;

            devfs_block_private_t* p = kmalloc(sizeof(devfs_block_private_t));
            if (!p) {
                kfree(node);
                return -1;
            }
            p->disk_num = disk_num;
            p->start_lba = 0;
            p->sectors = sectors;
            node->private = p;

            node->next = dir->children;
            dir->children = node;

            *out = node;
            return 0;
        }

        if (name[3] >= '1' && name[3] <= '9') {
            int part_num = name[3] - '0';

            if (name[4] >= '0' && name[4] <= '9' && name[5] == '\0') {
                part_num = (name[3] - '0') * 10 + (name[4] - '0');
            } else if (name[4] != '\0') {
                return -1;
            }

            disk_info_t* d = udisk_get_info(disk_num);
            if (!d || !d->present) return -1;

            partition_t* part = NULL;
            for (int i = 0; i < d->partition_count; i++) {
                if (d->partitions[i].present && d->partitions[i].partition_num == part_num) {
                    part = &d->partitions[i];
                    break;
                }
            }

            if (!part) return -1;

            vfs_node_t* node = vfs_create_node(name, VFS_BLOCK_DEVICE);
            if (!node) return -1;

            node->mode = 0660;
            node->size = (part->end_lba - part->start_lba + 1) * 512;
            node->fs = &devfs_ops;
            node->block_ops = &block_ops;
            node->parent = dir;

            devfs_block_private_t* p = kmalloc(sizeof(devfs_block_private_t));
            if (!p) {
                kfree(node);
                return -1;
            }
            p->disk_num = disk_num;
            p->start_lba = part->start_lba;
            p->sectors = part->end_lba - part->start_lba + 1;
            node->private = p;

            node->next = dir->children;
            dir->children = node;

            *out = node;
            return 0;
        }
    }

    return -1;
}

static int devfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    if (!dir || dir->type != VFS_DIR || !entries || !count) return -1;

    u32 max = *count;
    u32 n = 0;
    u64 pos = 0;

    if (dir == devfs_root_node) {
        udisk_scan();

        for (int i = 0; i < 4 && n < max; i++) {
            u8 drive = 0x80 + i;
            u64 sectors = disk_get_sectors(drive);
            if (sectors == 0) continue;

            if (pos >= dir->dir_offset) {
                char name[8];
                name[0] = 's';
                name[1] = 'd';
                name[2] = 'a' + i;
                name[3] = '\0';

                strncpy(entries[n].name, name, VFS_MAX_NAME - 1);
                entries[n].name[VFS_MAX_NAME - 1] = '\0';
                entries[n].type = VFS_BLOCK_DEVICE;
                entries[n].size = sectors * 512;
                n++;
            }
            pos++;

            disk_info_t* d = udisk_get_info(i);
            if (d) {
                for (int j = 0; j < d->partition_count && n < max; j++) {
                    partition_t* p = &d->partitions[j];
                    if (!p->present) continue;

                    if (pos >= dir->dir_offset) {
                        char pname[16];
                        snprintf(pname, sizeof(pname), "sd%c%d", 'a' + i, p->partition_num);

                        strncpy(entries[n].name, pname, VFS_MAX_NAME - 1);
                        entries[n].name[VFS_MAX_NAME - 1] = '\0';
                        entries[n].type = VFS_BLOCK_DEVICE;
                        entries[n].size = p->size;
                        n++;
                    }
                    pos++;
                }
            }
        }
    }

    vfs_node_t* c = dir->children;
    while (c && n < max) {
        if (pos >= dir->dir_offset) {
            strncpy(entries[n].name, c->name, VFS_MAX_NAME - 1);
            entries[n].name[VFS_MAX_NAME - 1] = '\0';
            entries[n].type = c->type;
            entries[n].size = c->size;
            n++;
        }
        pos++;
        c = c->next;
    }

    dir->dir_offset = pos;
    *count = n;
    return 0;
}

static int devfs_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir) {
    if (!node) return -1;

    if (size) *size = node->size;
    if (mode) *mode = node->mode;
    if (is_dir) *is_dir = (node->type == VFS_DIR) ? 1 : 0;

    return 0;
}

static int devfs_mount(vfs_node_t** root, const char* dev) {
    (void)dev;
    if (!root) return -1;

    vfs_node_t* n = vfs_create_node("", VFS_DIR);
    if (!n) return -1;

    n->mode = 0755;
    n->fs = &devfs_ops;
    *root = n;
    devfs_root_node = n;

    vfs_node_t* netdir = vfs_create_node("net", VFS_DIR);
    if (netdir) {
        netdir->mode = 0755;
        netdir->fs = &devfs_ops;
        netdir->parent = n;
        netdir->next = n->children;
        n->children = netdir;
        devfs_net_dir = netdir;
    }

    while (pending_list) {
        pending_device_t *pd = pending_list;
        pending_list = pd->next;
        devfs_attach_netdev(pd->path, pd->device);
        kfree(pd);
    }

    return 0;
}

static int devfs_unmount(vfs_node_t* root) {
    if (!root) return -1;

    vfs_node_t* c = root->children;
    while (c) {
        vfs_node_t* next = c->next;
        if (c->private) kfree(c->private);
        kfree(c);
        c = next;
    }
    kfree(root);

    return 0;
}

static vfs_fs_ops_t devfs_ops = {
    .name = "devfs",
    .mount = devfs_mount,
    .unmount = devfs_unmount,
    .lookup = devfs_lookup,
    .create = NULL,
    .mkdir = NULL,
    .unlink = NULL,
    .symlink = NULL,
    .readlink = NULL,
    .read = devfs_block_read,
    .write = devfs_block_write,
    .readdir = devfs_readdir,
    .stat = devfs_stat,
    .rename = NULL,
    .format = NULL
};

int devfs_register(void) {
    return vfs_register_fs(&devfs_ops);
}

// Network device support

int devfs_register_device(vfs_node_t* node) {
    if (!devfs_root_node || !node) return -1;
    node->parent = devfs_root_node;
    node->next = devfs_root_node->children;
    devfs_root_node->children = node;
    node->fs = &devfs_ops;
    return 0;
}

int devfs_register_netdev(const char *path, void *netdev) {
    if (netdev_count >= 16) return -1;

    if (!devfs_root_node || !devfs_net_dir) {
        pending_device_t *pd = kmalloc(sizeof(pending_device_t));
        if (!pd) return -1;
        strncpy(pd->path, path, 63);
        pd->path[63] = '\0';
        pd->device = netdev;
        pd->next = pending_list;
        pending_list = pd;
        return 0;
    }

    return devfs_attach_netdev(path, netdev);
}

static int devfs_attach_netdev(const char *path, void *netdev) {
    vfs_node_t *node = vfs_create_node(devfs_basename(path), VFS_FILE);
    if (!node) return -1;

    devfs_netdev_t *nd = &netdev_list[netdev_count++];
    nd->netdev = netdev;

    node->private = nd;
    node->size = 0;
    node->mode = 0660;
    node->fs = &devfs_netdev_ops;
    node->parent = devfs_net_dir;
    node->next = devfs_net_dir->children;
    devfs_net_dir->children = node;
    return 0;
}

int devfs_unregister_netdev(const char *path) {
    if (!devfs_root_node || !path) return -1;

    vfs_node_t** pp = &devfs_root_node->children;
    while (*pp) {
        if (strcmp((*pp)->name, path) == 0) {
            vfs_node_t* node = *pp;
            *pp = node->next;
            if (node->private) kfree(node->private);
            kfree(node);
            return 0;
        }
        pp = &(*pp)->next;
    }
    return -1;
}

int devfs_netdev_read(vfs_node_t *node, void *buf, u64 size, u64 offset) {
    (void)offset;
    if (!node || !node->private || !buf || size == 0) return -1;

    devfs_netdev_t *nd = (devfs_netdev_t*)node->private;
    net_device_t *dev = (net_device_t*)nd->netdev;
    if (!dev || !dev->rx_ring) return -1;

    if (dev->rx_tail == dev->rx_head) {
        return 0;
    }

    netdev_rx_slot_t *slot = &dev->rx_ring[dev->rx_tail];
    u16 copy_len = slot->len > size ? size : slot->len;
    memcpy(buf, slot->data, copy_len);
    slot->used = 0;
    dev->rx_tail = (dev->rx_tail + 1) % NETDEV_RX_RING_SIZE;

    return copy_len;
}

int devfs_netdev_write(vfs_node_t *node, const void *buf, u64 size, u64 offset) {
    (void)offset;
    if (!node || !node->private || !buf || size == 0) return -1;

    devfs_netdev_t *nd = (devfs_netdev_t*)node->private;
    net_device_t *dev = (net_device_t*)nd->netdev;
    if (!dev || !dev->send) return -1;

    return netdev_send(dev, (const u8*)buf, (u16)size);
}

static vfs_fs_ops_t devfs_netdev_ops = {
    .name = "devfs_netdev",
    .mount = NULL,
    .unmount = NULL,
    .lookup = NULL,
    .create = NULL,
    .mkdir = NULL,
    .unlink = NULL,
    .symlink = NULL,
    .readlink = NULL,
    .read = devfs_netdev_read,
    .write = devfs_netdev_write,
    .readdir = NULL,
    .stat = devfs_stat,
    .rename = NULL,
    .format = NULL
};
