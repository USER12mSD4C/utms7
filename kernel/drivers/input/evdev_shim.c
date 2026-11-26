#include "../../../include/config.h"
#ifdef CONFIG_EVDEV
#include "evdev.h"
#include "../../fs/devfs.h"
#include "../../../include/string.h"

#define EVDEV_BUF 256
#define EVDEV_EVENT_SIZE 24
static u8 evdev_buf[EVDEV_BUF * EVDEV_EVENT_SIZE];
static u32 evdev_head = 0;
static u32 evdev_tail = 0;

u64 evdev_buf_ptr(void) { return (u64)evdev_buf; }
u64 evdev_head_ptr(void) { return (u64)&evdev_head; }
u64 evdev_tail_ptr(void) { return (u64)&evdev_tail; }
extern i64 evdev_read_events(u64 out_buf, u64 size);
extern void evdev_push_event(u16 type, u16 code, i32 value);

static int evdev_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    (void)node; (void)offset;
    return (int)evdev_read_events((u64)buf, size);
}
static int evdev_write(vfs_node_t* node, const void* buf, u64 size, u64 offset) { (void)node;(void)buf;(void)size;(void)offset; return -1; }
static vfs_fs_ops_t evdev_ops = { .name = "evdev", .read = evdev_read, .write = evdev_write };

int evdev_init(void) {
    vfs_node_t* n = devfs_register_node("input/event0", VFS_FILE, &evdev_ops, NULL);
    return n ? 0 : -1;
}
#else
int evdev_init(void){return 0;}
void evdev_push_event(unsigned short t,unsigned short c,int v){(void)t;(void)c;(void)v;}
#endif
