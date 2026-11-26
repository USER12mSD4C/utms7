#include "../core/vfs.h"
#include "../core/memory.h"
#include "../../include/string.h"

static int dev_null_read(vfs_node_t* n, void* buf, u64 size, u64 off){(void)n;(void)buf;(void)size;(void)off; return 0;}
static int dev_null_write(vfs_node_t* n, const void* buf, u64 size, u64 off){(void)n;(void)buf;(void)off; return (int)size;}
static int dev_zero_read(vfs_node_t* n, void* buf, u64 size, u64 off){(void)n;(void)off; memset(buf,0,size); return (int)size;}
static int dev_zero_write(vfs_node_t* n, const void* buf, u64 size, u64 off){(void)n;(void)buf;(void)off; return (int)size;}
static u32 dev_rng_state = 2463534242u;
static int dev_urandom_read(vfs_node_t* n, void* buf, u64 size, u64 off){
    (void)n;(void)off; u8* b=(u8*)buf;
    for(u64 i=0;i<size;i++){ dev_rng_state ^= dev_rng_state << 13; dev_rng_state ^= dev_rng_state >> 17; dev_rng_state ^= dev_rng_state << 5; b[i]=(u8)dev_rng_state; }
    return (int)size;
}
static int dev_urandom_write(vfs_node_t* n, const void* buf, u64 size, u64 off){(void)n;(void)buf;(void)off; return (int)size;}

static vfs_fs_ops_t null_ops = {.name="null", .read=dev_null_read, .write=dev_null_write};
static vfs_fs_ops_t zero_ops = {.name="zero", .read=dev_zero_read, .write=dev_zero_write};
static vfs_fs_ops_t urandom_ops = {.name="urandom", .read=dev_urandom_read, .write=dev_urandom_write};

void devfs_register_basic_devices(void){
    extern struct vfs_node* devfs_register_node(const char *path, u32 type, struct vfs_fs_ops *ops, void *private);
    devfs_register_node("null", VFS_FILE, &null_ops, NULL);
    devfs_register_node("zero", VFS_FILE, &zero_ops, NULL);
    devfs_register_node("urandom", VFS_FILE, &urandom_ops, NULL);
    devfs_register_node("random", VFS_FILE, &urandom_ops, NULL);
}
