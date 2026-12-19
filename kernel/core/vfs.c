#include "vfs.h"
#include "memory.h"
#include "../../include/string.h"
#include "../../include/print.h"
#include "../../include/fs_auto.h"

extern const char* sched_get_chroot(void);
extern u64 multiboot_info_ptr;
extern void multiboot_modules_to_ramfs(void);

static vfs_fs_ops_t* fs_list[16];
static int fs_count = 0;
static vfs_mount_t mounts[VFS_MAX_MOUNTS];
static vfs_node_t* root_node = NULL;
static int vfs_ready = 0;
extern const char* fs_get_current_dir(void);

static char* normalize_path(const char* in, char* buf, u32 buf_size) {
    if (!in || !buf || buf_size < 2) return NULL;
    /* build absolute normalized path, handling . and .. and duplicate slashes */
    char tmp[1024];
    strncpy(tmp, in, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = 0;
    const char* parts[128];
    int np = 0;
    char* p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char* comp = p;
        while (*p && *p != '/') p++;
        if (*p) { *p = 0; p++; }
        if (strcmp(comp, ".") == 0) continue;
        if (strcmp(comp, "..") == 0) { if (np > 0) np--; continue; }
        if (np < 128) parts[np++] = comp;
    }
    u32 pos = 0;
    buf[0] = '/'; buf[1] = 0; pos = 1;
    if (np == 0) { buf[0] = '/'; buf[1] = 0; return buf; }
    pos = 0;
    for (int i = 0; i < np; i++) {
        u32 l = strlen(parts[i]);
        if (pos + 1 + l + 1 > buf_size) return NULL;
        buf[pos++] = '/';
        memcpy(buf + pos, parts[i], l);
        pos += l;
        buf[pos] = 0;
    }
    if (pos == 0) { buf[0] = '/'; buf[1] = 0; }
    return buf;
}

static char* make_absolute_path(const char* path, char* buf, u32 buf_size) {
    if (!path || !buf || buf_size == 0) return NULL;
    char combined[1024];
    if (path[0] == '/') {
        strncpy(combined, path, sizeof(combined) - 1);
        combined[sizeof(combined) - 1] = '\0';
    } else {
        const char* cwd = fs_get_current_dir();
        if (!cwd || cwd[0] == '\0') cwd = "/";
        if (strcmp(cwd, "/") == 0) snprintf(combined, sizeof(combined), "/%s", path);
        else snprintf(combined, sizeof(combined), "%s/%s", cwd, path);
    }
    return normalize_path(combined, buf, buf_size);
}

static vfs_fs_ops_t ramfs_ops;

const char* vfs_absolute_path(const char* path, char* buf, u32 buf_size) {
    return make_absolute_path(path, buf, buf_size);
}

extern void* sched_current(void);
u32 vfs_current_uid(void) {
    /* process_t layout mirror: uid at sched.h offset (see sched.h) */
    extern u32 sched_current_uid(void);
    return sched_current_uid();
}
u32 vfs_current_gid(void) {
    extern u32 sched_current_gid(void);
    return sched_current_gid();
}
int vfs_access_check(vfs_node_t* node, int want) {
    if (!node) return -13;
    if (node->mode == 0) return 0; /* unset permissions: legacy/permissive */
    extern u32 sched_current_euid(void);
    extern u32 sched_current_egid(void);
    u32 euid = sched_current_euid();
    u32 egid = sched_current_egid();
    if (euid == 0) return 0; /* root bypass */
    int shift = (euid == node->uid) ? 6 : (egid == node->gid) ? 3 : 0;
    int have = (node->mode >> shift) & 7;
    return ((have & want) == want) ? 0 : -13;
}

vfs_node_t* vfs_create_node(const char* name, u32 type) {
    vfs_node_t* n = kmalloc(sizeof(vfs_node_t));
    if (!n) return NULL;
    memset(n, 0, sizeof(vfs_node_t));
    strncpy(n->name, name, VFS_MAX_NAME - 1);
    n->type = type;
    n->refcount = 1;
    n->dir_offset = 0;
    n->uid = vfs_current_uid();
    n->gid = vfs_current_gid();
    return n;
}

vfs_node_t* vfs_root(void) { return root_node; }

int vfs_register_fs(vfs_fs_ops_t* ops) {
    if (!ops || !ops->name || fs_count >= 16) return -1;
    for (int i = 0; i < fs_count; i++) {
        if (strcmp(fs_list[i]->name, ops->name) == 0) return 0;
    }
    fs_list[fs_count++] = ops;
    return 0;
}

int vfs_get_fs_count(void) { return fs_count; }
vfs_fs_ops_t* vfs_get_fs_by_index(int i) {
    if (i < 0 || i >= fs_count) return NULL;
    return fs_list[i];
}

static vfs_node_t* ramfs_find_child(vfs_node_t* dir, const char* name) {
    if (!dir || dir->type != VFS_DIR) return NULL;
    vfs_node_t* c = dir->children;
    while (c) {
        if (strcmp(c->name, name) == 0) return c;
        c = c->next;
    }
    return NULL;
}

static void ramfs_add_child(vfs_node_t* dir, vfs_node_t* child) {
    if (!dir || !child) return;
    child->parent = dir;
    child->next = dir->children;
    dir->children = child;
}

static int ramfs_remove_child(vfs_node_t* dir, vfs_node_t* child) {
    if (!dir || !child) return -1;
    vfs_node_t** pp = &dir->children;
    while (*pp) {
        if (*pp == child) {
            *pp = child->next;
            child->next = NULL;
            child->parent = NULL;
            return 0;
        }
        pp = &(*pp)->next;
    }
    return -1;
}

static int ramfs_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || dir->type != VFS_DIR || !name || !out) return -1;
    vfs_node_t* child = ramfs_find_child(dir, name);
    if (!child) return -1;
    child->parent = dir;
    *out = child;
    return 0;
}

extern void inotify_notify(void* node, void* parent, const char* name, u32 mask, int isdir);
#define IN_EV_MODIFY 0x00000002u
#define IN_EV_ATTRIB 0x00000004u
#define IN_EV_CLOSE_WRITE 0x00000008u
#define IN_EV_MOVED_FROM 0x00000040u
#define IN_EV_MOVED_TO 0x00000080u
#define IN_EV_CREATE 0x00000100u
#define IN_EV_DELETE 0x00000200u
#define IN_EV_DELETE_SELF 0x00000400u
#define IN_EV_MOVE_SELF 0x00000800u

extern u64 sched_realtime_ms(void);
static u32 vfs_now_sec(void) { return (u32)(sched_realtime_ms() / 1000); }
/* ramfs mtime lives in the node's unused pad_tail (u32, realtime sec).
 * FS drivers with on-disk inode times (ufs/ext4) override via getattr. */
static void vfs_node_stamp(vfs_node_t* n) { *(u32*)n->pad_tail = vfs_now_sec(); }

static int ramfs_create(vfs_node_t* dir, const char* name, u32 mode) {
    if (vfs_access_check(dir, 2) != 0) return -13;
    if (!dir || dir->type != VFS_DIR || !name) return -1;
    if (ramfs_find_child(dir, name)) return -1;
    vfs_node_t* n = vfs_create_node(name, VFS_FILE);
    if (!n) return -1;
    n->mode = mode;
    n->fs = dir->fs;
    ramfs_add_child(dir, n);
    vfs_node_stamp(n);
    inotify_notify(n, dir, name, IN_EV_CREATE, 0);
    return 0;
}

static int ramfs_mkdir(vfs_node_t* dir, const char* name, u32 mode) {
    if (vfs_access_check(dir, 2) != 0) return -13;
    if (!dir || dir->type != VFS_DIR || !name) return -1;
    if (ramfs_find_child(dir, name)) return -1;
    vfs_node_t* n = vfs_create_node(name, VFS_DIR);
    if (!n) return -1;
    n->mode = mode;
    n->fs = dir->fs;
    ramfs_add_child(dir, n);
    vfs_node_stamp(n);
    inotify_notify(n, dir, name, IN_EV_CREATE, 1);
    return 0;
}

static void ramfs_free_node(vfs_node_t* node);

static int ramfs_unlink(vfs_node_t* dir, const char* name) {
    if (!dir || dir->type != VFS_DIR || !name) return -1;
    if (vfs_access_check(dir, 2) != 0) return -13;
    vfs_node_t* child = ramfs_find_child(dir, name);
    if (!child) return -2; /* ENOENT: programs (tar) treat EPERM as fatal */
    if (child->type == VFS_DIR && child->children != NULL) return -1;
    if (ramfs_remove_child(dir, child) != 0) return -1;
    inotify_notify(child, dir, name, IN_EV_DELETE, 0);
    inotify_notify(child, NULL, NULL, IN_EV_DELETE_SELF, 0);
    ramfs_free_node(child);
    return 0;
}

static int ramfs_link(vfs_node_t* old_dir, const char* old_name, vfs_node_t* new_dir, const char* new_name) {
    if (!old_dir || old_dir->type != VFS_DIR || !old_name || !new_dir || new_dir->type != VFS_DIR || !new_name) return -1;
    vfs_node_t* src = ramfs_find_child(old_dir, old_name);
    if (!src) return -2;
    if (ramfs_find_child(new_dir, new_name)) return -17;
    if (src->type == VFS_DIR) return -1;
    /* Copy-on-link: this tree model has no shared inode. The Xorg/tmp
     * lock-file idiom (write, link, unlink the old name) is covered. */
    vfs_node_t* n = vfs_create_node(new_name, src->type);
    if (!n) return -1;
    n->mode = src->mode;
    n->fs = new_dir->fs;
    if (src->type == VFS_FILE && src->size > 0) {
        u8* nd = kmalloc(src->size);
        if (!nd) { kfree(n); return -1; }
        memcpy(nd, src->data, src->size);
        n->data = nd;
        n->size = src->size;
        n->capacity = src->size;
    } else if (src->type == VFS_SYMLINK) {
        strncpy(n->symlink, src->symlink, VFS_MAX_NAME - 1);
    }
    ramfs_add_child(new_dir, n);
    return 0;
}

static int ramfs_symlink(vfs_node_t* dir, const char* name, const char* target) {
    if (!dir || dir->type != VFS_DIR || !name || !target) return -1;
    if (ramfs_find_child(dir, name)) return -1;
    vfs_node_t* n = vfs_create_node(name, VFS_SYMLINK);
    if (!n) return -1;
    n->mode = 0777;
    n->fs = dir->fs;
    strncpy(n->symlink, target, VFS_MAX_NAME - 1);
    n->symlink[VFS_MAX_NAME - 1] = '\0';
    ramfs_add_child(dir, n);
    return 0;
}

static int ramfs_readlink(vfs_node_t* node, char* buf, u32 size) {
    if (!node || node->type != VFS_SYMLINK || !buf || size == 0) return -1;
    strncpy(buf, node->symlink, size - 1);
    buf[size - 1] = '\0';
    return (int)strlen(buf);
}

static int ramfs_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_FILE || !buf) return -1;
    if (offset >= node->size) return 0;
    u64 to_copy = node->size - offset;
    if (size < to_copy) to_copy = size;
    memcpy(buf, node->data + offset, to_copy);
    return (int)to_copy;
}

static int ramfs_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_FILE || !buf) return -1;
    if (size == 0) return 0;
    u64 end = offset + size;
    if (node->data_external) {
        /* copy-on-write: external module data must not be modified in place */
        u64 new_cap = end > node->size ? end : node->size;
        if (new_cap < 4096) new_cap = 4096;
        u8* nd = kmalloc(new_cap);
        if (!nd) return -1;
        memset(nd, 0, new_cap);
        if (node->data && node->size > 0) memcpy(nd, node->data, node->size);
        node->data = nd;
        node->capacity = new_cap;
        node->data_external = 0;
    }
    if (end > node->capacity) {
        u64 new_cap = node->capacity ? node->capacity : 4096;
        while (new_cap < end) new_cap *= 2;
        u8* nd = kmalloc(new_cap);
        if (!nd) return -1;
        memset(nd, 0, new_cap);
        if (node->data && node->size > 0) memcpy(nd, node->data, node->size);
        if (node->data) kfree(node->data);
        node->data = nd;
        node->capacity = new_cap;
    }
    if (offset > node->size) memset(node->data + node->size, 0, offset - node->size);
    memcpy(node->data + offset, buf, size);
    if (end > node->size) node->size = end;
    vfs_node_stamp(node);
    inotify_notify(node, node->parent, node->name, IN_EV_MODIFY | IN_EV_CLOSE_WRITE, 0);
    return (int)size;
}

static int ramfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    if (!dir || dir->type != VFS_DIR || !entries || !count) return -1;
    u32 max = *count;
    u32 n = 0;
    vfs_node_t* c = dir->children;
    while (c && n < max) {
        strncpy(entries[n].name, c->name, VFS_MAX_NAME - 1);
        entries[n].name[VFS_MAX_NAME - 1] = '\0';
        entries[n].type = c->type;
        entries[n].size = c->size;
        n++;
        c = c->next;
    }
    *count = n;
    return 0;
}

static int ramfs_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir) {
    if (!node) return -1;
    if (size) *size = node->size;
    if (mode) *mode = node->mode;
    if (is_dir) *is_dir = (node->type == VFS_DIR) ? 1 : 0;
    return 0;
}

static int ramfs_chmod(vfs_node_t* node, u32 mode) {
    if (!node) return -1;
    node->mode = (node->mode & 0xFFFFF000) | (mode & 0x0FFF);
    inotify_notify(node, node->parent, node->name, IN_EV_ATTRIB, node->type == VFS_DIR);
    return 0;
}

static int ramfs_rename(vfs_node_t* old_dir, const char* old_name, vfs_node_t* new_dir, const char* new_name) {
    if (!old_dir || !new_dir || !old_name || !new_name) return -1;
    vfs_node_t* child = ramfs_find_child(old_dir, old_name);
    if (!child) return -1;
    vfs_node_t* existing = ramfs_find_child(new_dir, new_name);
    if (existing) {
        if (existing->type == VFS_DIR && existing->children != NULL) return -1;
        ramfs_remove_child(new_dir, existing);
        ramfs_free_node(existing);
    }
    if (ramfs_remove_child(old_dir, child) != 0) return -1;
    inotify_notify(child, old_dir, old_name, IN_EV_MOVED_FROM, child->type == VFS_DIR);
    strncpy(child->name, new_name, VFS_MAX_NAME - 1);
    child->name[VFS_MAX_NAME - 1] = '\0';
    ramfs_add_child(new_dir, child);
    inotify_notify(child, new_dir, new_name, IN_EV_MOVED_TO, child->type == VFS_DIR);
    inotify_notify(child, NULL, NULL, IN_EV_MOVE_SELF, child->type == VFS_DIR);
    return 0;
}

static void ramfs_free_node(vfs_node_t* node) {
    if (!node) return;
    vfs_node_t* c = node->children;
    while (c) {
        vfs_node_t* next = c->next;
        ramfs_free_node(c);
        c = next;
    }
    if (node->data && !node->data_external) kfree(node->data);
    kfree(node);
}

static int ramfs_mount(vfs_node_t** root, const char* dev) {
    (void)dev;
    if (!root) return -1;
    vfs_node_t* n = vfs_create_node("", VFS_DIR);
    if (!n) return -1;
    n->mode = 0755;
    n->fs = &ramfs_ops;
    *root = n;
    return 0;
}

static int ramfs_unmount(vfs_node_t* root) {
    ramfs_free_node(root);
    return 0;
}

static int ramfs_truncate(vfs_node_t* node, u64 size) {
    if (!node || node->type != VFS_FILE) return -1;
    if (size > node->capacity) {
        u64 new_cap = node->capacity ? node->capacity : 4096;
        while (new_cap < size) new_cap *= 2;
        u8* nd = kmalloc(new_cap);
        if (!nd) return -1;
        memset(nd, 0, new_cap);
        if (node->data && node->size > 0) {
            u64 keep = node->size < size ? node->size : size;
            memcpy(nd, node->data, keep);
        }
        node->data = nd;
        node->capacity = new_cap;
        node->data_external = 0;
    } else if (size < node->size && node->data) {
        memset((u8*)node->data + size, 0, node->size - size);
    }
    node->size = size;
    vfs_node_stamp(node);
    inotify_notify(node, node->parent, node->name, IN_EV_MODIFY, 0);
    return 0;
}

static vfs_fs_ops_t ramfs_ops = {
    .name = "ramfs",
    .mount = ramfs_mount,
    .unmount = ramfs_unmount,
    .lookup = ramfs_lookup,
    .create = ramfs_create,
    .mkdir = ramfs_mkdir,
    .unlink = ramfs_unlink,
    .symlink = ramfs_symlink,
    .readlink = ramfs_readlink,
    .read = ramfs_read,
    .write = ramfs_write,
    .truncate = ramfs_truncate,
    .readdir = ramfs_readdir,
    .stat = ramfs_stat,
    .rename = ramfs_rename,
    .link = ramfs_link,
    .chmod = ramfs_chmod,
    .format = NULL
};

/* Filesystem ops for anonymous in-memory file nodes (memfd, temporary files). */
vfs_fs_ops_t* vfs_get_ramfs_ops(void) { return &ramfs_ops; }

static vfs_mount_t* find_mount(const char* path, const char** rel) {
    int best = -1;
    u32 best_len = 0;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mounts[i].used) continue;
        u32 len = strlen(mounts[i].path);
        if (strncmp(path, mounts[i].path, len) == 0) {
            if (path[len] == '\0' || path[len] == '/' || len == 1) {
                if (len > best_len) {
                    best_len = len;
                    best = i;
                }
            }
        }
    }
    if (best < 0) return NULL;
    *rel = path + best_len;
    while (**rel == '/') (*rel)++;
    return &mounts[best];
}

static int lookup_one(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || !name || !out) return -1;
    if (!dir->fs || !dir->fs->lookup) return -1;
    return dir->fs->lookup(dir, name, out);
}

static vfs_node_t* resolve_path_internal(const char* path, int depth) {
    if (!path || depth > 8) return NULL;
    if (path[0] == '\0') return root_node;
    if (path[0] != '/') return NULL;
    const char* rel = NULL;
    vfs_mount_t* mnt = find_mount(path, &rel);
    if (!mnt || !mnt->root) return NULL;

    vfs_node_t* node = mnt->root;
    if (node->type == VFS_SYMLINK) {
        char target[VFS_MAX_NAME];
        if (node->fs && node->fs->readlink) {
            node->fs->readlink(node, target, VFS_MAX_NAME);
            if (target[0] == '/') return resolve_path_internal(target, depth + 1);
        }
    }
    if (!rel || rel[0] == '\0') return node;
    char tmp[1024];
    strncpy(tmp, rel, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    char* p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char* comp = p;
        while (*p && *p != '/') p++;
        char saved = 0;
        if (*p) { saved = *p; *p = '\0'; }
        if (strcmp(comp, ".") == 0) { if (saved) *p = saved; continue; }
        if (strcmp(comp, "..") == 0) {
            if (node->parent) node = node->parent;
            if (saved) *p = saved;
            continue;
        }

        vfs_node_t* next = NULL;
        if (lookup_one(node, comp, &next) != 0 || !next) {
            if (saved) *p = saved;
            return NULL;
        }
        node = next;
        /* Follow symlinks in every component, including the last, like
         * POSIX stat/open/access (lstat-style lookups use the _nofollow
         * variant instead). */
        if (node->type == VFS_SYMLINK) {
            char target[VFS_MAX_NAME];
            if (node->fs && node->fs->readlink) {
                node->fs->readlink(node, target, VFS_MAX_NAME);
                char tail[1024]; tail[0]='\0';
                if (saved) { strncpy(tail, p+1, sizeof(tail)-1); tail[sizeof(tail)-1]='\0'; }
                char merged[1024];
                if (target[0]=='/') {
                    if (tail[0]) snprintf(merged,sizeof(merged),"%s/%s",target,tail);
                    else snprintf(merged,sizeof(merged),"%s",target);
                } else {
                    /* Relative target resolves against the link's
                     * parent directory (was root-relative: broke
                     * ../../ sysfs-style links). */
                    char pbuf[1024]; pbuf[0]='\0';
                    if (node->parent) vfs_node_path(node->parent, pbuf, sizeof(pbuf));
                    const char* pp = (pbuf[0]=='/' && pbuf[1]=='\0') ? "" : pbuf;
                    if (tail[0]) snprintf(merged,sizeof(merged),"%s/%s/%s",pp,target,tail);
                    else snprintf(merged,sizeof(merged),"%s/%s",pp,target);
                }
                return resolve_path_internal(merged[0]=='/'?merged:target, depth+1);
            }
        }
        if (saved) *p = saved;
    }
    return node;
}

static vfs_node_t* resolve_path_internal_nofollow(const char* path, int depth) {
    if (!path || depth > 8) return NULL;
    if (path[0] == '\0') return root_node;
    if (path[0] != '/') return NULL;
    const char* rel = NULL;
    vfs_mount_t* mnt = find_mount(path, &rel);
    if (!mnt || !mnt->root) return NULL;

    vfs_node_t* node = mnt->root;
    if (!rel || rel[0] == '\0') return node;
    char tmp[1024];
    strncpy(tmp, rel, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    char* p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char* comp = p;
        while (*p && *p != '/') p++;
        char saved = 0;
        int last = (*p == '\0');
        if (*p) { saved = *p; *p = '\0'; }
        if (strcmp(comp, ".") == 0) { if (saved) *p = saved; continue; }
        if (strcmp(comp, "..") == 0) {
            if (node->parent) node = node->parent;
            if (saved) *p = saved;
            continue;
        }
        vfs_node_t* next = NULL;
        if (lookup_one(node, comp, &next) != 0 || !next) { if (saved) *p = saved; return NULL; }
        node = next;
        if (!last && node->type == VFS_SYMLINK) {
            char target[VFS_MAX_NAME];
            if (node->fs && node->fs->readlink) {
                node->fs->readlink(node, target, VFS_MAX_NAME);
                char tail[1024]; tail[0]='\0';
                if (saved) { strncpy(tail, p+1, sizeof(tail)-1); tail[sizeof(tail)-1]='\0'; }
                char merged[1024];
                if (target[0]=='/') {
                    if (tail[0]) snprintf(merged,sizeof(merged),"%s/%s",target,tail);
                    else snprintf(merged,sizeof(merged),"%s",target);
                } else {
                    /* Relative target resolves against the link's
                     * parent directory (was root-relative: broke
                     * ../../ sysfs-style links). */
                    char pbuf[1024]; pbuf[0]='\0';
                    if (node->parent) vfs_node_path(node->parent, pbuf, sizeof(pbuf));
                    const char* pp = (pbuf[0]=='/' && pbuf[1]=='\0') ? "" : pbuf;
                    if (tail[0]) snprintf(merged,sizeof(merged),"%s/%s/%s",pp,target,tail);
                    else snprintf(merged,sizeof(merged),"%s/%s",pp,target);
                }
                return resolve_path_internal_nofollow(merged[0]=='/'?merged:target, depth+1);
            }
        }
        if (saved) *p = saved;
    }
    return node;
}

vfs_node_t* vfs_resolve_path(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return NULL;

    const char* chroot = sched_get_chroot();
    char final_path[1024];

    if (chroot && chroot[0] && strcmp(chroot, "/") != 0 && resolved[0] == '/') {
        if (strcmp(resolved, "/") == 0) {
            strncpy(final_path, chroot, sizeof(final_path) - 1);
            final_path[sizeof(final_path) - 1] = '\0';
        } else {
            snprintf(final_path, sizeof(final_path), "%s%s", chroot, resolved);
        }
        return resolve_path_internal(final_path, 0);
    }

    return resolve_path_internal(resolved, 0);
}

vfs_node_t* vfs_resolve_path_nofollow(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return NULL;
    const char* chroot = sched_get_chroot();
    char final_path[1024];
    if (chroot && chroot[0] && strcmp(chroot, "/") != 0 && resolved[0] == '/') {
        if (strcmp(resolved, "/") == 0) { strncpy(final_path, chroot, sizeof(final_path)-1); final_path[sizeof(final_path)-1]='\0'; }
        else snprintf(final_path, sizeof(final_path), "%s%s", chroot, resolved);
        return resolve_path_internal_nofollow(final_path, 0);
    }
    return resolve_path_internal_nofollow(resolved, 0);
}

int vfs_node_path(vfs_node_t* node, char* buf, u32 bufsz) {
    if (!node || !buf || bufsz < 2) return -1;
    if (node == vfs_root()) { buf[0]='/'; buf[1]='\0'; return 0; }
    /* collect components */
    const char* parts[64];
    int n = 0;
    vfs_node_t* cur = node;
    while (cur && n < 64) {
        if (cur->parent == NULL) {
            /* mount root - find mount path */
            for (int i=0;i<VFS_MAX_MOUNTS;i++) {
                if (mounts[i].used && mounts[i].root == cur) {
                    if (strcmp(mounts[i].path, "/") == 0) goto build;
                    parts[n++] = mounts[i].path; /* absolute mount path as single prefix */
                    goto build_prefix;
                }
            }
            goto build;
        }
        if (cur->name[0]) parts[n++] = cur->name;
        cur = cur->parent;
    }
build:
    {
        u32 pos = 0;
        buf[pos++] = '/';
        for (int i=n-1; i>=0; i--) {
            u32 l = strlen(parts[i]);
            if (pos + l + 2 > bufsz) return -1;
            if (pos > 1) buf[pos++] = '/';
            memcpy(buf+pos, parts[i], l); pos += l;
        }
        buf[pos] = '\0';
        return 0;
    }
build_prefix:
    {
        /* parts[n-1] is mount path absolute */
        const char* mnt = parts[n-1];
        u32 pos = 0;
        u32 ml = strlen(mnt);
        if (ml+1 > bufsz) return -1;
        memcpy(buf, mnt, ml); pos = ml;
        for (int i=n-2; i>=0; i--) {
            u32 l = strlen(parts[i]);
            if (pos + 1 + l + 1 > bufsz) return -1;
            if (pos == 0 || buf[pos-1] != '/') buf[pos++] = '/';
            memcpy(buf+pos, parts[i], l); pos += l;
        }
        if (pos == 0) { buf[0]='/'; pos=1; }
        buf[pos] = '\0';
        return 0;
    }
}

int vfs_mount_fs(const char* fstype, const char* dev, const char* mountpoint) {
    if (!fstype || !mountpoint) return -1;

    vfs_fs_ops_t* ops = NULL;
    for (int i = 0; i < fs_count; i++) {
        if (strcmp(fs_list[i]->name, fstype) == 0) {
            ops = fs_list[i];
            break;
        }
    }
    if (!ops || !ops->mount) return -1;

    vfs_node_t* fs_root = NULL;
    if (ops->mount(&fs_root, dev) != 0) return -1;
    if (!fs_root) return -1;
    if (!fs_root->fs) fs_root->fs = ops;

    int old_slot = -1;
    int slot = -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].used && strcmp(mounts[i].path, mountpoint) == 0) {
            old_slot = i;
        }
        if (!mounts[i].used && slot < 0) {
            slot = i;
        }
    }

    int target_slot = (old_slot >= 0) ? old_slot : slot;
    if (target_slot < 0) {
        if (fs_root->fs && fs_root->fs->unmount) fs_root->fs->unmount(fs_root);
        return -1;
    }

    if (old_slot >= 0) {
        vfs_node_t* old_root = mounts[old_slot].root;
        if (mounts[old_slot].fs && mounts[old_slot].fs->unmount) {
            mounts[old_slot].fs->unmount(old_root);
        }
    }

    strncpy(mounts[target_slot].path, mountpoint, VFS_MAX_NAME - 1);
    mounts[target_slot].path[VFS_MAX_NAME - 1] = '\0';
    mounts[target_slot].root = fs_root;
    mounts[target_slot].fs = ops;
    mounts[target_slot].used = 1;

    if (strcmp(mountpoint, "/") == 0) root_node = fs_root;

    return 0;
}

int vfs_unmount(const char* mountpoint) {
    if (!mountpoint) return -1;
    int best = -1;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].used && strcmp(mounts[i].path, mountpoint) == 0) best = i;
    }
    if (best < 0) return -1;
    vfs_node_t* old_root = mounts[best].root;
    if (mounts[best].fs && mounts[best].fs->sync) mounts[best].fs->sync(old_root);
    if (mounts[best].fs && mounts[best].fs->unmount) mounts[best].fs->unmount(old_root);
    mounts[best].used = 0;
    mounts[best].root = NULL;
    mounts[best].fs = NULL;
    mounts[best].path[0] = '\0';
    if (strcmp(mountpoint, "/") == 0) {
        root_node = NULL;
        for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
            if (mounts[i].used && strcmp(mounts[i].path, "/") == 0) {
                root_node = mounts[i].root;
                break;
            }
        }
    }
    return 0;
}

int vfs_sync(void) {
    int rc = 0;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mounts[i].used || !mounts[i].fs || !mounts[i].fs->sync) continue;
        int r = mounts[i].fs->sync(mounts[i].root);
        if (r != 0) rc = r;
    }
    return rc;
}

int vfs_fsync(vfs_node_t* node) {
    if (!node || !node->fs || !node->fs->fsync) return -1;
    return node->fs->fsync(node);
}

int vfs_is_mounted(const char* path) {
    if (!path) return 0;
    for (int i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (mounts[i].used && strcmp(mounts[i].path, path) == 0) return 1;
    }
    return 0;
}

int vfs_format(const char* fstype, const char* dev) {
    if (!fstype || !dev) return -1;
    vfs_fs_ops_t* ops = NULL;
    for (int i = 0; i < fs_count; i++) {
        if (strcmp(fs_list[i]->name, fstype) == 0) { ops = fs_list[i]; break; }
    }
    if (!ops || !ops->format) return -1;
    return ops->format(dev);
}

vfs_node_t* vfs_open(const char* path, int flags, int mode) {
    char abs_path[1024];
    const char* resolved0 = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved0) return NULL;
    char resolved[1024];
    strncpy(resolved, resolved0, sizeof(resolved) - 1);
    resolved[sizeof(resolved) - 1] = '\0';

    /* Follow the final symlink like open(2), up to 8 levels (ELOOP beyond). */
    vfs_node_t* node = NULL;
    for (int depth = 0; depth < 8; depth++) {
        node = vfs_resolve_path(resolved);
        if (!node) break;
        if (node->type != VFS_SYMLINK) {
            {
                int acc = flags & 3;
                int want = (acc != 1 ? 4 : 0) | (acc != 0 ? 2 : 0);
                if (vfs_access_check(node, want) != 0) return NULL;
            }
            if ((flags & 0x200) && node->type == VFS_FILE) {
                if (node->fs && node->fs->truncate) {
                    node->fs->truncate(node, 0);
                } else if (node->fs == &ramfs_ops) {
                    node->size = 0;
                } else if (node->fs && node->fs->write) {
                    /* best-effort fallback */
                    char dir_path[1024], name[VFS_MAX_NAME];
                    strncpy(dir_path, resolved, sizeof(dir_path)-1); dir_path[sizeof(dir_path)-1]=0;
                    char* slash = strrchr(dir_path, '/');
                    if (slash) {
                        if (slash == dir_path) { strcpy(name, slash+1); strcpy(dir_path, "/"); }
                        else { strcpy(name, slash+1); *slash = 0; }
                        vfs_node_t* dir = vfs_resolve_path(dir_path);
                        if (dir && dir->fs && dir->fs->unlink && dir->fs->create) {
                            dir->fs->unlink(dir, name);
                            dir->fs->create(dir, name, mode);
                            vfs_node_t* nn = NULL;
                            if (dir->fs->lookup(dir, name, &nn) == 0 && nn) { nn->refcount++; return nn; }
                        }
                    }
                }
                node->size = 0;
            }
            node->refcount++;
            return node;
        }
        char target[VFS_MAX_NAME];
        target[0] = '\0';
        if (!node->fs || !node->fs->readlink ||
            node->fs->readlink(node, target, VFS_MAX_NAME) <= 0 || !target[0]) return NULL;
        if (target[0] == '/') {
            strncpy(resolved, target, sizeof(resolved) - 1);
            resolved[sizeof(resolved) - 1] = '\0';
        } else {
            char dir[1024];
            strncpy(dir, resolved, sizeof(dir) - 1);
            dir[sizeof(dir) - 1] = '\0';
            char* slash = strrchr(dir, '/');
            if (!slash) strcpy(dir, "/");
            else if (slash == dir) dir[1] = '\0';
            else *slash = '\0';
            if (strcmp(dir, "/") == 0) snprintf(resolved, sizeof(resolved), "/%s", target);
            else snprintf(resolved, sizeof(resolved), "%s/%s", dir, target);
        }
    }
    if (node) return NULL; /* symlink loop */
    if (!(flags & 0x40)) return NULL;
    char dir_path[1024];
    strncpy(dir_path, resolved, sizeof(dir_path) - 1);
    dir_path[sizeof(dir_path) - 1] = '\0';
    char* slash = strrchr(dir_path, '/');
    if (!slash) return NULL;
    char name[VFS_MAX_NAME];
    if (slash == dir_path) {
        strcpy(name, slash + 1);
        strcpy(dir_path, "/");
    } else {
        strcpy(name, slash + 1);
        *slash = '\0';
    }
    vfs_node_t* dir = vfs_resolve_path(dir_path);
    if (!dir || dir->type != VFS_DIR || !dir->fs || !dir->fs->create) return NULL;
    if (dir->fs->create(dir, name, mode) != 0) return NULL;
    vfs_node_t* new_node = NULL;
    if (dir->fs->lookup(dir, name, &new_node) != 0) return NULL;
    new_node->refcount++;
    return new_node;
}

void vfs_retain(vfs_node_t* node) { if (node) node->refcount++; }

int vfs_close(vfs_node_t* node) {
    if (!node) return -1;
    if (node->refcount > 0) node->refcount--;
    return 0;
}

static int vfs_bad_ptr(vfs_node_t* node, const char* what, u64 ra) {
    static int badn;
    if (badn < 8) { badn++; extern void print(const char*); extern void printhex(u64);
        print("[vfs bad "); print(what); print(" node="); printhex((u64)node);
        if (node && (u64)node >= 0x100000ULL && (u64)node < 0x40000000ULL) {
            print(" fs="); printhex((u64)node->fs);
        }
        print(" ra="); printhex(ra); print("]\n"); }
    return 1;
}

int vfs_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    /* Validate pointers BEFORE dereferencing fs->read: nodes/fd entries
     * corrupted by stray writes otherwise #GP the kernel mid-syscall.
     * Range checks must precede the deref in program order (the compiler
     * otherwise hoists the fs->read load above the checks). */
    if (!node) return -1;
    if ((u64)node < 0x100000ULL || (u64)node >= 0x40000000ULL) return vfs_bad_ptr(node, "read-node", (u64)__builtin_return_address(0)) ? -1 : -1;
    if (!node->fs) return -1;
    if ((u64)node->fs < 0x100000ULL || (u64)node->fs >= 0x800000ULL) return vfs_bad_ptr(node, "read-fs", (u64)__builtin_return_address(0)) ? -1 : -1;
    if (!node->fs->read) return -1;
    if ((u64)node->fs->read < 0x100000ULL || (u64)node->fs->read >= 0x800000ULL) return vfs_bad_ptr(node, "read-op", (u64)__builtin_return_address(0)) ? -1 : -1;
    return node->fs->read(node, buf, size, offset);
}

int vfs_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) {
    if (!node) return -1;
    if ((u64)node < 0x100000ULL || (u64)node >= 0x40000000ULL) return vfs_bad_ptr(node, "write-node", (u64)__builtin_return_address(0)) ? -1 : -1;
    if (!node->fs) return -1;
    if ((u64)node->fs < 0x100000ULL || (u64)node->fs >= 0x800000ULL) return vfs_bad_ptr(node, "write-fs", (u64)__builtin_return_address(0)) ? -1 : -1;
    if (!node->fs->write) return -1;
    if ((u64)node->fs->write < 0x100000ULL || (u64)node->fs->write >= 0x800000ULL) return vfs_bad_ptr(node, "write-op", (u64)__builtin_return_address(0)) ? -1 : -1;
    return node->fs->write(node, buf, size, offset);
}

int vfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    if (!dir || !dir->fs || !dir->fs->readdir) return -1;
    return dir->fs->readdir(dir, entries, count);
}

int vfs_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir) {
    if (!node) return -1;
    if (node->fs && node->fs->stat) return node->fs->stat(node, size, mode, is_dir);
    if (size) *size = node->size;
    if (mode) *mode = node->mode;
    if (is_dir) *is_dir = (node->type == VFS_DIR) ? 1 : 0;
    return 0;
}

static int split_path(const char* path, char* dir_buf, u32 dir_size, char* name_buf, u32 name_size) {
    if (!path || !dir_buf || !name_buf || dir_size == 0 || name_size == 0) return -1;
    strncpy(dir_buf, path, dir_size - 1);
    dir_buf[dir_size - 1] = '\0';
    char* slash = strrchr(dir_buf, '/');
    if (!slash) return -1;
    const char* comp = slash + 1;
    u64 comp_len = strlen(comp);
    if (comp_len >= name_size) return -1;
    strcpy(name_buf, comp);
    if (slash == dir_buf) {
        dir_buf[0] = '/';
        dir_buf[1] = '\0';
    } else {
        *slash = '\0';
    }
    return 0;
}

int vfs_mkdir(const char* path, u32 mode) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    char dir_path[1024];
    char name[VFS_MAX_NAME];
    if (split_path(resolved, dir_path, sizeof(dir_path), name, sizeof(name)) != 0) return -1;
    vfs_node_t* existing = vfs_resolve_path(resolved);
    if (existing) {
        if (existing->type == VFS_DIR) return -17; /* EEXIST */
        return -17;
    }
    vfs_node_t* dir = vfs_resolve_path(dir_path);
    if (!dir) return -2; /* ENOENT */
    if (dir->type != VFS_DIR) return -20; /* ENOTDIR */
    if (!dir->fs || !dir->fs->mkdir) return -30; /* EROFS/unsupported */
    return dir->fs->mkdir(dir, name, mode);
}

int vfs_unlink(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    char dir_path[1024];
    char name[VFS_MAX_NAME];
    if (split_path(resolved, dir_path, sizeof(dir_path), name, sizeof(name)) != 0) return -1;
    vfs_node_t* dir = vfs_resolve_path(dir_path);
    if (!dir || dir->type != VFS_DIR) return -2;
    if (!dir->fs || !dir->fs->unlink) return -1;
    return dir->fs->unlink(dir, name);
}

int vfs_rmdir(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    char dir_path[1024];
    char name[VFS_MAX_NAME];
    if (split_path(resolved, dir_path, sizeof(dir_path), name, sizeof(name)) != 0) return -1;
    vfs_node_t* dir = vfs_resolve_path(dir_path);
    if (!dir || dir->type != VFS_DIR || !dir->fs) return -1;
    if (dir->fs->rmdir) return dir->fs->rmdir(dir, name);
    if (!dir->fs->unlink) return -1;
    return dir->fs->unlink(dir, name);
}

int vfs_rename(const char* old, const char* new) {
    char old_abs[1024], new_abs[1024];
    const char* old_resolved = make_absolute_path(old, old_abs, sizeof(old_abs));
    const char* new_resolved = make_absolute_path(new, new_abs, sizeof(new_abs));
    if (!old_resolved || !new_resolved) return -1;
    char old_dir_path[1024], old_name[VFS_MAX_NAME];
    char new_dir_path[1024], new_name[VFS_MAX_NAME];
    if (split_path(old_resolved, old_dir_path, sizeof(old_dir_path), old_name, sizeof(old_name)) != 0) return -1;
    if (split_path(new_resolved, new_dir_path, sizeof(new_dir_path), new_name, sizeof(new_name)) != 0) return -1;
    vfs_node_t* old_dir = vfs_resolve_path(old_dir_path);
    vfs_node_t* new_dir = vfs_resolve_path(new_dir_path);
    if (!old_dir || !new_dir) return -1;
    if (old_dir->type != VFS_DIR || new_dir->type != VFS_DIR) return -1;
    if (!old_dir->fs || !old_dir->fs->rename) return -1;
    return old_dir->fs->rename(old_dir, old_name, new_dir, new_name);
}

int vfs_symlink(const char* target, const char* linkpath) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(linkpath, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    char dir_path[1024];
    char name[VFS_MAX_NAME];
    if (split_path(resolved, dir_path, sizeof(dir_path), name, sizeof(name)) != 0) return -1;
    vfs_node_t* dir = vfs_resolve_path(dir_path);
    if (!dir || dir->type != VFS_DIR || !dir->fs || !dir->fs->symlink) return -1;
    return dir->fs->symlink(dir, name, target);
}

int vfs_readlink(const char* path, char* buf, u32 size) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_resolve_path_nofollow(resolved);
    if (!node) return -2; /* ENOENT: path does not exist */
    if (node->type != VFS_SYMLINK || !node->fs || !node->fs->readlink) return -22; /* EINVAL: not a symlink (glibc realpath relies on this) */
    return node->fs->readlink(node, buf, size);
}

int vfs_link(const char* oldpath, const char* newpath) {
    char old_abs[1024], new_abs[1024];
    const char* oldr = make_absolute_path(oldpath, old_abs, sizeof(old_abs));
    const char* newr = make_absolute_path(newpath, new_abs, sizeof(new_abs));
    if (!oldr || !newr) return -1;
    char old_dir_path[1024], old_name[VFS_MAX_NAME];
    char new_dir_path[1024], new_name[VFS_MAX_NAME];
    if (split_path(oldr, old_dir_path, sizeof(old_dir_path), old_name, sizeof(old_name)) != 0) return -1;
    if (split_path(newr, new_dir_path, sizeof(new_dir_path), new_name, sizeof(new_name)) != 0) return -1;
    vfs_node_t* old_dir = vfs_resolve_path(old_dir_path);
    vfs_node_t* new_dir = vfs_resolve_path(new_dir_path);
    if (!old_dir || !new_dir || old_dir->type != VFS_DIR || new_dir->type != VFS_DIR) return -1;
    if (!old_dir->fs || !old_dir->fs->link) return -38;
    if (old_dir->fs != new_dir->fs) return -18; /* EXDEV */
    return old_dir->fs->link(old_dir, old_name, new_dir, new_name);
}

int vfs_chmod(const char* path, u32 mode) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_resolve_path(resolved);
    if (!node) return -2;
    {
        extern u32 sched_current_euid(void);
        u32 eu = sched_current_euid();
        if (eu != 0 && eu != node->uid) return -1; /* EPERM (generic -1) */
    }
    if (node->fs && node->fs->chmod) return node->fs->chmod(node, mode);
    node->mode = (node->mode & 0xFFFFF000) | (mode & 0x0FFF);
    return 0;
}

int vfs_chown(const char* path, u32 uid, u32 gid) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_resolve_path(resolved);
    if (!node) return -2;
    {
        extern u32 sched_current_euid(void);
        if (sched_current_euid() != 0) return -1; /* chown: root only */
    }
    if (node->fs && node->fs->chown) return node->fs->chown(node, uid, gid);
    if ((int)uid >= 0) node->uid = uid;
    if ((int)gid >= 0) node->gid = gid;
    return 0;
}

int vfs_utimens(const char* path, u32 atime, u32 mtime) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_resolve_path(resolved);
    if (!node) return -2;
    if (node->fs && node->fs->utimens) return node->fs->utimens(node, atime, mtime);
    if (mtime != 0xFFFFFFFF) *(u32*)node->pad_tail = mtime;
    (void)atime;
    return 0;
}

int vfs_getattr(vfs_node_t* node, u32* uid, u32* gid, u32* nlink, u32* atime, u32* mtime, u32* ctime) {
    if (!node) return -1;
    if (uid) *uid = 0;
    if (gid) *gid = 0;
    if (nlink) *nlink = 1;
    if (atime) *atime = 0;
    if (mtime) *mtime = *(u32*)node->pad_tail;
    if (ctime) *ctime = 0;
    if (node->fs && node->fs->getattr) return node->fs->getattr(node, uid, gid, nlink, atime, mtime, ctime);
    if (nlink) *nlink = (node->type == VFS_DIR) ? 2 : 1;
    return 0;
}

int vfs_fsck(const char* fstype, const char* dev) {
    if (!fstype || !dev) return -1;
    vfs_fs_ops_t* ops = NULL;
    for (int i = 0; i < fs_count; i++) {
        if (strcmp(fs_list[i]->name, fstype) == 0) { ops = fs_list[i]; break; }
    }
    if (!ops || !ops->fsck) return -38;
    return ops->fsck(dev);
}

extern fs_init_entry_t __start_fs_init;
extern fs_init_entry_t __stop_fs_init;

static void vfs_auto_register(void) {
    fs_init_entry_t* p = &__start_fs_init;
    while (p < &__stop_fs_init) {
        if (p->init) {
            print("  [VFS] auto-registering: ");
            print(p->name);
            print("\n");
            p->init();
        }
        p++;
    }
}

int vfs_init(void) {
    memset(mounts, 0, sizeof(mounts));
    fs_count = 0;
    root_node = NULL;
    vfs_ready = 0;

    if (vfs_register_fs(&ramfs_ops) != 0) return -1;

    vfs_auto_register();

    if (vfs_mount_fs("ramfs", NULL, "/") != 0) return -1;
    vfs_ready = 1;
    if (!root_node) return -1;

    vfs_mkdir("/tmp", 0777);
    vfs_mkdir("/dev", 0755);
    extern int devfs_register(void);
    if (devfs_register() == 0) {
        vfs_mount_fs("devfs", NULL, "/dev");
    }
    vfs_mount_fs("procfs", NULL, "/proc");
    multiboot_modules_to_ramfs();
    /* Minimal sysfs CPU topology: tools (fasterfetch) count
     * /sys/devices/system/cpu/cpuN entries for the core count. */
    {
        extern u32 proc_logical_cpus(void);
        vfs_mkdir("/sys", 0755);
        vfs_mkdir("/sys/devices", 0755);
        vfs_mkdir("/sys/devices/system", 0755);
        vfs_mkdir("/sys/devices/system/cpu", 0755);
        u32 ncpu = proc_logical_cpus();
        if (ncpu > 64) ncpu = 64;
        for (u32 ci = 0; ci < ncpu; ci++) {
            char cpath[48];
            snprintf(cpath, sizeof(cpath), "/sys/devices/system/cpu/cpu%u", ci);
            vfs_mkdir(cpath, 0755);
        }
    }
    /* Minimal DRM sysfs for libdrm/Mesa enumeration: drmGetDevices2
     * needs /sys/class/drm/<node>/device/{vendor,device,...} (PCI
     * bustype) and drmGetNodeTypeFromFd stats
     * /sys/dev/char/226:<minor>/device/drm. IDs are the QEMU std-VGA
     * Bochs ids (1234:1111) matching the validation environment;
     * source from the detected PCI GPU once HW Mesa staging exists. */
    {
        vfs_mkdir("/sys/class", 0755);
        vfs_mkdir("/sys/class/drm", 0755);
        vfs_mkdir("/sys/devices", 0755);
        vfs_mkdir("/sys/devices/pci0000:00", 0755);
        vfs_mkdir("/sys/devices/pci0000:00/0000:00:02.0", 0755);
        vfs_mkdir("/sys/devices/pci0000:00/0000:00:02.0/drm", 0755);
        vfs_mkdir("/sys/devices/pci0000:00/0000:00:02.0/drm/card0", 0755);
        vfs_mkdir("/sys/devices/pci0000:00/0000:00:02.0/drm/renderD128", 0755);
        vfs_mkdir("/sys/bus", 0755);
        vfs_mkdir("/sys/bus/pci", 0755);
        vfs_mkdir("/sys/bus/pci/devices", 0755);
        /* libdrm also probes /sys/bus/pci/devices/<addr>/drm/<node>
         * (busid-derived path); host sysfs has this as a symlink. */
        vfs_symlink("../../../devices/pci0000:00/0000:00:02.0", "/sys/bus/pci/devices/0000:00:02.0");
        vfs_mkdir("/sys/dev", 0755);
        vfs_mkdir("/sys/dev/char", 0755);
        /* libdrm: readlink /sys/dev/char/226:N -> <pci>/drm/<node>
         * (device dir), stat .../device/drm (node type), readlink
         * .../device/subsystem must contain "pci" (bustype; lives
         * in the PCI dir as <pci>/subsystem). */
        vfs_symlink("../../devices/pci0000:00/0000:00:02.0/drm/card0", "/sys/dev/char/226:0");
        vfs_symlink("../../devices/pci0000:00/0000:00:02.0/drm/renderD128", "/sys/dev/char/226:128");
        vfs_symlink("../../../bus/pci", "/sys/devices/pci0000:00/0000:00:02.0/subsystem");
        vfs_symlink("../../../0000:00:02.0", "/sys/devices/pci0000:00/0000:00:02.0/drm/card0/device");
        vfs_symlink("../../../0000:00:02.0", "/sys/devices/pci0000:00/0000:00:02.0/drm/renderD128/device");
        /* libdrm resolves /sys/class/drm/<node> and parses the PCI
         * address from the basename of <node>/device's readlink
         * target. Class entries are symlinks into the PCI dir tree
         * (host sysfs shape); char dirs stay real (node-type stat). */
        vfs_symlink("../../devices/pci0000:00/0000:00:02.0/drm/card0", "/sys/class/drm/card0");
        vfs_symlink("../../devices/pci0000:00/0000:00:02.0/drm/renderD128", "/sys/class/drm/renderD128");
        {
            vfs_node_t* dir = vfs_resolve_path("/sys/devices/pci0000:00/0000:00:02.0");
            if (dir) {
                const char* contents[5] = { "0x1234\n", "0x1111\n", "0x1234\n", "0x1111\n",
                    "DRIVER=utms7drm\nPCI_CLASS=30000\nPCI_ID=1234:1111\nPCI_SUBSYS_ID=1234:1111\nPCI_SLOT_NAME=0000:00:02.0\nMODALIAS=pci:v00001234d00001111sv00001234sd00001111bc03sc00i00\n" };
                const char* names[5] = { "vendor", "device", "subsystem_vendor", "subsystem_device", "uevent" };
                for (int fi = 0; fi < 5; fi++) {
                    vfs_node_t* fn = vfs_create_node(names[fi], VFS_FILE);
                    if (!fn) continue;
                    fn->mode = 0444;
                    fn->fs = dir->fs;
                    ramfs_add_child(dir, fn);
                    if (contents[fi][0]) ramfs_write(fn, contents[fi], strlen(contents[fi]), 0);
                }
            }
        }
    }
    return 0;
}

int vfs_read_entire(const char* path, u8** data, u32* size) {
    if (!path || !data || !size) return -1;
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_open(resolved, 0, 0);
    if (!node) return -1;
    if (node->size > 0xFFFFFFFFULL) { vfs_close(node); return -1; }
    u32 sz = (u32)node->size;
    u8* buf = kmalloc(sz + 1);
    if (!buf) { vfs_close(node); return -1; }
    if (sz > 0) {
        if (vfs_read(node, buf, sz, 0) != (int)sz) { kfree(buf); vfs_close(node); return -1; }
    }
    buf[sz] = 0;
    vfs_close(node);
    *data = buf;
    *size = sz;
    return 0;
}

int vfs_write_entire(const char* path, const u8* data, u32 size) {
    if (!path || (!data && size != 0)) return -1;
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return -1;
    vfs_node_t* node = vfs_open(resolved, 0x40 | 0x200, 0644);
    if (!node) return -1;
    int res = 0;
    if (size > 0) res = vfs_write(node, data, size, 0);
    vfs_close(node);
    return (res == (int)size) ? 0 : -1;
}

int vfs_exists(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return 0;
    return vfs_resolve_path(resolved) != NULL;
}

int vfs_isdir(const char* path) {
    char abs_path[1024];
    const char* resolved = make_absolute_path(path, abs_path, sizeof(abs_path));
    if (!resolved) return 0;
    vfs_node_t* node = vfs_resolve_path(resolved);
    if (!node) return 0;
    return node->type == VFS_DIR;
}

int vfs_block_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_BLOCK_DEVICE || !node->fs || !node->fs->read) return -1;
    return node->fs->read(node, buf, size, offset);
}

int vfs_block_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_BLOCK_DEVICE || !node->fs || !node->fs->write) return -1;
    return node->fs->write(node, buf, size, offset);
}

int vfs_ioctl(vfs_node_t* node, unsigned long req, unsigned long arg) {
    if (!node || !node->fs || !node->fs->ioctl) return -1;
    return node->fs->ioctl(node, req, arg);
}

int vfs_list_mounts(char *buf, int max) {
    if (!buf || max <= 0) return 0;
    int len = 0;
    for (int i = 0; i < VFS_MAX_MOUNTS && len < max - 1; i++) {
        if (!mounts[i].used) continue;
        const char *path = mounts[i].path[0] ? mounts[i].path : "/";
        const char *type = (mounts[i].fs && mounts[i].fs->name) ? mounts[i].fs->name : "unknown";
        char line[192];
        int n = snprintf(line, sizeof(line), "%s %s %s rw 0 0\n", type, path, type);
        if (n <= 0) continue;
        if (n > max - 1 - len) n = max - 1 - len;
        memcpy(buf + len, line, n);
        len += n;
    }
    if (len < max) buf[len] = '\0';
    return len;
}

int vfs_get_fs_names(char *buf, int max) {
    if (!buf || max <= 0) return 0;
    int len = 0;
    for (int i = 0; i < fs_count && len < max - 1; i++) {
        if (!fs_list[i] || !fs_list[i]->name) continue;
        char line[64];
        int nodev = (strcmp(fs_list[i]->name, "procfs") == 0 || strcmp(fs_list[i]->name, "devfs") == 0 || strcmp(fs_list[i]->name, "ramfs") == 0);
        int n = snprintf(line, sizeof(line), "%s\t%s\n", nodev ? "nodev" : "", fs_list[i]->name);
        if (n <= 0) continue;
        if (n > max - 1 - len) n = max - 1 - len;
        memcpy(buf + len, line, n);
        len += n;
    }
    if (len < max) buf[len] = '\0';
    return len;
}
