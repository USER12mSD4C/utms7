#include "../../include/types.h"
#include "../core/vfs.h"
#include "../core/memory.h"
#include "../core/sched.h"
#include "../../include/string.h"
#include "../../include/udisk.h"
#include "../drivers/storage/disk.h"
#include "../drivers/gpu/drm.h"
#include "../drivers/gpu/i915.h"
#include "../drivers/gpu/amdgpu.h"
#include "../drivers/gpu/nouveau.h"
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

typedef struct pending_node {
    char path[64];
    u32 type;
    vfs_fs_ops_t *ops;
    void *private;
    struct pending_node *next;
} pending_node_t;
static pending_node_t *pending_node_list = NULL;
vfs_node_t* devfs_register_node(const char *path, u32 type, vfs_fs_ops_t *ops, void *private);

static vfs_node_t* devfs_net_dir = NULL;
static vfs_fs_ops_t devfs_netdev_ops;
static vfs_node_t* devfs_drm_dir = NULL;
static vfs_node_t* devfs_drm_card = NULL;
static vfs_fs_ops_t devfs_drm_ops;
static vfs_node_t* devfs_fb0_node = NULL;
static vfs_fs_ops_t devfs_fb0_ops;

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

u64 devfs_node_private(u64 node_ptr) {
    vfs_node_t* node = (vfs_node_t*)node_ptr;
    if (!node || (u64)node < 0x100000ULL || (u64)node >= 0x40000000ULL) return 0;
    return (u64)node->private;
}

static int devfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    if (!dir || dir->type != VFS_DIR || !entries || !count) return -1;

    u32 max = *count;
    u32 n = 0;
    u64 pos = 0;
    /* NOTE: fill from the start every call. sys_getdents64 slices by the
     * per-fd offset; applying dir->dir_offset here too double-slices and
     * makes `ls /dev` show an empty directory after the first call. */

    if (dir == devfs_root_node) {
        udisk_scan();

        for (int i = 0; i < 4 && n < max; i++) {
            u8 drive = 0x80 + i;
            u64 sectors = disk_get_sectors(drive);
            if (sectors == 0) continue;

            {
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

                    {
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
        {
            u32 dup = 0;
            for (u32 j = 0; j < n; j++) {
                if (strcmp(entries[j].name, c->name) == 0) { dup = 1; break; }
            }
            if (dup) { c = c->next; continue; }
            strncpy(entries[n].name, c->name, VFS_MAX_NAME - 1);
            entries[n].name[VFS_MAX_NAME - 1] = '\0';
            entries[n].type = c->type;
            entries[n].size = c->size;
            n++;
        }
        pos++;
        c = c->next;
    }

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

/* DRM devfs ops */
extern int drm_ioctl(unsigned int cmd, unsigned long arg);
extern drm_device_t drm_dev;
extern int copy_to_user(void* d, const void* s, u64 n);
extern int drm_pop_event(void* out);
extern int drm_events_pending(void);
static int devfs_drm_read(vfs_node_t* n, void* b, u64 s, u64 o){
    (void)n; (void)o;
    int total = 0;
    while ((u64)total + 32 <= s) {
        struct { u32 type; u32 length; u64 user_data; u32 tv_sec; u32 tv_usec; u32 sequence; u32 crtc_id; } ev;
        if (!drm_pop_event(&ev)) break;
        if (copy_to_user((u8*)b + total, &ev, sizeof(ev)) != 0) return total ? total : -14;
        total += (int)sizeof(ev);
    }
    return total;
}
static int devfs_drm_write(vfs_node_t* n, const void* b, u64 s, u64 o){ (void)n;(void)b;(void)o; return (int)s; }
static vfs_fs_ops_t devfs_drm_ops = { .name="devfs_drm", .read=devfs_drm_read, .write=devfs_drm_write, .stat=devfs_stat };

/* fb0 */
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOPUT_VSCREENINFO 0x4601
#define FBIOGET_FSCREENINFO 0x4602
#define FBIOPAN_DISPLAY     0x4606
#define FBIOBLANK           0x4611
struct fb_fix_screeninfo { char id[16]; unsigned long smem_start; u32 smem_len; u32 type; u32 type_aux; u32 visual; u16 xpanstep,ypanstep,ywrapstep; u32 line_length; unsigned long mmio_start; u32 mmio_len; u32 accel; u16 capabilities; u16 reserved[2]; };
struct fb_bitfield { u32 offset,length,msb_right; };
struct fb_var_screeninfo { u32 xres,yres,xres_virtual,yres_virtual,xoffset,yoffset,bits_per_pixel,grayscale; struct fb_bitfield red,green,blue,transp; u32 nonstd,activate,height,width,accel_flags,pixclock,left_margin,right_margin,upper_margin,lower_margin,hsync_len,vsync_len,sync,vmode,rotate,colorspace,reserved[4]; };
extern int copy_to_user(void* d, const void* s, u64 n);
extern int copy_from_user(void* d, const void* s, u64 n);
static int devfs_fb0_ioctl(vfs_node_t* node, unsigned long req, unsigned long arg){
    (void)node; drm_framebuffer_t* fb=&drm_dev.primary_fb;
    if(req==FBIOGET_FSCREENINFO){ struct fb_fix_screeninfo fix; memset(&fix,0,sizeof(fix)); strncpy(fix.id,"utms7fb",15); fix.smem_start=(unsigned long)fb->paddr; fix.smem_len=(u32)fb->size; fix.type=0; fix.visual=2; fix.line_length=fb->pitch; if(arg){ if(copy_to_user((void*)arg,&fix,sizeof(fix))!=0) return -14; } return 0; }
    if(req==FBIOGET_VSCREENINFO||req==FBIOPUT_VSCREENINFO){ struct fb_var_screeninfo var; memset(&var,0,sizeof(var)); var.xres=fb->width; var.yres=fb->height; var.xres_virtual=fb->width; var.yres_virtual=fb->height; var.bits_per_pixel=fb->bpp; var.red.offset=16; var.red.length=8; var.green.offset=8; var.green.length=8; var.blue.offset=0; var.blue.length=8; var.transp.offset=24; var.transp.length=8; if(arg){ if(req==FBIOPUT_VSCREENINFO){ struct fb_var_screeninfo uv; if(copy_from_user(&uv,(void*)arg,sizeof(uv))!=0) return -14; } if(copy_to_user((void*)arg,&var,sizeof(var))!=0) return -14; } return 0; }
    if(req==FBIOPAN_DISPLAY||req==FBIOBLANK) return 0;
    return -25;
}
static int devfs_fb0_read(vfs_node_t* n, void* buf, u64 size, u64 offset){
    (void)n; drm_framebuffer_t* fb=&drm_dev.primary_fb;
    if(!fb->vaddr || offset >= fb->size) return 0;
    u64 avail = fb->size - offset; if(size > avail) size = avail;
    memcpy(buf, (u8*)fb->vaddr + offset, size); return (int)size;
}
static int devfs_fb0_write(vfs_node_t* n, const void* buf, u64 size, u64 offset){
    (void)n; drm_framebuffer_t* fb=&drm_dev.primary_fb;
    if(!fb->vaddr || offset >= fb->size) return 0;
    u64 avail = fb->size - offset; if(size > avail) size = avail;
    memcpy((u8*)fb->vaddr + offset, buf, size); return (int)size;
}
static int devfs_fb0_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir){
    if(!node) return -1;
    if(size) *size = drm_dev.primary_fb.size;
    if(mode) *mode = node->mode;
    if(is_dir) *is_dir = 0;
    return 0;
}
static vfs_fs_ops_t devfs_fb0_ops = { .name="devfs_fb0", .read=devfs_fb0_read, .write=devfs_fb0_write, .stat=devfs_fb0_stat, .ioctl=devfs_fb0_ioctl };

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

    extern void devfs_register_basic_devices(void);
    extern void devfs_register_tty(void);
    devfs_register_basic_devices();
    devfs_register_tty();
    /* Standard Linux symlinks */
    vfs_node_t* fdln = vfs_create_node("fd", VFS_SYMLINK);
    if (fdln) { fdln->mode=0777; fdln->fs=&devfs_ops; strncpy(fdln->symlink,"/proc/self/fd",VFS_MAX_NAME-1); fdln->parent=n; fdln->next=n->children; n->children=fdln; }
    vfs_node_t* sin = vfs_create_node("stdin", VFS_SYMLINK);
    if (sin) { sin->mode=0777; sin->fs=&devfs_ops; strncpy(sin->symlink,"/proc/self/fd/0",VFS_MAX_NAME-1); sin->parent=n; sin->next=n->children; n->children=sin; }
    vfs_node_t* sout = vfs_create_node("stdout", VFS_SYMLINK);
    if (sout) { sout->mode=0777; sout->fs=&devfs_ops; strncpy(sout->symlink,"/proc/self/fd/1",VFS_MAX_NAME-1); sout->parent=n; sout->next=n->children; n->children=sout; }
    vfs_node_t* serr = vfs_create_node("stderr", VFS_SYMLINK);
    if (serr) { serr->mode=0777; serr->fs=&devfs_ops; strncpy(serr->symlink,"/proc/self/fd/2",VFS_MAX_NAME-1); serr->parent=n; serr->next=n->children; n->children=serr; }
    vfs_node_t* ptmx = vfs_create_node("ptmx", VFS_FILE);
    if (ptmx) { ptmx->mode=0666; ptmx->fs=&devfs_ops; ptmx->parent=n; ptmx->next=n->children; n->children=ptmx; }
    /* /dev/pts/N slave nodes (stat/open targets for pty pairs; the actual
     * pty data path lives in syscall.c keyed by pair index). */
    vfs_node_t* ptsdir = vfs_create_node("pts", VFS_DIR);
    if (ptsdir) {
        ptsdir->mode=0755; ptsdir->fs=&devfs_ops; ptsdir->parent=n; ptsdir->next=n->children; n->children=ptsdir;
        for (int pi = 0; pi < 8; pi++) {
            char nm[4]; nm[0] = (char)('0' + pi); nm[1] = 0;
            vfs_node_t* sn = vfs_create_node(nm, VFS_FILE);
            if (sn) { sn->mode=0666; sn->fs=&devfs_ops; sn->parent=ptsdir; sn->next=ptsdir->children; ptsdir->children=sn; }
        }
    }

    vfs_node_t* dri = vfs_create_node("dri", VFS_DIR);
    if (dri) {
        dri->mode=0755; dri->fs=&devfs_ops; dri->parent=n; dri->next=n->children; n->children=dri; devfs_drm_dir=dri;
        vfs_node_t* card = vfs_create_node("card0", VFS_FILE);
        if (card) { card->mode=0666; card->fs=&devfs_drm_ops; card->parent=dri; card->next=dri->children; dri->children=card; devfs_drm_card=card; }
        vfs_node_t* render = vfs_create_node("renderD128", VFS_FILE);
        if (render) { render->mode=0666; render->fs=&devfs_drm_ops; render->parent=dri; render->next=dri->children; dri->children=render; }
    }
    vfs_node_t* fb0 = vfs_create_node("fb0", VFS_FILE);
    if (fb0) { fb0->mode=0666; fb0->fs=&devfs_fb0_ops; fb0->parent=n; fb0->next=n->children; n->children=fb0; devfs_fb0_node=fb0; }

    while (pending_node_list) {
        pending_node_t *pn = pending_node_list;
        pending_node_list = pn->next;
        devfs_register_node(pn->path, pn->type, pn->ops, pn->private);
        kfree(pn);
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

static int devfs_readlink(vfs_node_t* node, char* buf, u32 size) {
    if (!node || node->type != VFS_SYMLINK || !buf || size == 0) return -1;
    process_t *p = sched_current();
    int pid = p ? p->pid : 0;
    const char *t = node->symlink;
    if (strcmp(node->name, "fd") == 0) { t = "/proc/self/fd"; }
    else if (strcmp(node->name, "stdin") == 0) { char tmp[32]; snprintf(tmp,sizeof(tmp),"/proc/%d/fd/0",pid); strncpy(node->symlink,tmp,VFS_MAX_NAME-1); node->symlink[VFS_MAX_NAME-1]=0; t=node->symlink; }
    else if (strcmp(node->name, "stdout") == 0) { char tmp[32]; snprintf(tmp,sizeof(tmp),"/proc/%d/fd/1",pid); strncpy(node->symlink,tmp,VFS_MAX_NAME-1); node->symlink[VFS_MAX_NAME-1]=0; t=node->symlink; }
    else if (strcmp(node->name, "stderr") == 0) { char tmp[32]; snprintf(tmp,sizeof(tmp),"/proc/%d/fd/2",pid); strncpy(node->symlink,tmp,VFS_MAX_NAME-1); node->symlink[VFS_MAX_NAME-1]=0; t=node->symlink; }
    if (!t) return -1;
    u32 n = strlen(t);
    if (n >= size) n = size - 1;
    memcpy(buf, t, n);
    buf[n] = 0;
    return (int)n;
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
    .readlink = devfs_readlink,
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

static vfs_node_t* devfs_mkdir_path(const char* path){
    if(!path || !devfs_root_node) return NULL;
    vfs_node_t* cur = devfs_root_node;
    char part[VFS_MAX_NAME]; int pi=0;
    for(const char* p=path;;p++){
        char c=*p;
        if(c=='/'||c==0){
            if(pi>0){
                part[pi]=0;
                vfs_node_t* ch=cur->children; vfs_node_t* found=NULL;
                while(ch){ if(strcmp(ch->name,part)==0){found=ch;break;} ch=ch->next; }
                if(!found){
                    found=vfs_create_node(part,VFS_DIR);
                    if(!found) return NULL;
                    found->mode=0755; found->fs=&devfs_ops; found->parent=cur;
                    found->next=cur->children; cur->children=found;
                }
                cur=found; pi=0;
            }
            if(c==0) break;
        } else if(pi < VFS_MAX_NAME-1){ part[pi++]=c; }
    }
    return cur;
}

vfs_node_t* devfs_register_node(const char *path, u32 type, vfs_fs_ops_t *ops, void *private) {
    if (!path) return NULL;
    if (!devfs_root_node) {
        pending_node_t *pn = kmalloc(sizeof(pending_node_t));
        if (!pn) return NULL;
        strncpy(pn->path, path, 63); pn->path[63]=0;
        pn->type=type; pn->ops=ops; pn->private=private; pn->next=pending_node_list; pending_node_list=pn;
        return (vfs_node_t*)1;
    }
    const char* name = path; for(const char* p2=path; *p2; p2++) if(*p2=='/') name=p2+1;
    vfs_node_t* parent = devfs_root_node;
    char dir[VFS_MAX_NAME]; int di=0; const char* last_slash=NULL;
    for(const char* p2=path; *p2; p2++) if(*p2=='/') last_slash=p2;
    if(last_slash && last_slash!=path){
        for(const char* p2=path; p2<last_slash && di<VFS_MAX_NAME-1; p2++) dir[di++]=*p2;
        dir[di]=0;
        vfs_node_t* d = devfs_mkdir_path(dir);
        if(d) parent=d;
    }
    vfs_node_t* node = vfs_create_node(name,type); if(!node) return NULL;
    node->mode=0666; node->fs=ops?ops:&devfs_ops; node->private=private; node->parent=parent;
    node->next=parent->children; parent->children=node; return node;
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

/* Match by fs ops, not only registered-node pointer: a re-mounted devfs
 * tree (or renderD128) must type as DRM too, otherwise DRM ioctls on
 * /dev/dri/card0 fall into the file branch and return ENOTTY. */
int devfs_is_drm_node(const vfs_node_t* node){ return node && (node == devfs_drm_card || (node->fs && node->fs->name && strcmp(node->fs->name, "devfs_drm") == 0)); }
int devfs_is_fb0_node(const vfs_node_t* node){ return node && (node == devfs_fb0_node || (node->fs && node->fs->name && strcmp(node->fs->name, "devfs_fb0") == 0)); }
