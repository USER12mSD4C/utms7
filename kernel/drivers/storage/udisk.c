#include "../../../include/udisk.h"
#include "../../../include/string.h"
#include "../../../include/gpt.h"
#include "../../core/vfs.h"
#include "disk.h"
#include "../../core/memory.h"
#include "../gpu/drm.h"
#include "../../../include/shell_api.h"
#include "../../../include/mbr.h"

static disk_info_t disks[4];
static int scanned = 0;
static u64 last_scan_tick = 0;
extern u32 get_ticks(void);

int udisk_init(void);

int parse_devname(const char* devname, int* disk, int* part) {
    if (!devname) return -1;

    if (devname[0] != '/' || devname[1] != 'd' || devname[2] != 'e' ||
        devname[3] != 'v' || devname[4] != '/' || devname[5] != 's' ||
        devname[6] != 'd') {
        return -1;
    }

    *disk = devname[7] - 'a';
    if (*disk < 0 || *disk > 3) return -1;

    if (devname[8] == '\0') {
        *part = 0;
    } else {
        *part = 0;
        for (int i = 8; devname[i] >= '0' && devname[i] <= '9'; i++) {
            *part = *part * 10 + (devname[i] - '0');
        }
    }

    return 0;
}

int udisk_add_partition(int disk_num, int part_num, u64 start_lba, u64 end_lba, int type) {
    if (disk_num < 0 || disk_num > 3) return -1;
    if (part_num < 1 || part_num > UDISK_MAX_PARTITIONS) return -1;

    disk_info_t* d = &disks[disk_num];
    if (!d || !d->present) return -1;

    int idx = part_num - 1;
    partition_t* p = &d->partitions[idx];

    p->present = 1;
    p->disk_num = disk_num;
    p->partition_num = part_num;
    p->start_lba = start_lba;
    p->end_lba = end_lba;
    p->size = (end_lba - start_lba + 1) * 512;
    p->type = type;
    snprintf(p->name, UDISK_NAME_LEN, "Partition %d", part_num);

    if (d->partition_count < part_num) {
        d->partition_count = part_num;
    }

    return 0;
}

static void read_mbr_partitions(int disk_num, disk_info_t* d) {
    u8 drive = 0x80 + disk_num;
    int count = mbr_read_partitions(drive);
    if (count <= 0) return;

    d->is_gpt = 0;
    d->partition_count = (count > UDISK_MAX_PARTITIONS) ? UDISK_MAX_PARTITIONS : (u8)count;

    for (int i = 0; i < d->partition_count; i++) {
        mbr_entry_t e;
        if (mbr_get_entry(i, &e) != 0) {
            d->partitions[i].present = 0;
            continue;
        }

        partition_t* p = &d->partitions[i];
        p->present = 1;
        p->disk_num = disk_num;
        p->partition_num = i + 1;
        p->start_lba = e.lba_start;
        p->end_lba = e.lba_start + e.lba_count - 1;
        p->size = (u64)e.lba_count * 512;

        if (e.type == 0x83) p->type = PARTITION_UFS;
        else if (e.type == 0x0B || e.type == 0x0C || e.type == 0xEF) p->type = PARTITION_FAT32;
        else p->type = PARTITION_UNKNOWN;

        snprintf(p->name, UDISK_NAME_LEN, "Partition %d", i + 1);
    }
}

static void read_gpt_partitions(int disk_num, disk_info_t* d) {
    u8 header_buf[512] __attribute__((aligned(16)));

    disk_set_disk(disk_num);
    if (disk_read(0, 1, header_buf) != 0) return;
    if (header_buf[510] != 0x55 || header_buf[511] != 0xAA) return;

    int gpt_protective = 0;
    for (int i = 0; i < 4; i++) {
        if (header_buf[446 + i * 16 + 4] == 0xEE) {
            gpt_protective = 1;
            break;
        }
    }
    if (!gpt_protective) return;

    u8 gpt_buf[512] __attribute__((aligned(16)));
    if (disk_read(1, 1, gpt_buf) != 0) return;

    typedef struct {
        u64 signature;
        u32 revision;
        u32 header_size;
        u32 header_crc32;
        u32 reserved;
        u64 my_lba;
        u64 alternate_lba;
        u64 first_usable_lba;
        u64 last_usable_lba;
        u8 disk_guid[16];
        u64 partition_entry_lba;
        u32 num_partition_entries;
        u32 partition_entry_size;
        u32 partition_entries_crc32;
    } __attribute__((packed)) gpt_hdr;

    gpt_hdr h;
    memcpy(&h, gpt_buf, sizeof(h));
    if (h.signature != 0x5452415020494645ULL) return;

    d->is_gpt = 1;
    d->partition_count = 0;

    u32 entries_per_sector = 512 / h.partition_entry_size;
    u32 sectors_needed = (h.num_partition_entries + entries_per_sector - 1) / entries_per_sector;

    for (u32 s = 0; s < sectors_needed && d->partition_count < UDISK_MAX_PARTITIONS; s++) {
        u8 sec[512] __attribute__((aligned(16)));
        if (disk_read((u32)(h.partition_entry_lba + s), 1, sec) != 0) return;

        for (u32 j = 0; j < entries_per_sector && d->partition_count < UDISK_MAX_PARTITIONS; j++) {
            u8* entry = sec + j * h.partition_entry_size;
            u8 all_zero = 1;

            for (int k = 0; k < 16; k++) {
                if (entry[k]) {
                    all_zero = 0;
                    break;
                }
            }
            if (all_zero) continue;

            partition_t* p = &d->partitions[d->partition_count];
            p->present = 1;
            p->disk_num = disk_num;
            p->partition_num = d->partition_count + 1;
            p->start_lba = *(u64*)(entry + 32);
            p->end_lba = *(u64*)(entry + 40);
            p->size = (p->end_lba - p->start_lba + 1) * 512;

            u8* guid = entry;
            if (memcmp(guid, gpt_get_ufs_guid(), 16) == 0) p->type = PARTITION_UFS;
            else if (memcmp(guid, gpt_get_efi_guid(), 16) == 0) p->type = PARTITION_FAT32;
            else if (memcmp(guid, gpt_get_linux_guid(), 16) == 0) p->type = PARTITION_EXT4;
            else p->type = PARTITION_UNKNOWN;

            u16* name_utf16 = (u16*)(entry + 56);
            for (int k = 0; k < 36 && k < UDISK_NAME_LEN - 1; k++) {
                p->name[k] = name_utf16[k] & 0xFF;
                if (p->name[k] == 0) break;
            }
            p->name[UDISK_NAME_LEN - 1] = '\0';

            d->partition_count++;
        }
    }
}

static void scan_disk(int disk_num) {
    disk_info_t* d = &disks[disk_num];
    memset(d, 0, sizeof(disk_info_t));

    u8 drive = 0x80 + disk_num;
    u64 sectors = disk_get_sectors(drive);
    if (sectors == 0) return;

    d->present = 1;
    d->disk_num = disk_num;
    d->total_sectors = sectors;
    d->sector_size = 512;

    disk_get_model(drive, d->model);

    read_gpt_partitions(disk_num, d);
    if (d->partition_count == 0) {
        read_mbr_partitions(disk_num, d);
    }
}

int udisk_init(void) {
    memset(disks, 0, sizeof(disks));
    scanned = 0;
    return 0;
}

int udisk_scan(void) {
    if (scanned && get_ticks() - last_scan_tick < 50) {
        return 0;
    }

    for (int i = 0; i < 4; i++) {
        scan_disk(i);
    }

    scanned = 1;
    last_scan_tick = get_ticks();
    return 0;
}

disk_info_t* udisk_get_info(int disk_num) {
    if (disk_num < 0 || disk_num > 3) return NULL;
    udisk_scan();
    return &disks[disk_num];
}

partition_t* udisk_get_partition(const char* devname) {
    int disk, part;
    if (parse_devname(devname, &disk, &part) != 0) return NULL;

    udisk_scan();

    if (disk < 0 || disk > 3) return NULL;

    disk_info_t* d = &disks[disk];
    if (!d || !d->present) return NULL;
    if (part == 0) return NULL;

    for (int i = 0; i < d->partition_count; i++) {
        if (d->partitions[i].present && d->partitions[i].partition_num == part) {
            return &d->partitions[i];
        }
    }

    return NULL;
}

int udisk_create_mbr(int disk) {
    u8 sector[512];
    disk_set_disk(disk);
    memset(sector, 0, 512);
    sector[510] = 0x55;
    sector[511] = 0xAA;

    if (disk_write(0, 1, sector) != 0) return -1;

    scanned = 0;
    udisk_scan();
    return 0;
}

int udisk_create_gpt(int disk) {
    char dev_path[16];
    snprintf(dev_path, sizeof(dev_path), "/dev/sd%c", 'a' + disk);

    vfs_node_t* dev_node = vfs_resolve_path(dev_path);
    if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;

    if (gpt_create_table(dev_node) != 0) return -1;

    scanned = 0;
    udisk_scan();
    return 0;
}

int udisk_create_partition(const char* devname, u64 size_mb, partition_type_t type) {
    int disk, part;
    if (parse_devname(devname, &disk, &part) != 0 || part != 0) return -1;

    udisk_scan();

    disk_info_t* d = &disks[disk];
    if (!d || !d->present) return -1;

    u64 size_sectors = (size_mb * 1024 * 1024) / 512;
    u64 start_lba = 2048;

    for (int i = 0; i < d->partition_count; i++) {
        if (d->partitions[i].present) {
            if (d->partitions[i].end_lba + 1 > start_lba) {
                start_lba = d->partitions[i].end_lba + 1;
            }
        }
    }

    start_lba = (start_lba + 2047) & ~2047ULL;

    if (start_lba >= d->total_sectors) return -1;

    u64 max_sectors = d->total_sectors - start_lba;

    if (size_sectors > max_sectors) {
        size_sectors = max_sectors;
        size_sectors = (size_sectors / 8) * 8;
    }

    if (size_sectors == 0) {
        return -1;
    }

    char dev_path[16];
    snprintf(dev_path, sizeof(dev_path), "/dev/sd%c", 'a' + disk);

    vfs_node_t* dev_node = vfs_resolve_path(dev_path);
    if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;

    int res;

    if (d->is_gpt) {
        const u8* guid;

        if (type == PARTITION_UFS) guid = gpt_get_ufs_guid();
        else if (type == PARTITION_FAT32) guid = gpt_get_efi_guid();
        else guid = gpt_get_linux_guid();

        res = gpt_add_partition(dev_node, start_lba, size_sectors, guid);
    } else {
        u8 mbr_type;

        if (type == PARTITION_UFS) mbr_type = 0x83;
        else if (type == PARTITION_FAT32) mbr_type = 0x0C;
        else mbr_type = 0x83;

        res = mbr_add_partition(0x80 + disk, start_lba, size_sectors, mbr_type);
    }

    if (res != 0) return -1;

    scanned = 0;
    udisk_scan();
    return 0;
}

int udisk_delete_partition(const char* devname) {
    int disk, part;
    if (parse_devname(devname, &disk, &part) != 0 || part == 0) return -1;

    udisk_scan();

    disk_info_t* d = &disks[disk];
    if (!d || !d->present) return -1;

    if (d->is_gpt) {
        char dev_path[16];
        snprintf(dev_path, sizeof(dev_path), "/dev/sd%c", 'a' + disk);

        vfs_node_t* dev_node = vfs_resolve_path(dev_path);
        if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;

        if (gpt_add_partition(dev_node, 0, 0, gpt_get_empty_guid()) != 0) return -1;
    } else {
        u8 sector[512];
        disk_set_disk(disk);

        if (disk_read(0, 1, sector) != 0) return -1;

        for (int i = 0; i < 4; i++) {
            u8* entry = sector + 446 + i * 16;
            if (entry[4] != 0 && (i + 1) == part) {
                memset(entry, 0, 16);
                break;
            }
        }

        if (disk_write(0, 1, sector) != 0) return -1;
    }

    scanned = 0;
    udisk_scan();
    return 0;
}

int udisk_set_type(const char* devname, partition_type_t type) {
    int disk, part;
    if (parse_devname(devname, &disk, &part) != 0 || part == 0) return -1;

    partition_t* p = udisk_get_partition(devname);
    if (!p) return -1;

    disk_info_t* d = &disks[disk];

    if (d->is_gpt) {
        const u8* guid;

        if (type == PARTITION_UFS) guid = gpt_get_ufs_guid();
        else if (type == PARTITION_FAT32) guid = gpt_get_efi_guid();
        else guid = gpt_get_linux_guid();

        char dev_path[16];
        snprintf(dev_path, sizeof(dev_path), "/dev/sd%c", 'a' + disk);

        vfs_node_t* dev_node = vfs_resolve_path(dev_path);
        if (!dev_node || dev_node->type != VFS_BLOCK_DEVICE) return -1;

        if (gpt_add_partition(dev_node, p->start_lba, p->end_lba - p->start_lba + 1, guid) != 0) {
            return -1;
        }
    } else {
        u8 sector[512];
        disk_set_disk(disk);

        if (disk_read(0, 1, sector) != 0) return -1;

        for (int i = 0; i < 4; i++) {
            u8* entry = sector + 446 + i * 16;
            if (entry[4] != 0 && (i + 1) == part) {
                if (type == PARTITION_UFS) entry[4] = 0x83;
                else if (type == PARTITION_FAT32) entry[4] = 0x0C;
                else entry[4] = 0x83;
                break;
            }
        }

        if (disk_write(0, 1, sector) != 0) return -1;
    }

    scanned = 0;
    udisk_scan();
    return 0;
}

int udisk_format_partition(const char* devname, const char* fstype) {
    partition_t* p = udisk_get_partition(devname);
    if (!p) return -1;

    return vfs_format(fstype, devname);
}
