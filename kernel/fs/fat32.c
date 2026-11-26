#include "../../include/types.h"
#include "../../include/string.h"
#include "../drivers/storage/disk.h"
#include "../core/memory.h"
#include "../core/vfs.h"
#include "../../include/print.h"

typedef struct {
    u8  jmp[3];
    u8  oem[8];
    u16 bytes_per_sector;
    u8  sectors_per_cluster;
    u16 reserved_sectors;
    u8  fat_count;
    u16 root_entries;
    u16 total_sectors_16;
    u8  media;
    u16 fat_size_16;
    u16 sectors_per_track;
    u16 head_count;
    u32 hidden_sectors;
    u32 total_sectors_32;
    u32 fat_size_32;
    u16 flags;
    u16 version;
    u32 root_cluster;
    u16 fsinfo_sector;
    u16 backup_boot;
    u8  reserved[12];
    u8  drive_number;
    u8  reserved1;
    u8  signature;
    u32 volume_id;
    u8  volume_label[11];
    u8  system_id[8];
} __attribute__((packed)) fat32_bpb_t;

typedef struct {
    u8  name[11];
    u8  attr;
    u8  nt_res;
    u8  create_time_tenth;
    u16 create_time;
    u16 create_date;
    u16 access_date;
    u16 cluster_high;
    u16 modify_time;
    u16 modify_date;
    u16 cluster_low;
    u32 size;
} __attribute__((packed)) fat32_dir_entry_t;

typedef struct {
    fat32_bpb_t bpb;
    u32 first_data_sector;
    u32 fat_start;
    u32 root_cluster;
    vfs_node_t* dev_node;
    int mounted;
} fat32_mount_t;

static vfs_fs_ops_t fat32_ops;

static int fat32_strcasecmp(const char* s1, const char* s2) {
    while (*s1 && *s2) {
        char c1 = *s1, c2 = *s2;
        if (c1 >= 'a' && c1 <= 'z') c1 -= 32;
        if (c2 >= 'a' && c2 <= 'z') c2 -= 32;
        if (c1 != c2) return c1 - c2;
        s1++; s2++;
    }
    return *s1 - *s2;
}

static u32 fat32_cluster_to_lba(fat32_mount_t* mnt, u32 cluster) {
    return mnt->first_data_sector + (cluster - 2) * mnt->bpb.sectors_per_cluster;
}

static u32 fat32_next_cluster(fat32_mount_t* mnt, u32 cluster) {
    u32 fat_offset = cluster * 4;
    u32 fat_sector = mnt->fat_start + (fat_offset / 512);
    u32 ent_offset = fat_offset % 512;
    u8 buf[512];
    if (vfs_block_read(mnt->dev_node, buf, 512, (u64)fat_sector * 512) != 512) return 0;
    u32 next = *(u32*)(buf + ent_offset) & 0x0FFFFFFF;
    if (next >= 0x0FFFFFF8) return 0;
    return next;
}

static char fat32_tolower(char c){ if(c>='A'&&c<='Z') return c+32; return c; }
static void fat32_format_name(const u8* raw, char* out) {
    int i = 0, j = 0;
    while (i < 8 && raw[i] != ' ') out[j++] = fat32_tolower(raw[i++]);
    if (raw[8] != ' ') {
        out[j++] = '.';
        for (int k = 8; k < 11 && raw[k] != ' '; k++) out[j++] = fat32_tolower(raw[k]);
    }
    out[j] = '\0';
}

static int fat32_find_entry(fat32_mount_t* mnt, u32 dir_cluster, const char* name, fat32_dir_entry_t* out) {
    u8 buf[512];
    u32 cluster = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        for (u32 s = 0; s < mnt->bpb.sectors_per_cluster; s++) {
            if (vfs_block_read(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) != 512) return -1;
            fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
            for (int i = 0; i < 16; i++) {
                if (ents[i].name[0] == 0x00) return -1;
                if ((u8)ents[i].name[0] == 0xE5) continue;
                if (ents[i].attr == 0x0F) continue;
                char formatted[13];
                fat32_format_name(ents[i].name, formatted);
                if (fat32_strcasecmp(formatted, name) == 0) {
                    *out = ents[i];
                    return 0;
                }
            }
        }
        cluster = fat32_next_cluster(mnt, cluster);
    }
    return -1;
}

static int fat32_vfs_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    fat32_mount_t* mnt = (fat32_mount_t*)dir->private;
    if (!mnt || !mnt->mounted) return -1;
    u32 dir_cluster = (u32)(u64)dir->fs_data;
    fat32_dir_entry_t ent;
    if (fat32_find_entry(mnt, dir_cluster, name, &ent) != 0) return -1;
    u32 cluster = ((u32)ent.cluster_high << 16) | ent.cluster_low;
    u32 type = (ent.attr & 0x10) ? VFS_DIR : VFS_FILE;
    vfs_node_t* node = vfs_create_node(name, type);
    if (!node) return -1;
    node->size = ent.size;
    node->private = mnt;
    node->fs_data = (void*)(u64)cluster;
    node->fs = &fat32_ops;
    node->parent = dir;
    *out = node;
    return 0;
}

static int fat32_vfs_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    fat32_mount_t* mnt = (fat32_mount_t*)node->private;
    if (!mnt || !mnt->mounted || node->type != VFS_FILE) return -1;
    if (offset >= node->size) return 0;
    u64 to_copy = node->size - offset;
    if (size < to_copy) to_copy = size;
    u32 cluster = (u32)(u64)node->fs_data;
    u32 cluster_size = mnt->bpb.sectors_per_cluster * 512;
    u32 skip_clusters = offset / cluster_size;
    u32 skip_bytes = offset % cluster_size;
    for (u32 i = 0; i < skip_clusters; i++) {
        cluster = fat32_next_cluster(mnt, cluster);
        if (cluster < 2) return 0;
    }
    u8 sec_buf[512];
    u64 copied = 0;
    while (copied < to_copy && cluster >= 2 && cluster < 0x0FFFFFF8) {
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        u32 bytes_in_cluster = cluster_size - skip_bytes;
        u64 chunk = to_copy - copied;
        if (chunk > bytes_in_cluster) chunk = bytes_in_cluster;
        u32 sec_off = skip_bytes / 512;
        u32 byte_off = skip_bytes % 512;
        u32 secs_to_read = (skip_bytes + chunk + 511) / 512;
        for (u32 s = 0; s < secs_to_read && copied < to_copy; s++) {
            if (vfs_block_read(mnt->dev_node, sec_buf, 512, (u64)(lba + sec_off + s) * 512) != 512) return copied;
            u32 start = (s == 0) ? byte_off : 0;
            u32 end = 512;
            if (copied + (end - start) > to_copy) end = start + (to_copy - copied);
            memcpy((u8*)buf + copied, sec_buf + start, end - start);
            copied += end - start;
        }
        skip_bytes = 0;
        cluster = fat32_next_cluster(mnt, cluster);
    }
    return copied;
}

static int fat32_vfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    fat32_mount_t* mnt = (fat32_mount_t*)dir->private;
    if (!mnt || !mnt->mounted || dir->type != VFS_DIR) return -1;
    u32 cluster = (u32)(u64)dir->fs_data;
    u32 n = 0, max = *count;
    u8 buf[512];
    while (cluster >= 2 && cluster < 0x0FFFFFF8 && n < max) {
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        for (u32 s = 0; s < mnt->bpb.sectors_per_cluster && n < max; s++) {
            if (vfs_block_read(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) != 512) break;
            fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
            for (int i = 0; i < 16 && n < max; i++) {
                if (ents[i].name[0] == 0x00) goto done;
                if ((u8)ents[i].name[0] == 0xE5) continue;
                if (ents[i].attr == 0x0F) continue;
                fat32_format_name(ents[i].name, entries[n].name);
                entries[n].type = (ents[i].attr & 0x10) ? VFS_DIR : VFS_FILE;
                entries[n].size = ents[i].size;
                n++;
            }
        }
        cluster = fat32_next_cluster(mnt, cluster);
    }
done:
    *count = n;
    return 0;
}

static int fat32_vfs_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir) {
    if (size) *size = node->size;
    if (mode) *mode = 0755;
    if (is_dir) *is_dir = (node->type == VFS_DIR) ? 1 : 0;
    return 0;
}

static int fat32_vfs_mount(vfs_node_t** root, const char* dev) {
    vfs_node_t* dev_node = vfs_resolve_path(dev);
    if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;
    fat32_mount_t* mnt = kmalloc(sizeof(fat32_mount_t));
    if (!mnt) return -1;
    memset(mnt, 0, sizeof(fat32_mount_t));
    mnt->dev_node = dev_node;
    u8 buf[512];
    if (vfs_block_read(dev_node, buf, 512, 0) != 512) { kfree(mnt); return -1; }
    memcpy(&mnt->bpb, buf, sizeof(fat32_bpb_t));
    if (mnt->bpb.bytes_per_sector != 512 || mnt->bpb.sectors_per_cluster == 0) { kfree(mnt); return -1; }
    u32 root_dir_sectors = ((mnt->bpb.root_entries * 32) + 511) / 512;
    mnt->fat_start = mnt->bpb.reserved_sectors;
    mnt->first_data_sector = mnt->fat_start + (mnt->bpb.fat_count * mnt->bpb.fat_size_32) + root_dir_sectors;
    mnt->root_cluster = mnt->bpb.root_cluster;
    mnt->mounted = 1;
    vfs_node_t* root_node = vfs_create_node("", VFS_DIR);
    if (!root_node) { kfree(mnt); return -1; }
    root_node->mode = 0755;
    root_node->private = mnt;
    root_node->fs_data = (void*)(u64)mnt->root_cluster;
    root_node->fs = &fat32_ops;
    *root = root_node;
    return 0;
}

static int fat32_vfs_unmount(vfs_node_t* root) {
    if (!root || !root->private) return -1;
    kfree(root->private);
    return 0;
}

static int fat32_write_fat(fat32_mount_t* mnt, u32 cluster, u32 value) {
    u32 fat_offset = cluster * 4;
    u32 fat_sector = mnt->fat_start + (fat_offset / 512);
    u32 ent_offset = fat_offset % 512;
    u8 buf[512];
    for (u32 f = 0; f < mnt->bpb.fat_count; f++) {
        u32 sec = fat_sector + f * mnt->bpb.fat_size_32;
        if (vfs_block_read(mnt->dev_node, buf, 512, (u64)sec * 512) != 512) return -1;
        *(u32*)(buf + ent_offset) = (*(u32*)(buf + ent_offset) & 0xF0000000) | (value & 0x0FFFFFFF);
        if (vfs_block_write(mnt->dev_node, buf, 512, (u64)sec * 512) != 512) return -1;
    }
    return 0;
}

static u32 fat32_alloc_cluster(fat32_mount_t* mnt) {
    u32 total = mnt->bpb.total_sectors_32 ? mnt->bpb.total_sectors_32 : mnt->bpb.total_sectors_16;
    u32 data_sectors = total - mnt->first_data_sector;
    u32 max_clusters = data_sectors / mnt->bpb.sectors_per_cluster + 2;
    u8 buf[512];
    for (u32 c = 2; c < max_clusters; c++) {
        u32 fat_offset = c * 4;
        u32 sec = mnt->fat_start + (fat_offset / 512);
        u32 ent = fat_offset % 512;
        if (vfs_block_read(mnt->dev_node, buf, 512, (u64)sec * 512) != 512) return 0;
        u32 val = *(u32*)(buf + ent) & 0x0FFFFFFF;
        if (val == 0) {
            if (fat32_write_fat(mnt, c, 0x0FFFFFF8) != 0) return 0;
            /* zero cluster */
            u8 z[512]; memset(z, 0, 512);
            u32 lba = fat32_cluster_to_lba(mnt, c);
            for (u32 s = 0; s < mnt->bpb.sectors_per_cluster; s++)
                vfs_block_write(mnt->dev_node, z, 512, (u64)(lba + s) * 512);
            return c;
        }
    }
    return 0;
}

static int fat32_set_entry_cluster(fat32_mount_t* mnt, u32 dir_cluster, const char* name, u32 new_cluster, u32 new_size) {
    u8 buf[512]; u32 cluster = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        for (u32 s = 0; s < mnt->bpb.sectors_per_cluster; s++) {
            if (vfs_block_read(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) != 512) return -1;
            fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
            for (int i = 0; i < 16; i++) {
                if (ents[i].name[0] == 0x00) return -1;
                if ((u8)ents[i].name[0] == 0xE5 || ents[i].attr == 0x0F) continue;
                char formatted[13]; fat32_format_name(ents[i].name, formatted);
                if (fat32_strcasecmp(formatted, name) == 0) {
                    ents[i].cluster_low = new_cluster & 0xFFFF;
                    ents[i].cluster_high = (new_cluster >> 16) & 0xFFFF;
                    ents[i].size = new_size;
                    return vfs_block_write(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) == 512 ? 0 : -1;
                }
            }
        }
        cluster = fat32_next_cluster(mnt, cluster);
    }
    return -1;
}

static int fat32_make_short_name(const char* name, u8 out[11]) {
    memset(out, ' ', 11);
    int i = 0, j = 0;
    while (name[i] && name[i] != '.' && j < 8) {
        char c = name[i++];
        if (c >= 'a' && c <= 'z') c -= 32;
        out[j++] = c;
    }
    while (name[i] && name[i] != '.') i++;
    if (name[i] == '.') { i++; int k = 8; while (name[i] && k < 11) { char c = name[i++]; if (c >= 'a' && c <= 'z') c -= 32; out[k++] = c; } }
    return (j > 0) ? 0 : -1;
}

static int fat32_dir_add(fat32_mount_t* mnt, u32 dir_cluster, const char* name, u32 file_cluster, u32 size, u8 attr) {
    u8 buf[512]; u32 cluster = dir_cluster, last = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        last = cluster;
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        for (u32 s = 0; s < mnt->bpb.sectors_per_cluster; s++) {
            if (vfs_block_read(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) != 512) return -1;
            fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
            for (int i = 0; i < 16; i++) {
                if (ents[i].name[0] == 0x00 || (u8)ents[i].name[0] == 0xE5) {
                    memset(&ents[i], 0, sizeof(ents[i]));
                    fat32_make_short_name(name, ents[i].name);
                    ents[i].attr = attr;
                    ents[i].cluster_low = file_cluster & 0xFFFF;
                    ents[i].cluster_high = (file_cluster >> 16) & 0xFFFF;
                    ents[i].size = size;
                    return vfs_block_write(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) == 512 ? 0 : -1;
                }
            }
        }
        cluster = fat32_next_cluster(mnt, cluster);
    }
    /* extend directory */
    u32 nc = fat32_alloc_cluster(mnt); if (!nc) return -1;
    fat32_write_fat(mnt, last, nc);
    u32 lba = fat32_cluster_to_lba(mnt, nc);
    if (vfs_block_read(mnt->dev_node, buf, 512, (u64)lba * 512) != 512) return -1;
    fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
    memset(&ents[0], 0, sizeof(ents[0]));
    fat32_make_short_name(name, ents[0].name);
    ents[0].attr = attr; ents[0].cluster_low = file_cluster & 0xFFFF; ents[0].cluster_high = (file_cluster >> 16) & 0xFFFF; ents[0].size = size;
    return vfs_block_write(mnt->dev_node, buf, 512, (u64)lba * 512) == 512 ? 0 : -1;
}

static int fat32_vfs_create(vfs_node_t* dir, const char* name, u32 mode) {
    (void)mode;
    fat32_mount_t* mnt = (fat32_mount_t*)dir->private;
    if (!mnt || !mnt->mounted) return -1;
    u32 dir_cluster = (u32)(u64)dir->fs_data;
    fat32_dir_entry_t ent;
    if (fat32_find_entry(mnt, dir_cluster, name, &ent) == 0) return 0; /* exists */
    return fat32_dir_add(mnt, dir_cluster, name, 0, 0, 0x20);
}

static int fat32_vfs_mkdir(vfs_node_t* dir, const char* name, u32 mode) {
    (void)mode;
    fat32_mount_t* mnt = (fat32_mount_t*)dir->private;
    if (!mnt || !mnt->mounted) return -1;
    u32 dir_cluster = (u32)(u64)dir->fs_data;
    fat32_dir_entry_t ent;
    if (fat32_find_entry(mnt, dir_cluster, name, &ent) == 0) return -1;
    u32 nc = fat32_alloc_cluster(mnt); if (!nc) return -1;
    /* init . and .. */
    u8 buf[512]; memset(buf, 0, 512);
    fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
    memset(ents[0].name, ' ', 11); ents[0].name[0]='.'; ents[0].attr=0x10; ents[0].cluster_low=nc&0xFFFF; ents[0].cluster_high=(nc>>16)&0xFFFF;
    memset(ents[1].name, ' ', 11); ents[1].name[0]='.'; ents[1].name[1]='.'; ents[1].attr=0x10;
    u32 pc = dir_cluster == mnt->root_cluster ? 0 : dir_cluster;
    ents[1].cluster_low=pc&0xFFFF; ents[1].cluster_high=(pc>>16)&0xFFFF;
    u32 lba = fat32_cluster_to_lba(mnt, nc);
    if (vfs_block_write(mnt->dev_node, buf, 512, (u64)lba * 512) != 512) return -1;
    return fat32_dir_add(mnt, dir_cluster, name, nc, 0, 0x10);
}

static int fat32_vfs_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) {
    fat32_mount_t* mnt = (fat32_mount_t*)node->private;
    if (!mnt || !mnt->mounted || node->type != VFS_FILE) return -1;
    if (size == 0) return 0;
    u32 cluster = (u32)(u64)node->fs_data;
    u32 cluster_size = mnt->bpb.sectors_per_cluster * 512;
    if (cluster < 2) {
        cluster = fat32_alloc_cluster(mnt); if (!cluster) return -1;
        node->fs_data = (void*)(u64)cluster;
        fat32_set_entry_cluster(mnt, (u32)(u64)node->parent->fs_data, node->name, cluster, 0);
    }
    /* ensure clusters up to offset+size */
    u64 end = offset + size;
    u32 need_clusters = (u32)((end + cluster_size - 1) / cluster_size);
    if (need_clusters == 0) need_clusters = 1;
    u32 c = cluster, last = c, count = 1;
    while (count < need_clusters) {
        u32 n = fat32_next_cluster(mnt, c);
        if (n < 2) { n = fat32_alloc_cluster(mnt); if (!n) return -1; fat32_write_fat(mnt, c, n); }
        last = c = n; count++;
    }
    /* write data */
    u8 sec[512];
    u64 written = 0;
    c = cluster;
    u32 ci = 0;
    while (written < size && c >= 2 && c < 0x0FFFFFF8) {
        u32 cstart = ci * cluster_size;
        u32 cend = cstart + cluster_size;
        if (cend > offset && cstart < end) {
            u32 lba = fat32_cluster_to_lba(mnt, c);
            for (u32 s = 0; s < mnt->bpb.sectors_per_cluster && written < size; s++) {
                u64 foff = (u64)cstart + s * 512;
                if (foff + 512 <= offset || foff >= end) continue;
                if (foff < offset || foff + 512 > end) {
                    if (vfs_block_read(mnt->dev_node, sec, 512, (u64)(lba + s) * 512) != 512) memset(sec,0,512);
                }
                u32 bstart = (foff < offset) ? (u32)(offset - foff) : 0;
                u32 bend = (foff + 512 > end) ? (u32)(end - foff) : 512;
                memcpy(sec + bstart, (const u8*)buf + (foff + bstart - offset), bend - bstart);
                if (vfs_block_write(mnt->dev_node, sec, 512, (u64)(lba + s) * 512) != 512) return written;
                if (foff + bend > offset + written) written = foff + bend - offset;
            }
        }
        ci++; c = fat32_next_cluster(mnt, c);
    }
    u32 new_size = node->size;
    if (offset + written > new_size) new_size = (u32)(offset + written);
    node->size = new_size;
    fat32_set_entry_cluster(mnt, (u32)(u64)node->parent->fs_data, node->name, (u32)(u64)node->fs_data, new_size);
    return (int)written;
}

static int fat32_vfs_unlink(vfs_node_t* dir, const char* name) {
    fat32_mount_t* mnt = (fat32_mount_t*)dir->private;
    if (!mnt || !mnt->mounted) return -1;
    u32 dir_cluster = (u32)(u64)dir->fs_data;
    u8 buf[512]; u32 cluster = dir_cluster;
    while (cluster >= 2 && cluster < 0x0FFFFFF8) {
        u32 lba = fat32_cluster_to_lba(mnt, cluster);
        for (u32 s = 0; s < mnt->bpb.sectors_per_cluster; s++) {
            if (vfs_block_read(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) != 512) return -1;
            fat32_dir_entry_t* ents = (fat32_dir_entry_t*)buf;
            for (int i = 0; i < 16; i++) {
                if (ents[i].name[0] == 0x00) return -1;
                if ((u8)ents[i].name[0] == 0xE5 || ents[i].attr == 0x0F) continue;
                char formatted[13]; fat32_format_name(ents[i].name, formatted);
                if (fat32_strcasecmp(formatted, name) == 0) {
                    u32 fc = ((u32)ents[i].cluster_high << 16) | ents[i].cluster_low;
                    /* free cluster chain */
                    while (fc >= 2 && fc < 0x0FFFFFF8) { u32 n=fat32_next_cluster(mnt,fc); fat32_write_fat(mnt,fc,0); fc=n; }
                    ents[i].name[0] = 0xE5;
                    return vfs_block_write(mnt->dev_node, buf, 512, (u64)(lba + s) * 512) == 512 ? 0 : -1;
                }
            }
        }
        cluster = fat32_next_cluster(mnt, cluster);
    }
    return -1;
}

static int fat32_vfs_sync(vfs_node_t* root) { (void)root; return 0; }

static int fat32_vfs_format(const char* dev) {
    vfs_node_t* dev_node = vfs_resolve_path(dev);
    if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;
    u64 dev_size = dev_node->size;
    if (dev_size < 16 * 1024 * 1024) return -1;
    u32 total_sectors = (u32)(dev_size / 512);
    u32 spc = 8; /* 4K clusters for typical boot partitions */
    if (total_sectors > 0x400000) spc = 16;
    u32 reserved = 32;
    u32 fat_count = 2;
    /* estimate fat size */
    u32 data_sectors = total_sectors - reserved;
    u32 fat_size = ((data_sectors / spc + 2) * 4 + 511) / 512;
    fat_size = ((data_sectors - fat_count * fat_size) / spc + 2) * 4;
    fat_size = (fat_size + 511) / 512;
    u8 sec[512];
    /* boot sector */
    memset(sec, 0, 512);
    sec[0]=0xEB; sec[1]=0x58; sec[2]=0x90;
    memcpy(sec+3, "MSWIN4.1", 8);
    *(u16*)(sec+11)=512; sec[13]=spc; *(u16*)(sec+14)=reserved; sec[16]=fat_count;
    *(u16*)(sec+17)=0; *(u16*)(sec+19)=0; sec[21]=0xF8; *(u16*)(sec+22)=0;
    *(u16*)(sec+24)=63; *(u16*)(sec+26)=255; *(u32*)(sec+28)=0; *(u32*)(sec+32)=total_sectors;
    *(u32*)(sec+36)=fat_size; *(u16*)(sec+40)=0; *(u16*)(sec+42)=0; *(u32*)(sec+44)=2;
    *(u16*)(sec+48)=1; *(u16*)(sec+50)=6;
    sec[64]=0x80; sec[66]=0x29; *(u32*)(sec+67)=0x12345678;
    memcpy(sec+71, "UTMS7 BOOT ", 11); memcpy(sec+82, "FAT32   ", 8);
    sec[510]=0x55; sec[511]=0xAA;
    if (vfs_block_write(dev_node, sec, 512, 0) != 512) return -1;
    /* FSInfo */
    memset(sec,0,512); *(u32*)(sec+0)=0x41615252; *(u32*)(sec+484)=0x61417272; *(u32*)(sec+488)=0xFFFFFFFF; *(u32*)(sec+492)=2; sec[510]=0x55; sec[511]=0xAA;
    vfs_block_write(dev_node, sec, 512, 512);
    /* backup boot */
    memset(sec, 0, 512);
    sec[0]=0xEB; sec[1]=0x58; sec[2]=0x90; memcpy(sec+3,"MSWIN4.1",8);
    *(u16*)(sec+11)=512; sec[13]=spc; *(u16*)(sec+14)=reserved; sec[16]=fat_count;
    sec[21]=0xF8; *(u32*)(sec+32)=total_sectors; *(u32*)(sec+36)=fat_size; *(u32*)(sec+44)=2;
    *(u16*)(sec+48)=1; *(u16*)(sec+50)=6; sec[64]=0x80; sec[66]=0x29; *(u32*)(sec+67)=0x12345678;
    memcpy(sec+71,"UTMS7 BOOT ",11); memcpy(sec+82,"FAT32   ",8); sec[510]=0x55; sec[511]=0xAA;
    vfs_block_write(dev_node, sec, 512, 6*512);
    /* FATs */
    memset(sec,0,512);
    for (u32 f=0; f<fat_count; f++) {
        for (u32 s=0; s<fat_size; s++) {
            memset(sec,0,512);
            if (s==0) { *(u32*)(sec)=0x0FFFFFF8; *(u32*)(sec+4)=0x0FFFFFFF; *(u32*)(sec+8)=0x0FFFFFF8; /* root cluster EOC */ }
            vfs_block_write(dev_node, sec, 512, (u64)(reserved + f*fat_size + s)*512);
        }
    }
    /* zero root cluster */
    u32 first_data = reserved + fat_count*fat_size;
    memset(sec,0,512);
    for (u32 s=0; s<spc; s++) vfs_block_write(dev_node, sec, 512, (u64)(first_data + s)*512);
    return 0;
}

static vfs_fs_ops_t fat32_ops = {
    .name = "fat32",
    .mount = fat32_vfs_mount,
    .unmount = fat32_vfs_unmount,
    .lookup = fat32_vfs_lookup,
    .create = fat32_vfs_create,
    .mkdir = fat32_vfs_mkdir,
    .unlink = fat32_vfs_unlink,
    .read = fat32_vfs_read,
    .write = fat32_vfs_write,
    .readdir = fat32_vfs_readdir,
    .stat = fat32_vfs_stat,
    .format = fat32_vfs_format,
    .sync = fat32_vfs_sync,
};

int fat32_register(void) {
    return vfs_register_fs(&fat32_ops);
}

#include "../../include/fs_auto.h"
FS_REGISTER("fat32", fat32_register);
