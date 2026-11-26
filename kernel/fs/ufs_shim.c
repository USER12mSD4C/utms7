#include "../core/vfs.h"
#include "../core/memory.h"
#include "../../include/string.h"
#include "../../include/errno.h"
#include "ufs.h"

extern int ufs_w_mount(vfs_node_t** root, const char* dev);
extern int ufs_w_unmount(vfs_node_t* root);
extern int ufs_w_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out);
extern int ufs_w_create(vfs_node_t* dir, const char* name, u32 mode);
extern int ufs_w_mkdir(vfs_node_t* dir, const char* name, u32 mode);
extern int ufs_w_unlink(vfs_node_t* dir, const char* name);
extern int ufs_w_rmdir(vfs_node_t* dir, const char* name);
extern int ufs_w_symlink(vfs_node_t* dir, const char* name, const char* target);
extern int ufs_w_readlink(vfs_node_t* node, char* buf, u32 size);
extern int ufs_w_read(vfs_node_t* node, void* buf, u64 size, u64 offset);
extern int ufs_w_write(vfs_node_t* node, const void* buf, u64 size, u64 offset);
extern int ufs_w_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count);
extern int ufs_w_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir);
extern int ufs_w_rename(vfs_node_t* old_dir, const char* old_name, vfs_node_t* new_dir, const char* new_name);
extern int ufs_w_truncate(vfs_node_t* node, u64 size);
extern int ufs_w_format(const char* dev);
extern int ufs_w_sync(vfs_node_t* root);
extern int ufs_w_fsync(vfs_node_t* node);
extern int ufs_w_link(vfs_node_t* old_dir, const char* old_name, vfs_node_t* new_dir, const char* new_name);
extern int ufs_w_chmod(vfs_node_t* node, u32 mode);
extern int ufs_w_chown(vfs_node_t* node, u32 uid, u32 gid);
extern int ufs_w_utimens(vfs_node_t* node, u32 atime, u32 mtime);
extern int ufs_w_getattr(vfs_node_t* node, u32* uid, u32* gid, u32* nlink, u32* atime, u32* mtime, u32* ctime);
extern int ufs_w_fsck(const char* dev);

static vfs_fs_ops_t ufs_ops = {
    .name = "ufs",
    .mount = ufs_w_mount,
    .unmount = ufs_w_unmount,
    .lookup = ufs_w_lookup,
    .create = ufs_w_create,
    .mkdir = ufs_w_mkdir,
    .unlink = ufs_w_unlink,
    .rmdir = ufs_w_rmdir,
    .symlink = ufs_w_symlink,
    .readlink = ufs_w_readlink,
    .read = ufs_w_read,
    .write = ufs_w_write,
    .readdir = ufs_w_readdir,
    .stat = ufs_w_stat,
    .rename = ufs_w_rename,
    .truncate = ufs_w_truncate,
    .format = ufs_w_format,
    .sync = ufs_w_sync,
    .fsync = ufs_w_fsync,
    .link = ufs_w_link,
    .chmod = ufs_w_chmod,
    .chown = ufs_w_chown,
    .utimens = ufs_w_utimens,
    .getattr = ufs_w_getattr,
    .fsck = ufs_w_fsck,
};

vfs_fs_ops_t* ufs_get_ops(void) { return &ufs_ops; }

int ufs_register(void) { return vfs_register_fs(&ufs_ops); }
int ufs_format(u32 start_lba, u32 blocks, int disk) { (void)start_lba; (void)blocks; (void)disk; return -ENOSYS; }

#include "../../include/fs_auto.h"
FS_REGISTER("ufs", ufs_register);

/* Helpers for Wand - avoid exposing C struct layout to Wand. */
u32 ufs_node_type(vfs_node_t* n) { return n ? n->type : 0; }
u32 ufs_node_mode(vfs_node_t* n) { return n ? n->mode : 0; }
u64 ufs_node_size(vfs_node_t* n) { return n ? n->size : 0; }
void ufs_node_set_mode(vfs_node_t* n, u32 v) { if (n) n->mode = v; }
void ufs_node_set_size(vfs_node_t* n, u64 v) { if (n) n->size = v; }
void* ufs_node_private(vfs_node_t* n) { return n ? n->private : 0; }
void* ufs_node_fs_data(vfs_node_t* n) { return n ? n->fs_data : 0; }
void ufs_node_set_private(vfs_node_t* n, void* v) { if (n) n->private = v; }
void ufs_node_set_fs_data(vfs_node_t* n, void* v) { if (n) n->fs_data = v; }
void ufs_node_set_fs(vfs_node_t* n, vfs_fs_ops_t* fs) { if (n) n->fs = fs; }
void ufs_node_set_parent(vfs_node_t* n, vfs_node_t* p) { if (n) n->parent = p; }
vfs_node_t* ufs_node_parent(vfs_node_t* n) { return n ? n->parent : 0; }
vfs_node_t* ufs_vfs_create_node(const char* name, u32 type) { return vfs_create_node(name, type); }
vfs_node_t* ufs_vfs_resolve_path(const char* path) { return vfs_resolve_path(path); }
int ufs_vfs_read(vfs_node_t* n, void* buf, u64 size, u64 off) { return vfs_read(n, buf, size, off); }
int ufs_vfs_write(vfs_node_t* n, const void* buf, u64 size, u64 off) { return vfs_write(n, buf, size, off); }
u64 ufs_strlen(const char* s) { return s ? strlen(s) : 0; }
void ufs_memset(void* p, int c, u64 n) { memset(p, c, n); }
void ufs_memcpy(void* d, const void* s, u64 n) { memcpy(d, s, n); }
int ufs_strcmp(const char* a, const char* b) { return strcmp(a, b); }
void ufs_strncpy(char* d, const char* s, u64 n) { strncpy(d, s, n); }

void ufs_spin_lock(volatile u32* lock) { while (__sync_lock_test_and_set(lock, 1)) { while (*lock) __asm__ volatile("pause"); } }
void ufs_spin_unlock(volatile u32* lock) { __sync_lock_release(lock); }
void* ufs_kmalloc(u64 size) { return kmalloc(size); }
void ufs_kfree(void* p) { kfree(p); }

void ufs_dirent_fill(vfs_dirent_t* e, const char* name, u32 type, u64 size) {
    if (!e) return;
    memset(e->name, 0, VFS_MAX_NAME);
    strncpy(e->name, name ? name : "", VFS_MAX_NAME - 1);
    e->type = type;
    e->size = size;
}
const char* ufs_empty_name(void) { return ""; }
