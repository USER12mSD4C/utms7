// kernel/syscall.c
#include "syscall.h"
extern u64 gem_lookup(u32 handle, u64* paddr, u64* vaddr, u32* pitch, u64* size);
#include "sched.h"
#include "../arch/x86_64/idt.h"
#include "../fs/devfs.h"
#include "../drivers/gpu/drm.h"
#include "../drivers/input/keyboard.h"
#include "../drivers/storage/disk.h"
#include "../../include/udisk.h"
#include "../../include/version.h"
#include "memory.h"
#include "../arch/x86_64/paging.h"
#include "elf.h"
#include "../../include/string.h"
#include "unix.h"
#include "kchan.h"
#include "../../include/termios.h"
#include "../drivers/pci/pci.h"
#include "../../include/io.h"

#ifndef O_NONBLOCK
#define O_CLOEXEC 0x80000
#define O_NONBLOCK 0x800
#endif
#ifndef EAGAIN
#define EAGAIN 11
#endif

#define MSR_STAR       0xC0000081
#define MSR_LSTAR      0xC0000082
#define MSR_SFMASK     0xC0000084

#ifndef O_RDONLY
#define O_RDONLY   0x000
#define O_WRONLY   0x001
#define O_RDWR     0x002
#define O_CREAT    0x040
#define O_TRUNC    0x200
#define O_APPEND   0x400
#endif

#ifndef F_GETFL
#define F_GETFL 3
#define F_SETFL 4
#endif

extern void syscall_entry(void);

static inline void wrmsr(u32 msr, u64 val) {
    u32 low = val & 0xFFFFFFFF;
    u32 high = val >> 32;
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(low), "d"(high));
}

static struct termios global_termios = {
    .c_iflag = 0,
    .c_oflag = 0,
    .c_cflag = 0,
    .c_lflag = ICANON | ECHO | ISIG,
};

struct linux_stat {
    u64 st_dev;
    u64 st_ino;
    u64 st_nlink;
    u32 st_mode;
    u32 st_uid;
    u32 st_gid;
    u32 __pad0;
    u64 st_rdev;
    u64 st_size;
    long st_blksize;
    long st_blocks;
    u64 st_atime;
    u64 st_atime_nsec;
    u64 st_mtime;
    u64 st_mtime_nsec;
    u64 st_ctime;
    u64 st_ctime_nsec;
    long __unused[3];
} __attribute__((packed));

struct linux_dirent64 {
    u64 d_ino;
    long d_off;
    u16 d_reclen;
    u8  d_type;
    char d_name[];
} __attribute__((packed));

/* Linux ET_EXEC binaries load at 0x400000, while UTMS apps use 0x40000000.
 * 64 KiB matches Linux mmap_min_addr; keep the upper bound at the user stack
 * region.  Kernel text starts at 0x100000 but lives in a different page table
 * once a process is scheduled, so the low bound is safe here. */
#define USER_ADDR_MIN 0x10000ULL
#define USER_ADDR_MAX 0x0000004000000000ULL

static int is_user_pointer(void* ptr) {
    u64 addr = (u64)ptr;
    if (addr < USER_ADDR_MIN) return 0;
    if (addr >= USER_ADDR_MAX) return 0;
    return 1;
}

static char fs_current_dir[256] = "/";

void fs_set_current_dir(const char* path) {
    if (path && path[0]) {
        strncpy(fs_current_dir, path, 255);
        fs_current_dir[255] = '\0';
    }
}

const char* fs_get_current_dir(void) {
    return fs_current_dir;
}

/* Demand-load zram-evicted user pages in [va, va+size) so a kernel-mode
 * copy never faults on a swapped-out page (that fault recursed through
 * the KUSER print path and flooded the console with 'K's). */
static void user_range_demand(u64* pml4, u64 va, u64 size) {
    if (!pml4 || !size) return;
    u64 first = va & ~0xFFFULL;
    u64 last = (va + size - 1) & ~0xFFFULL;
    for (u64 pg = first;; pg += 4096) {
        if (paging_virt_to_phys_for(pml4, pg) == 0) paging_zram_fault(pml4, pg);
        if (pg >= last) break;
    }
}

int copy_from_user(void* dest, const void* src, u64 size) {
    process_t *p = sched_current();
    if (!p) return -1;

    u64 src_addr = (u64)src;
    u64 end_addr = src_addr + size;

    if (src_addr < USER_ADDR_MIN) return -1;
    if (end_addr < src_addr) return -1;
    if (src_addr >= USER_ADDR_MAX) return -1;
    if (end_addr > USER_ADDR_MAX) return -1;

    user_range_demand((u64*)p->cr3, src_addr, size);
    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
    }

    memcpy(dest, src, size);

    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }

    return 0;
}

static int copy_string_from_user(char* dest, const char* src, u64 max_size) {
    process_t *p = sched_current();
    if (!p) return -1;

    u64 src_addr = (u64)src;
    if (src_addr < USER_ADDR_MIN) return -1;
    if (src_addr >= 0x0000004000000000ULL) return -1;

    user_range_demand((u64*)p->cr3, src_addr, max_size);
    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
    }

    u64 i = 0;
    while (i < max_size - 1) {
        u64 check_addr = src_addr + i;
        if (check_addr >= 0x0000004000000000ULL) {
            if (old_cr3 != p->cr3) {
                __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
            }
            return -1;
        }
        dest[i] = src[i];
        if (dest[i] == '\0') {
            if (old_cr3 != p->cr3) {
                __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
            }
            return 0;
        }
        i++;
    }
    dest[i] = '\0';

    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }
    return 0;
}

int copy_to_user(void* dest, const void* src, u64 size) {
    process_t *p = sched_current();
    if (!p) return -1;

    u64 dest_addr = (u64)dest;
    u64 end_addr = dest_addr + size;

    if (dest_addr < USER_ADDR_MIN) return -1;
    if (end_addr < dest_addr) return -1;
    if (dest_addr >= USER_ADDR_MAX) return -1;
    if (end_addr > USER_ADDR_MAX) return -1;

    user_range_demand((u64*)p->cr3, dest_addr, size);
    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
    }

    memcpy(dest, src, size);

    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }

    return 0;
}

static long sys_partition_format(trap_frame_t* frame, long dev, long fstype, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    char dev_buf[32], fs_buf[16];
    if (!is_user_pointer((void*)dev) || !is_user_pointer((void*)fstype)) return -1;
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    if (copy_string_from_user(fs_buf, (const char*)fstype, 15) != 0) return -1;
    return udisk_format_partition(dev_buf, fs_buf);
}

static long sys_disk_table(trap_frame_t* frame, long dev, long kind, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    char dev_buf[32];
    if (!is_user_pointer((void*)dev)) return -1;
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    int disk, part;
    if (parse_devname(dev_buf, &disk, &part) != 0 || part != 0) return -1;
    if (kind == 1) return udisk_create_gpt(disk);
    return udisk_create_mbr(disk);
}

static long sys_partition_create(trap_frame_t* frame, long dev, long size_mb, long type, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    char dev_buf[32];
    if (!is_user_pointer((void*)dev)) return -1;
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    return udisk_create_partition(dev_buf, (u64)size_mb, (partition_type_t)type);
}

static long sys_partition_delete(trap_frame_t* frame, long dev, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    char dev_buf[32];
    if (!is_user_pointer((void*)dev)) return -1;
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    return udisk_delete_partition(dev_buf);
}

static long sys_exit(trap_frame_t* frame, long code, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p=sched_current();
    sched_exit((int)code);
    return 0;
}

#define PIPE_BUF_SZ 4096
typedef struct { u8 buf[PIPE_BUF_SZ]; u32 r,w; int readers,writers; u64 wseq; } kpipe_t;
#define MAX_PIPES 32
static kpipe_t kpipes[MAX_PIPES];
static int kpipe_alloc(void){ for(int i=0;i<MAX_PIPES;i++) if(kpipes[i].readers==0&&kpipes[i].writers==0&&kpipes[i].r==0&&kpipes[i].w==0){ memset(&kpipes[i],0,sizeof(kpipes[i])); kpipes[i].readers=1; kpipes[i].writers=1; return i; } return -1; }
static long sys_pipe2(trap_frame_t* frame, long pipefd, long flags, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p=sched_current(); if(!p) return -1;
    int pi=kpipe_alloc(); if(pi<0) return -24;
    int rfd=-1,wfd=-1;
    for(int i=0;i<MAX_FDS;i++){ if(!p->fds[i].used){ if(rfd<0) rfd=i; else if(wfd<0){wfd=i; break;} } }
    if(rfd<0||wfd<0) return -24;
    int f = (int)flags;
    p->fds[rfd].used=1; p->fds[rfd].type=6; p->fds[rfd].data.vnode=(vfs_node_t*)(unsigned long)(pi+1); p->fds[rfd].pos=0; p->fds[rfd].flags=(f & ~3) | 0; /* O_RDONLY */
    p->fds[wfd].used=1; p->fds[wfd].type=7; p->fds[wfd].data.vnode=(vfs_node_t*)(unsigned long)(pi+1); p->fds[wfd].pos=0; p->fds[wfd].flags=(f & ~3) | 1; /* O_WRONLY */
    int fds[2]={rfd,wfd};
    if(copy_to_user((void*)pipefd,fds,sizeof(fds))!=0){ p->fds[rfd].used=0; p->fds[wfd].used=0; kpipes[pi].readers=0; kpipes[pi].writers=0; return -14; }
    return 0;
}
static long sys_pipe(trap_frame_t* frame, long pipefd, long a2, long a3, long a4, long a5, long a6) {
    return sys_pipe2(frame, pipefd, 0, a3, a4, a5, a6);
}


/* eventfd: the counter lives in a kernel object so it is shared across
 * fork() like a real eventfd, not copied with the fd table. */
#define MAX_EVENTFDS 64
typedef struct { int used; int refs; u64 count; } eventfd_obj_t;
static eventfd_obj_t eventfds[MAX_EVENTFDS];

/* Called from fork(): a copied fd keeps the same eventfd object alive. */
void eventfd_fork_ref(vfs_node_t* obj) {
    int ei = (int)(unsigned long)obj - 1;
    if (ei >= 0 && ei < MAX_EVENTFDS && eventfds[ei].used) eventfds[ei].refs++;
}
void eventfd_close_ref(vfs_node_t* obj) {
    int ei = (int)(unsigned long)obj - 1;
    if (ei >= 0 && ei < MAX_EVENTFDS && eventfds[ei].used) {
        if (--eventfds[ei].refs <= 0) memset(&eventfds[ei], 0, sizeof(eventfds[ei]));
    }
}

static eventfd_obj_t* eventfd_get(process_t* p, int fd) {
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != 9) return NULL;
    int ei = (int)(unsigned long)p->fds[fd].data.vnode - 1;
    if (ei < 0 || ei >= MAX_EVENTFDS || !eventfds[ei].used) return NULL;
    return &eventfds[ei];
}

/* timerfd: refcounted shared kernel object like eventfd. Expiry is tracked
 * in the sched_uptime_ms() timescale; expirations accrue lazily on
 * read/poll/epoll/gettime (timerfd_update), which is exact for periodic
 * timers and avoids a timer wheel. next_ms==0 means disarmed. */
#define MAX_TIMERFDS 64
typedef struct { int used; int refs; u64 next_ms; u64 interval_ms; u64 expirations; } timerfd_obj_t;
static timerfd_obj_t timerfds[MAX_TIMERFDS];

void timerfd_fork_ref(vfs_node_t* obj) {
    int i = (int)(unsigned long)obj - 1;
    if (i >= 0 && i < MAX_TIMERFDS && timerfds[i].used) timerfds[i].refs++;
}
void timerfd_close_ref(vfs_node_t* obj) {
    int i = (int)(unsigned long)obj - 1;
    if (i >= 0 && i < MAX_TIMERFDS && timerfds[i].used) {
        if (--timerfds[i].refs <= 0) memset(&timerfds[i], 0, sizeof(timerfds[i]));
    }
}
static timerfd_obj_t* timerfd_get(process_t* p, int fd) {
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != 10) return NULL;
    int i = (int)(unsigned long)p->fds[fd].data.vnode - 1;
    if (i < 0 || i >= MAX_TIMERFDS || !timerfds[i].used) return NULL;
    return &timerfds[i];
}
/* inotify: refcounted shared object like eventfd. Watches key on
 * vfs_node identity; vfs.c ramfs ops call inotify_notify(). */
#define MAX_INOTIFY 16
#define INOTIFY_MAX_WATCH 64
#define INOTIFY_RING 32
#define IN_MODIFY_MASK 0x00000002u
#define IN_ATTRIB_MASK 0x00000004u
#define IN_CLOSE_WRITE_MASK 0x00000008u
#define IN_MOVED_FROM_MASK 0x00000040u
#define IN_MOVED_TO_MASK 0x00000080u
#define IN_CREATE_MASK 0x00000100u
#define IN_DELETE_MASK 0x00000200u
#define IN_DELETE_SELF_MASK 0x00000400u
#define IN_MOVE_SELF_MASK 0x00000800u
#define IN_ISDIR_MASK 0x40000000u
#define IN_IGNORED_MASK 0x00008000u
#define IN_Q_OVERFLOW_MASK 0x00004000u
typedef struct { int used; int wd; u32 mask; vfs_node_t* node; } inotify_watch_t;
typedef struct { int wd; u32 mask; u32 cookie; char name[64]; } inotify_event_rec_t;
typedef struct {
    int used; int refs;
    inotify_watch_t watches[INOTIFY_MAX_WATCH];
    inotify_event_rec_t ring[INOTIFY_RING];
    int head, tail, count;
    int next_wd;
    u64 total;
} inotify_obj_t;
static inotify_obj_t inotifies[MAX_INOTIFY];

void inotify_fork_ref(vfs_node_t* obj) {
    int i = (int)(unsigned long)obj - 1;
    if (i >= 0 && i < MAX_INOTIFY && inotifies[i].used) inotifies[i].refs++;
}
void inotify_close_ref(vfs_node_t* obj) {
    int i = (int)(unsigned long)obj - 1;
    if (i >= 0 && i < MAX_INOTIFY && inotifies[i].used) {
        if (--inotifies[i].refs <= 0) memset(&inotifies[i], 0, sizeof(inotifies[i]));
    }
}
static inotify_obj_t* inotify_get(process_t* p, int fd) {
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != FD_TYPE_INOTIFY) return NULL;
    int i = (int)(unsigned long)p->fds[fd].data.vnode - 1;
    if (i < 0 || i >= MAX_INOTIFY || !inotifies[i].used) return NULL;
    return &inotifies[i];
}
static void inotify_enqueue(inotify_obj_t* o, int wd, u32 mask, const char* name) {
    if (o->count >= INOTIFY_RING) {
        /* overflow: replace newest with a single overflow marker */
        o->ring[o->tail] = o->ring[(o->head + INOTIFY_RING - 1) % INOTIFY_RING];
        inotify_event_rec_t* e = &o->ring[o->tail];
        e->wd = -1; e->mask = IN_Q_OVERFLOW_MASK; e->cookie = 0; e->name[0] = 0;
        o->total++;
        return;
    }
    inotify_event_rec_t* e = &o->ring[o->head];
    e->wd = wd; e->mask = mask; e->cookie = 0;
    int i = 0;
    if (name) { while (name[i] && i < 63) { e->name[i] = name[i]; i++; } }
    e->name[i] = 0;
    o->head = (o->head + 1) % INOTIFY_RING;
    o->count++;
    o->total++;
}
void inotify_notify(vfs_node_t* node, vfs_node_t* parent, const char* name, u32 evmask, int isdir) {
    for (int oi = 0; oi < MAX_INOTIFY; oi++) {
        inotify_obj_t* o = &inotifies[oi];
        if (!o->used) continue;
        for (int wi = 0; wi < INOTIFY_MAX_WATCH; wi++) {
            inotify_watch_t* w = &o->watches[wi];
            if (!w->used) continue;
            u32 m = evmask | (isdir ? IN_ISDIR_MASK : 0);
            if (node && w->node == node) {
                if (w->mask & evmask) inotify_enqueue(o, w->wd, m, "");
                if (evmask & IN_DELETE_SELF_MASK) inotify_enqueue(o, w->wd, IN_IGNORED_MASK, "");
            } else if (parent && w->node == parent && name) {
                if (w->mask & evmask) inotify_enqueue(o, w->wd, m, name);
            }
        }
    }
}

static void timerfd_update(timerfd_obj_t* o) {
    if (!o->used || o->next_ms == 0) return;
    u64 now = sched_uptime_ms();
    if (now < o->next_ms) return;
    if (o->interval_ms == 0) { o->expirations += 1; o->next_ms = 0; return; }
    u64 n = (now - o->next_ms) / o->interval_ms + 1;
    o->expirations += n;
    o->next_ms += n * o->interval_ms;
}

#define MAX_EPOLL 16
#define MAX_EPOLL_EVENTS 32
typedef struct { int used; int fd; u32 events; u64 data; u32 et_armed; u64 et_seq; } ep_item_t;
typedef struct { int used; int refs; ep_item_t items[MAX_EPOLL_EVENTS]; int n; } epoll_t;
static epoll_t epolls[MAX_EPOLL];

/* Epoll instances are shared kernel objects (like eventfds): fork/thread
 * copies and dup/SCM installs take a reference, close/exit drops it. Without
 * this, a fork+exec child's CLOEXEC close freed the PARENT's epoll instance
 * and a later epoll_create memset wiped all its registrations (Xorg's
 * listeners vanished from the waited set: snap found no fd6 item). */
void epoll_fork_ref(vfs_node_t* obj) {
    int ei = (int)(unsigned long)obj - 1;
    if (ei >= 0 && ei < MAX_EPOLL && epolls[ei].used) epolls[ei].refs++;
}
void epoll_close_ref(vfs_node_t* obj) {
    int ei = (int)(unsigned long)obj - 1;
    if (ei >= 0 && ei < MAX_EPOLL && epolls[ei].used) {
        if (--epolls[ei].refs <= 0) memset(&epolls[ei], 0, sizeof(epolls[ei]));
    }
}

/* ---- Pseudoterminal pairs (for xterm & friends) ----
 * /dev/ptmx open allocates a pair; /dev/pts/N opens its slave side.
 * Two byte rings carry master<->slave traffic. No line discipline yet:
 * bytes pass through raw in both directions (termios is stored per pair
 * and returned via TCGETS/TCSETS but not processed). That suffices for
 * xterm, which puts the slave in raw mode itself. */
#define MAX_PTYS 8
#define PTY_BUF_SZ 4096
typedef struct {
    int used;
    int master_open, slave_open;
    int locked;
    u8 to_slave[PTY_BUF_SZ];  int ts_r, ts_w, ts_n;
    u8 to_master[PTY_BUF_SZ]; int tm_r, tm_w, tm_n;
    /* Canonical-mode line editing state (slave input side) */
    u8 line_buf[PTY_BUF_SZ]; int line_len;
    int eof_pending;
    int last_out;
    struct termios term;
    unsigned short ws_row, ws_col, ws_x, ws_y;
} pty_pair_t;
static pty_pair_t ptys[MAX_PTYS];

static pty_pair_t* pty_of(fd_entry_t* e) {
    int i = (int)(unsigned long)e->data.vnode - 1;
    return (i >= 0 && i < MAX_PTYS && ptys[i].used) ? &ptys[i] : NULL;
}
void pty_ref_inc(fd_entry_t* e) {
    pty_pair_t* pp = pty_of(e); if (!pp) return;
    if (e->type == FD_TYPE_PTYM) pp->master_open++;
    else if (e->type == FD_TYPE_PTYS) pp->slave_open++;
}
void pty_ref_dec(fd_entry_t* e) {
    pty_pair_t* pp = pty_of(e); if (!pp) return;
    if (e->type == FD_TYPE_PTYM && pp->master_open > 0) pp->master_open--;
    else if (e->type == FD_TYPE_PTYS && pp->slave_open > 0) pp->slave_open--;
    if (pp->master_open == 0 && pp->slave_open == 0) memset(pp, 0, sizeof(*pp));
}
static int pty_alloc(void) {
    for (int i = 0; i < MAX_PTYS; i++) {
        if (!ptys[i].used) {
            memset(&ptys[i], 0, sizeof(ptys[i]));
            ptys[i].used = 1; ptys[i].master_open = 1; ptys[i].locked = 1;
            ptys[i].term = global_termios;
            /* Sane c_cc defaults (global_termios leaves them zero). */
            ptys[i].term.c_cc[0] = 3;    /* VINTR ^C */
            ptys[i].term.c_cc[1] = 28;   /* VQUIT ^\ */
            ptys[i].term.c_cc[2] = 0x7f; /* VERASE DEL */
            ptys[i].term.c_cc[3] = 0x15; /* VKILL ^U */
            ptys[i].term.c_cc[4] = 4;    /* VEOF ^D */
            ptys[i].term.c_cc[5] = 0;    /* VTIME */
            ptys[i].term.c_cc[6] = 1;    /* VMIN */
            ptys[i].term.c_cc[8] = 17;   /* VSTART ^Q */
            ptys[i].term.c_cc[9] = 19;   /* VSTOP ^S */
            ptys[i].term.c_cc[10] = 26;  /* VSUSP ^Z */
            ptys[i].ws_row = 24; ptys[i].ws_col = 80;
            return i;
        }
    }
    return -1;
}
static int pty_push(u8* buf, int* wpos, int* cnt, u8 ch) {
    if (*cnt >= PTY_BUF_SZ) return -1;
    buf[*wpos] = ch; *wpos = (*wpos + 1) % PTY_BUF_SZ; (*cnt)++;
    return 0;
}
static int pty_pop(u8* buf, int* rpos, int* cnt) {
    if (*cnt <= 0) return -1;
    u8 ch = buf[*rpos]; *rpos = (*rpos + 1) % PTY_BUF_SZ; (*cnt)--;
    return ch;
}

/* Output post-processing flags (asm-generic termbits values). */
#ifndef OPOST
#define OPOST 0000001
#endif
#ifndef ONLCR
#define ONLCR 0000004
#endif

static void pty_flush_line(pty_pair_t* pp) {
    for (int i = 0; i < pp->line_len; i++)
        pty_push(pp->to_slave, &pp->ts_w, &pp->ts_n, pp->line_buf[i]); /* drop if full */
    pp->line_len = 0;
}

/* One byte of master->slave input through the line discipline.
 * Returns 0 when consumed, -1 when the raw ring is full (retry). */
static int pty_input_byte(pty_pair_t* pp, u8 ch) {
    struct termios* t = &pp->term;
    if (!(t->c_lflag & ICANON))
        return pty_push(pp->to_slave, &pp->ts_w, &pp->ts_n, ch);
    cc_t verase = t->c_cc[2] ? t->c_cc[2] : 0x7f;
    cc_t vkill  = t->c_cc[3] ? t->c_cc[3] : 0x15;
    cc_t veof   = t->c_cc[4] ? t->c_cc[4] : 4;
    if (ch == veof) {
        if (pp->line_len > 0) pty_flush_line(pp);
        else pp->eof_pending++;
        return 0;
    }
    if (ch == verase) {
        if (pp->line_len > 0) {
            pp->line_len--;
            if ((t->c_lflag & ECHO) && (t->c_lflag & ECHOE)) {
                pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, '\b');
                pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, ' ');
                pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, '\b');
            }
        }
        return 0;
    }
    if (ch == vkill) {
        if ((t->c_lflag & ECHO) && (t->c_lflag & ECHOK))
            pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, '\n');
        pp->line_len = 0;
        return 0;
    }
    if (pp->line_len < PTY_BUF_SZ) pp->line_buf[pp->line_len++] = ch;
    if (t->c_lflag & ECHO) pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, ch);
    else if (ch == '\n' && (t->c_lflag & ECHONL)) pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, ch);
    if (ch == '\n') pty_flush_line(pp);
    return 0;
}

static int signal_interruptible(process_t *p);
/* timerfd_create/settime/gettime. itimerspec = {it_value{tv_sec,tv_nsec},
 * it_interval{tv_sec,tv_nsec}} (32 bytes). TFD_TIMER_ABSTIME = 1. */
static long sys_timerfd_create(trap_frame_t*f,long clockid,long flags,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -9;
    if(clockid!=0 && clockid!=1) return -22; /* CLOCK_REALTIME/CLOCK_MONOTONIC only */
    if(flags & ~(long)(0x800|0x80000)) return -22; /* TFD_NONBLOCK|TFD_CLOEXEC */
    int fd=-1; for(int i=3;i<MAX_FDS;i++) if(!p->fds[i].used){fd=i;break;} if(fd<0) return -24;
    int ti=-1; for(int i=0;i<MAX_TIMERFDS;i++) if(!timerfds[i].used){ti=i;break;} if(ti<0) return -24;
    memset(&timerfds[ti],0,sizeof(timerfds[ti])); timerfds[ti].used=1; timerfds[ti].refs=1;
    p->fds[fd].used=1; p->fds[fd].type=10; p->fds[fd].data.vnode=(vfs_node_t*)(unsigned long)(ti+1); p->fds[fd].pos=0; p->fds[fd].flags=(int)flags & (0x800|0x80000);
    return fd;
}
static long sys_timerfd_settime(trap_frame_t*f,long fd,long flags,long newv,long oldv,long a5,long a6){
    (void)f;(void)a5;(void)a6;
    process_t*p=sched_current(); timerfd_obj_t*o=timerfd_get(p,(int)fd); if(!o) return -9;
    if(flags & ~(long)1) return -22;
    if(!newv || !is_user_pointer((void*)newv)) return -14;
    i64 spec[4]={0,0,0,0};
    if(copy_from_user(spec,(void*)newv,sizeof(spec))!=0) return -14;
    /* Linux itimerspec order is {it_interval, it_value} (interval FIRST):
     * spec: [0]=interval.sec [1]=interval.nsec [2]=value.sec [3]=value.nsec */
    if(spec[1]<0||spec[1]>=1000000000LL||spec[3]<0||spec[3]>=1000000000LL||spec[0]<0||spec[2]<0) return -22;
    u64 interval_ms=(u64)spec[0]*1000+(u64)spec[1]/1000000;
    u64 value_ms=(u64)spec[2]*1000+(u64)spec[3]/1000000;
    if(oldv){
        if(!is_user_pointer((void*)oldv)) return -14;
        timerfd_update(o);
        u64 rem=0; if(o->next_ms) rem = o->next_ms>sched_uptime_ms() ? o->next_ms-sched_uptime_ms() : 0;
        i64 oldspec[4]={(i64)(o->interval_ms/1000),(i64)(o->interval_ms%1000)*1000000LL,(i64)(rem/1000),(i64)(rem%1000)*1000000LL};
        if(copy_to_user((void*)oldv,oldspec,sizeof(oldspec))!=0) return -14;
    }
    if(value_ms==0){ o->next_ms=0; o->interval_ms=0; return 0; } /* disarm (pending expirations remain readable) */
    o->interval_ms=interval_ms;
    o->next_ms = (flags&1) ? value_ms : sched_uptime_ms()+value_ms;
    if(o->next_ms==0) o->next_ms=1; /* keep the armed sentinel nonzero */
    return 0;
}
static long sys_timerfd_gettime(trap_frame_t*f,long fd,long curr,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); timerfd_obj_t*o=timerfd_get(p,(int)fd); if(!o) return -9;
    if(!curr || !is_user_pointer((void*)curr)) return -14;
    timerfd_update(o);
    u64 rem=0; if(o->next_ms) rem = o->next_ms>sched_uptime_ms() ? o->next_ms-sched_uptime_ms() : 0;
    i64 spec[4]={(i64)(o->interval_ms/1000),(i64)(o->interval_ms%1000)*1000000LL,(i64)(rem/1000),(i64)(rem%1000)*1000000LL};
    if(copy_to_user((void*)curr,spec,sizeof(spec))!=0) return -14;
    return 0;
}
/* signalfd signal selection: the fd's mask lives in fd_entry.pos (unused
 * for type 11). A signal is readable when it is blocked in this process
 * (Linux requires the signal to be blocked for signalfd delivery) and is
 * the process's current pending signal and is in the fd mask. The kernel
 * tracks a single pending signal, so distinct blocked signals coalesce
 * lossily exactly as they do for ordinary pending delivery. */
static int signalfd_pending_sig(process_t* p, int fd) {
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != 11) return 0;
    int sig = p->pending_signal;
    if (sig <= 0 || sig >= 64) return 0;
    u64 bit = 1ULL << (sig - 1);
    if (!(p->fds[fd].pos & bit)) return 0;
    if (!(p->sig_mask & bit)) return 0;
    return sig;
}
static long sys_signalfd4(trap_frame_t*f,long fd,long mask,long sizemask,long flags,long a5,long a6){
    (void)f;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -9;
    if (sizemask != 8) return -22;
    if (!mask || !is_user_pointer((void*)mask)) return -14;
    u64 m; if (copy_from_user(&m, (void*)mask, 8) != 0) return -14;
    /* fd arrives zero-extended from edi when userspace passes -1:
     * 0x00000000FFFFFFFF != -1 as a long. Compare as int. */
    if ((int)fd != -1) {
        int ifd = (int)fd;
        if (ifd < 0 || ifd >= MAX_FDS || !p->fds[ifd].used || p->fds[ifd].type != 11) return -9;
        p->fds[ifd].pos = m;
        return ifd;
    }
    if (flags & ~(long)(0x800 | 0x80000)) return -22; /* SFD_NONBLOCK|SFD_CLOEXEC */
    int nfd = -1; for (int i = 3; i < MAX_FDS; i++) if (!p->fds[i].used) { nfd = i; break; }
    if (nfd < 0) return -24;
    p->fds[nfd].used = 1; p->fds[nfd].type = 11; p->fds[nfd].data.vnode = NULL;
    p->fds[nfd].pos = m; p->fds[nfd].flags = (int)flags & (0x800 | 0x80000);
    return nfd;
}
static long sys_epoll_create1(trap_frame_t*f,long flags,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)flags;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -1;
    int ei=-1; for(int i=0;i<MAX_EPOLL;i++) if(!epolls[i].used){ei=i;break;} if(ei<0) return -24;
    int fd=-1; for(int i=3;i<MAX_FDS;i++) if(!p->fds[i].used){fd=i;break;} if(fd<0) return -24;
    memset(&epolls[ei],0,sizeof(epolls[ei])); epolls[ei].used=1; epolls[ei].refs=1;
    p->fds[fd].used=1; p->fds[fd].type=8; p->fds[fd].data.vnode=(vfs_node_t*)(unsigned long)(ei+1); p->fds[fd].pos=0; p->fds[fd].flags=(int)flags & 0x80000; /* EPOLL_CLOEXEC */
    return fd;
}
static long sys_epoll_ctl(trap_frame_t*f,long epfd,long op,long fd,long event,long a5,long a6){
    (void)f;(void)a5;(void)a6; process_t*p=sched_current(); if(!p||epfd<0||epfd>=MAX_FDS||!p->fds[epfd].used||p->fds[epfd].type!=8) return -9;
    int ei=(int)(unsigned long)p->fds[epfd].data.vnode-1; if(ei<0||ei>=MAX_EPOLL) return -9; epoll_t*e=&epolls[ei];
    /* glibc/kernel UAPI epoll_event is packed 12 bytes: u32 events, u64 data
     * at offset 4 (EPOLL_PACKED). Keep this layout exactly. */
    struct __attribute__((packed)) { u32 events; u64 data; } ev; if(event && copy_from_user(&ev,(void*)event,sizeof(ev))!=0) return -14;
    if(op==1){ /* ADD */ for(int i=0;i<MAX_EPOLL_EVENTS;i++) if(!e->items[i].used){ e->items[i].used=1; e->items[i].fd=(int)fd; e->items[i].events=ev.events; e->items[i].data=ev.data; e->items[i].et_armed=1; e->n++; return 0; } return -24; }
    if(op==2||op==3){ for(int i=0;i<MAX_EPOLL_EVENTS;i++) if(e->items[i].used && e->items[i].fd==(int)fd){ if(op==2){ e->items[i].used=0; e->n--; } else { e->items[i].events=ev.events; e->items[i].data=ev.data; e->items[i].et_armed=1; } return 0; } return -2; }
    return -22;
}
static long sys_epoll_pwait(trap_frame_t*f,long epfd,long events,long maxevents,long timeout,long sigmask,long a6){
    (void)f;(void)sigmask;(void)a6; process_t*p=sched_current(); if(!p||epfd<0||epfd>=MAX_FDS||!p->fds[epfd].used||p->fds[epfd].type!=8) return -9;
    int ei=(int)(unsigned long)p->fds[epfd].data.vnode-1; if(ei<0||ei>=MAX_EPOLL) return -9; epoll_t*e=&epolls[ei];
    if(maxevents<=0) return -22; if(maxevents>MAX_EPOLL_EVENTS) maxevents=MAX_EPOLL_EVENTS;
    struct __attribute__((packed)) { u32 events; u64 data; } out[MAX_EPOLL_EVENTS]; /* packed 12-byte ABI, see epoll_ctl */
    u64 start = sched_uptime_ms();
    (void)ei; /* epoll traces removed in xd65 (spam); refcounting is the fix */
    for(;;){
        int ready=0;
        for(int i=0;i<MAX_EPOLL_EVENTS && ready<maxevents;i++){
            if(!e->items[i].used) continue;
            int fd=e->items[i].fd; u32 re=0; u64 etseq=e->items[i].et_seq;
            if(fd>=0 && fd<MAX_FDS && p->fds[fd].used){
                if((e->items[i].events&1) && fd==0 && keyboard_data_ready()) re|=1;
                if((e->items[i].events&4) && (fd==1||fd==2)) re|=4;
                if(p->fds[fd].type==6){ int pi=(int)(unsigned long)p->fds[fd].data.vnode-1; if(pi>=0&&pi<MAX_PIPES){ etseq=kpipes[pi].wseq; if((e->items[i].events&1) && kpipes[pi].r!=kpipes[pi].w) re|=1; if(kpipes[pi].writers==0) re|=16; /* EPOLLHUP at EOF (always reported); without it Xorg spins forever on a perpetually-"ready" pipe it never reads */ } }
                if((e->items[i].events&4) && p->fds[fd].type==7) re|=4;
                if(p->fds[fd].type==9){ eventfd_obj_t* eo=eventfd_get(p,fd); if(eo) etseq=eo->count; if((e->items[i].events&1) && eo && eo->count!=0) re|=1; if(e->items[i].events&4) re|=4; }
                if(p->fds[fd].type==10){ timerfd_obj_t* o=timerfd_get(p,fd); if(o) timerfd_update(o); if((e->items[i].events&1) && o && o->expirations!=0) re|=1; if(e->items[i].events&4) re|=4; }
                if(p->fds[fd].type==11){ if((e->items[i].events&1) && signalfd_pending_sig(p,fd)) re|=1; if(e->items[i].events&4) re|=4; }
                if(p->fds[fd].type==FD_TYPE_UNIX){ unix_socket_t* sk=(unix_socket_t*)p->fds[fd].data.unix_sock; if(sk) etseq=sk->write_seq; re |= (u32)unix_poll_fd(fd, (short)e->items[i].events); }
                if(p->fds[fd].type==FD_TYPE_DRM){ extern int drm_events_pending(void); extern u64 drm_events_seq(void); etseq=drm_events_seq(); if((e->items[i].events&1) && drm_events_pending()) re|=1; if(e->items[i].events&4) re|=4; }
                if(p->fds[fd].type==FD_TYPE_INOTIFY){ inotify_obj_t* o=inotify_get(p,fd); if(o){ etseq=o->total; if((e->items[i].events&1) && o->count>0) re|=1; if(e->items[i].events&4) re|=4; } }
                if(p->fds[fd].type==FD_TYPE_PTYM || p->fds[fd].type==FD_TYPE_PTYS){ pty_pair_t* pp=pty_of(&p->fds[fd]); if(pp){ int is_m=(p->fds[fd].type==FD_TYPE_PTYM); int avail=is_m?pp->tm_n:(pp->ts_n+pp->eof_pending); int peer_open=is_m?(pp->slave_open>0):(pp->master_open>0); int space=PTY_BUF_SZ-(is_m?pp->ts_n:pp->tm_n); if(e->items[i].events&1){ if(avail>0) re|=1; if(!peer_open) re|=16; } if((e->items[i].events&4)&&space>0) re|=4; } }
            }
            if(e->items[i].events & 0x80000000u){ /* EPOLLET: report on armed edge or writer-seq change (ERR/HUP always) */
                if(!re){ e->items[i].et_armed=1; e->items[i].et_seq=etseq; }
                else if(e->items[i].et_armed || etseq != e->items[i].et_seq || (re & 24)){ out[ready].events=re; out[ready].data=e->items[i].data; ready++; e->items[i].et_armed=0; e->items[i].et_seq=etseq; }
            } else if(re){ out[ready].events=re; out[ready].data=e->items[i].data; ready++; }
        }
        if(ready>0){ int cpr = copy_to_user((void*)events,out,ready*sizeof(out[0]));
            if(cpr!=0) return -14; return ready; }
        if(timeout==0) return 0;
        if(timeout>0 && (long)(sched_uptime_ms()-start) >= timeout) return 0;
        if(signal_interruptible(p)) return -4; /* EINTR */
        sched_sleep((timeout>0 && timeout<10) ? (u32)timeout : 10);
    }
}
static long sys_epoll_wait(trap_frame_t*f,long epfd,long events,long maxevents,long timeout,long a5,long a6){
    return sys_epoll_pwait(f, epfd, events, maxevents, timeout, 0, a6);
}
static long sys_epoll_pwait2(trap_frame_t*f,long epfd,long events,long maxevents,long timeout_ts,long sigmask,long sigsetsize){
    /* timeout_ts is pointer to struct timespec or NULL */
    long timeout_ms = -1;
    if (timeout_ts && is_user_pointer((void*)timeout_ts)) {
        i64 ts[2]={0,0};
        if (copy_from_user(ts,(void*)timeout_ts,sizeof(ts))==0) {
            i64 ms = ts[0]*1000 + ts[1]/1000000;
            if (ms < 0) ms = 0;
            if (ms > 0x7fffffff) ms = 0x7fffffff;
            timeout_ms = (long)ms;
        }
    } else if (timeout_ts == 0) {
        timeout_ms = -1;
    }
    return sys_epoll_pwait(f, epfd, events, maxevents, timeout_ms, sigmask, sigsetsize);
}
static long sys_eventfd2(trap_frame_t*f,long initval,long flags,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -1;
    int fd=-1; for(int i=3;i<MAX_FDS;i++) if(!p->fds[i].used){fd=i;break;} if(fd<0) return -24;
    int ei=-1; for(int i=0;i<MAX_EVENTFDS;i++) if(!eventfds[i].used){ei=i;break;} if(ei<0) return -24;
    eventfds[ei].used=1; eventfds[ei].refs=1; eventfds[ei].count=(u64)initval;
    p->fds[fd].used=1; p->fds[fd].type=9; p->fds[fd].data.vnode=(vfs_node_t*)(unsigned long)(ei+1); p->fds[fd].pos=0; p->fds[fd].flags=(int)flags;
    return fd;
}
static long sys_write(trap_frame_t* frame, long fd, long buf, long count, long a4, long a5, long a6) {
    (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();

    if (!p || fd < 0 || fd >= MAX_FDS) return -9; /* EBADF */
    if (count < 0) return -22; /* EINVAL */
    /* Zero-length transfers succeed without touching the buffer (Linux
     * semantics); the file branch below would kmalloc(0) and fail. */
    if (count == 0) return (p->fds[fd].used || fd == 1 || fd == 2) ? 0 : -9; /* EBADF */
    if (!p->fds[fd].used) {
        if (fd == 1 || fd == 2) {
            char temp[256]; long left=count, offset=0;
            while (left>0){ long chunk=left<255?left:255; if(copy_from_user(temp,(void*)((char*)buf+offset),chunk)!=0) return -14; for(long i=0;i<chunk;i++) print_char(temp[i]); offset+=chunk; left-=chunk; }
            return count;
        }
        return -9; /* EBADF */
    }
    if (!is_user_pointer((void*)buf)) return -14; /* EFAULT */
    if (p->fds[fd].type == 7) {
        int pi = (int)(unsigned long)p->fds[fd].data.vnode - 1; if(pi<0||pi>=MAX_PIPES) return -1;
        kpipe_t* pp=&kpipes[pi]; u64 put=0;
        while(put < (u64)count){ 
            u32 next=(pp->w+1)%PIPE_BUF_SZ; 
            if(next==pp->r){
                if(pp->readers==0) return -32; /* EPIPE */
                if(signal_interruptible(p)) return put>0 ? (long)put : -4; /* EINTR */
                if(p->fds[fd].flags & O_NONBLOCK) return put>0 ? (long)put : -EAGAIN;
                sched_yield(); continue;
            }
            u8 ch; if(copy_from_user(&ch,(u8*)buf+put,1)!=0) return -14; pp->buf[pp->w]=ch; pp->w=next; put++; 
        }
            pp->wseq++;

        return (long)put;
    }
    if (p->fds[fd].type == 9) {
        if ((u64)count < 8) return -22;
        u64 val=0; if (copy_from_user(&val,(void*)buf,8)!=0) return -14;
        eventfd_obj_t* eo = eventfd_get(p, fd);
        if (!eo) return -9;
        eo->count += val;
        return 8;
    }
    if ((fd == 1 || fd == 2) && p->fds[fd].data.vnode == NULL) {
        char temp[256];
        long left = count;
        long offset = 0;
        while (left > 0) {
            long chunk = left < 255 ? left : 255;
            if (copy_from_user(temp, (void*)((char*)buf + offset), chunk) != 0) return -1;
            for (long i = 0; i < chunk; i++) print_char(temp[i]);
            offset += chunk;
            left -= chunk;
        }
        return count;
    }
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8* data = kmalloc(count);
        if (!data) return -1;
        if (copy_from_user(data, (void*)buf, count) != 0) { kfree(data); return -14; }
        int res = unix_send(fd, data, (int)count);
        kfree(data);
        return res;
    }
    if (p->fds[fd].type == FD_TYPE_PTYM || p->fds[fd].type == FD_TYPE_PTYS) {
        pty_pair_t* pp = pty_of(&p->fds[fd]); if (!pp) return -5; /* EIO */
        int to_slave = (p->fds[fd].type == FD_TYPE_PTYM);
        if (to_slave && pp->slave_open == 0) return -5;
        if (!to_slave && pp->master_open == 0) return -5;
        u64 put = 0; u8 ch = 0; int have_ch = 0, pending_cr = 0;
        while (put < (u64)count) {
            if (!have_ch) {
                if (copy_from_user(&ch, (u8*)buf + put, 1) != 0) return put ? (long)put : -14;
                have_ch = 1;
                if (!to_slave && (pp->term.c_oflag & OPOST) && (pp->term.c_oflag & ONLCR) && ch == '\n' && pp->last_out != '\r')
                    pending_cr = 1;
            }
            if (pending_cr) {
                if (pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, '\r') != 0) {
                    if (p->fds[fd].flags & O_NONBLOCK) return put ? (long)put : -EAGAIN;
                    sched_yield(); continue;
                }
                pending_cr = 0; pp->last_out = '\r';
            }
            int pr = to_slave ? pty_input_byte(pp, ch)
                              : pty_push(pp->to_master, &pp->tm_w, &pp->tm_n, ch);
            if (pr != 0) {
                if (p->fds[fd].flags & O_NONBLOCK) return put ? (long)put : -EAGAIN;
                sched_yield(); continue;
            }
            pp->last_out = ch; have_ch = 0; put++;
        }
        return (long)put;
    }
    if (p->fds[fd].type != 0) return -1;
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -1;
    u8* tmp_buf = kmalloc(count);
    if (!tmp_buf) return -1;
    if (copy_from_user(tmp_buf, (void*)buf, count) != 0) { kfree(tmp_buf); return -1; }
    if (p->fds[fd].flags & O_APPEND) p->fds[fd].pos = node->size;
    int res = vfs_write(node, tmp_buf, count, p->fds[fd].pos);
    if (res > 0) p->fds[fd].pos += res;
    kfree(tmp_buf);
    return res;
}

static void signal_check(process_t *p) {
    if (!p || !p->pending_signal) return;
    int sig = p->pending_signal;
    p->pending_signal = 0;
    if (sig < 32 && p->sig_disp[sig] == 1) return;
    sched_exit(128 + sig);
}

/* Deliverable-signal test for blocking loops: a pending signal that is
 * neither blocked nor ignored must interrupt the syscall with EINTR
 * (-4); syscall_handler_c then runs the handler (or exits).  Loops
 * that exit(128+sig) directly bypass installed handlers entirely. */
static int signal_interruptible(process_t *p) {
    if (!p) return 0;
    int sig = p->pending_signal;
    if (sig <= 0 || sig >= 64) return 0;
    if (p->sig_mask & (1ULL << (sig - 1))) return 0;
    if (sig < 32 && p->sig_disp[sig] == 1) return 0; /* SIG_IGN */
    if (p->sig_flags[sig] & 0x10000000ULL) return 0; /* SA_RESTART */
    return 1;
}


static long sys_read(trap_frame_t* frame, long fd, long buf, long count, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS) return -9; /* EBADF */
    if (count < 0) return -22; /* EINVAL */
    if (count == 0) return (p->fds[fd].used || fd == 1 || fd == 2) ? 0 : -9; /* EBADF */
    if (!p->fds[fd].used) {
        if (fd == 1 || fd == 2) {
            char temp[256]; long left=count, offset=0;
            while (left>0){ long chunk=left<255?left:255; if(copy_from_user(temp,(void*)((char*)buf+offset),chunk)!=0) return -14; for(long i=0;i<chunk;i++) print_char(temp[i]); offset+=chunk; left-=chunk; }
            return count;
        }
        return -9; /* EBADF */
    }
    if (!is_user_pointer((void*)buf)) return -14; /* EFAULT */
    if (p->fds[fd].type == 6) {
        int pi = (int)(unsigned long)p->fds[fd].data.vnode - 1; if(pi<0||pi>=MAX_PIPES) return -1;
        kpipe_t* pp=&kpipes[pi]; u64 got=0; u8* out=(u8*)buf;
        while(got < (u64)count){ 
            if(pp->r==pp->w){
                if(got>0) break;
                if(pp->writers==0) break;
                if(signal_interruptible(p)) return got>0 ? (long)got : -4; /* EINTR */
                if(p->fds[fd].flags & O_NONBLOCK) return got>0 ? (long)got : -EAGAIN;
                sched_yield(); continue;
            }
            u8 ch=pp->buf[pp->r]; pp->r=(pp->r+1)%PIPE_BUF_SZ; if(copy_to_user(out+got,&ch,1)!=0) return -14; got++; 
        }
        return (long)got;
    }
    if (p->fds[fd].type == FD_TYPE_INOTIFY) {
        inotify_obj_t* o = inotify_get(p, fd);
        if (!o) return -9;
        long got = 0;
        for (;;) {
            while (o->count > 0) {
                inotify_event_rec_t* e = &o->ring[o->tail];
                u32 nlen = 0; while (e->name[nlen]) nlen++;
                u32 elen = 16 + nlen + 1;
                if (got + (long)elen > count) {
                    if (got == 0) return -22;
                    return got;
                }
                u8 hdr[16];
                i32 wd32 = e->wd;
                memcpy(hdr, &wd32, 4); memcpy(hdr+4, &e->mask, 4); memcpy(hdr+8, &e->cookie, 4); memcpy(hdr+12, &elen, 4);
                if (copy_to_user((u8*)buf + got, hdr, 16) != 0) return -14;
                if (nlen && copy_to_user((u8*)buf + got + 16, e->name, nlen + 1) != 0) return -14;
                got += elen;
                o->tail = (o->tail + 1) % INOTIFY_RING;
                o->count--;
            }
            if (got > 0) return got;
            if (signal_interruptible(p)) return -4;
            if (p->fds[fd].flags & O_NONBLOCK) return -EAGAIN;
            sched_sleep(1);
            if (p->pending_signal) { int sig=p->pending_signal; p->pending_signal=0; sched_exit(128 + sig); }
        }
    }
    if (p->fds[fd].type == 9) {
        if ((u64)count < 8) return -22;
        eventfd_obj_t* eo = eventfd_get(p, fd);
        if (!eo) return -9;
        while (eo->count == 0) {
            if (p->fds[fd].flags & O_NONBLOCK) return -EAGAIN;
            sched_sleep(1);
            if (p->pending_signal) { int sig=p->pending_signal; p->pending_signal=0; sched_exit(128 + sig);}
        }
        u64 val = eo->count; eo->count = 0;
        if (copy_to_user((void*)buf, &val, 8) != 0) return -14;
        return 8;
    }
    if (p->fds[fd].type == 10) {
        if ((u64)count < 8) return -22;
        timerfd_obj_t* o = timerfd_get(p, fd);
        if (!o) return -9;
        for (;;) {
            timerfd_update(o);
            if (o->expirations > 0) break;
            if (signal_interruptible(p)) return -4; /* EINTR */
            if (p->fds[fd].flags & 0x800) return -EAGAIN; /* O_NONBLOCK/TFD_NONBLOCK */
            sched_sleep(1);
        }
        u64 val = o->expirations; o->expirations = 0;
        if (copy_to_user((void*)buf, &val, 8) != 0) return -14;
        return 8;
    }
    if (p->fds[fd].type == 11) {
        if ((u64)count < 128) return -22; /* EINVAL: siginfo is 128 bytes */
        for (;;) {
            int sig = signalfd_pending_sig(p, fd);
            if (sig) {
                u8 si[128]; memset(si, 0, sizeof(si));
                *(int *)si = sig;              /* ssi_signo */
                *(int *)(si + 8) = -1;         /* ssi_code = SI_USER */
                p->pending_signal = 0;
                if (copy_to_user((void*)buf, si, 128) != 0) return -14;
                return 128;
            }
            if (p->fds[fd].flags & 0x800) return -EAGAIN; /* SFD_NONBLOCK */
            if (signal_interruptible(p)) return -4; /* EINTR */
            sched_sleep(1);
        }
    }

    if (p->pending_signal) {
        int sig = p->pending_signal;
        p->pending_signal = 0;
        sched_exit(128 + sig);
    }

    if (fd == 0 && p->fds[0].data.vnode == NULL) {
        long read_count = 0;
        u8 *user_buf = (u8*)buf;
        while (read_count < count) {
            while (!keyboard_data_ready()) {
                if (read_count > 0) return read_count;
                if (p->fds[fd].flags & O_NONBLOCK) return read_count > 0 ? read_count : -EAGAIN;
                if (p->pending_signal) {
                    int sig = p->pending_signal;
                    p->pending_signal = 0;
                    sched_exit(128 + sig);
                }
                keyboard_wait_data();
            }
            char c = keyboard_getc();
            u8 tmp = (u8)c;
            if (copy_to_user(user_buf + read_count, &tmp, 1) != 0) return -1;
            read_count++;
            if (tmp == '\n' || tmp == '\r' || tmp == 4) break;
        }
        return read_count;
    }

    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8* data = kmalloc(count);
        if (!data) return -1;
        int res = unix_recv(fd, data, (int)count);
        if (res > 0 && copy_to_user((void*)buf, data, res) != 0) { kfree(data); return -14; }
        kfree(data);
        return res;
    }
    if (p->fds[fd].type == FD_TYPE_PTYM || p->fds[fd].type == FD_TYPE_PTYS) {
        pty_pair_t* pp = pty_of(&p->fds[fd]); if (!pp) return -5; /* EIO */
        int from_slave = (p->fds[fd].type == FD_TYPE_PTYM);
        u64 got = 0;
        while (got < (u64)count) {
            int ch = from_slave ? pty_pop(pp->to_master, &pp->tm_r, &pp->tm_n)
                                : pty_pop(pp->to_slave, &pp->ts_r, &pp->ts_n);
            if (ch < 0) {
                int peer_closed = from_slave ? (pp->slave_open == 0) : (pp->master_open == 0);
                if (got > 0) break;
                if (!from_slave && pp->eof_pending > 0) { pp->eof_pending--; return 0; } /* ^D on empty line */
                if (peer_closed) return 0;
                if (signal_interruptible(p)) return -4; /* EINTR */
                if (p->fds[fd].flags & O_NONBLOCK) return -EAGAIN;
                sched_yield(); continue;
            }
            u8 b = (u8)ch;
            if (copy_to_user((u8*)buf + got, &b, 1) != 0) return got ? (long)got : -14;
            got++;
        }
        return (long)got;
    }

    if (p->fds[fd].type != 0 && p->fds[fd].type != FD_TYPE_DRM) { if(fd==2) {print("[w badtype fd2 t="); printnum((u64)p->fds[fd].type); print("]");} return -1; }
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) { if(fd==2) print("[w nonode fd2]"); return -1; }
    u8* tmp_buf = kmalloc(count);
    if (!tmp_buf) return -1;
    int res = vfs_read(node, tmp_buf, count, p->fds[fd].pos);
    if (res > 0) {
        if (copy_to_user((void*)buf, tmp_buf, res) != 0) { kfree(tmp_buf); return -1; }
        p->fds[fd].pos += res;
    }
    kfree(tmp_buf);
    return res;
}

static long sys_open(trap_frame_t* frame, long path, long flags, long mode, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    char path_buf[256];
    if ((u64)path >= 0xFFFF800000000000ULL) { strncpy(path_buf,(const char*)path,255); path_buf[255]=0; }
    else if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -14;
    int fd = -1;
    int flim = MAX_FDS;
    if (p->rlim_nofile_cur && p->rlim_nofile_cur < (u64)MAX_FDS) flim = (int)p->rlim_nofile_cur;
    for (int i = 3; i < flim; i++) {
        if (!p->fds[i].used) { fd = i; break; }
    }
    if (fd == -1) return -24;
    int f = (int)flags;
    /* /dev/fd/N special-case */
    if (strncmp(path_buf, "/dev/fd/", 8) == 0) {
        int tfd = 0; int ok=1;
        for (int i=8; path_buf[i]; i++) { if(path_buf[i]<'0'||path_buf[i]>'9'){ok=0;break;} tfd=tfd*10+(path_buf[i]-'0'); }
        if (ok && tfd>=0 && tfd<MAX_FDS && p->fds[tfd].used) {
            p->fds[fd] = p->fds[tfd];
            p->fds[fd].flags = f;
            if (p->fds[fd].type == FD_TYPE_FILE || p->fds[fd].type == FD_TYPE_DRM) vfs_retain(p->fds[fd].data.vnode);
            return fd;
        }
    }
    /* Pseudoterminals: /dev/ptmx (master) and /dev/pts/N (slave). */
    if (strcmp(path_buf, "/dev/ptmx") == 0) {
        int pi = pty_alloc();
        if (pi < 0) return -24; /* EMFILE-ish: no pty pairs left */
        p->fds[fd].used = 1; p->fds[fd].type = FD_TYPE_PTYM;
        p->fds[fd].data.vnode = (vfs_node_t*)(unsigned long)(pi + 1);
        p->fds[fd].pos = 0; p->fds[fd].flags = f;
        return fd;
    }
    if (strncmp(path_buf, "/dev/pts/", 9) == 0) {
        int pi = 0, ok = path_buf[9] != 0;
        for (int i = 9; path_buf[i]; i++) { if (path_buf[i] < '0' || path_buf[i] > '9') { ok = 0; break; } pi = pi * 10 + (path_buf[i] - '0'); }
        if (ok && pi >= 0 && pi < MAX_PTYS && ptys[pi].used) {
            ptys[pi].slave_open++;
            p->fds[fd].used = 1; p->fds[fd].type = FD_TYPE_PTYS;
            p->fds[fd].data.vnode = (vfs_node_t*)(unsigned long)(pi + 1);
            p->fds[fd].pos = 0; p->fds[fd].flags = f;
            return fd;
        }
        if (ok) return -6; /* ENXIO: no such pty */
    }
    vfs_node_t* node = vfs_open(path_buf, (f & ~O_CLOEXEC), (int)mode);
    if (!node) return -2;
    if ((f & 0x10000) && node->type != VFS_DIR) { /* O_DIRECTORY */
        vfs_close(node); return -20;
    }
    if (node->type == VFS_DIR && (f & 3) != 0) { /* writing dir */
        vfs_close(node); return -21; /* EISDIR */
    }
    p->fds[fd].used = 1;
    p->fds[fd].type = devfs_is_drm_node(node) ? FD_TYPE_DRM : (devfs_is_fb0_node(node) ? FD_TYPE_DRM : FD_TYPE_FILE);
    p->fds[fd].data.vnode = node;
    p->fds[fd].pos = ((f & O_APPEND) && node->type == VFS_FILE) ? node->size : 0;
    p->fds[fd].flags = f;
    return fd;
}


/* Account for a duplicated or inherited pipe endpoint.  Every fd that
 * refers to an end must be counted, otherwise closing one copy (e.g. the
 * child's inherited write end after fork) makes the peer see EOF while
 * the other process still holds the pipe open. */
void kpipe_fd_ref(fd_entry_t* e) {
    if (!e) return;
    if (e->type == 6 || e->type == 7) {
        int pi = (int)(unsigned long)e->data.vnode - 1;
        if (pi >= 0 && pi < MAX_PIPES) {
            if (e->type == 6) kpipes[pi].readers++;
            else kpipes[pi].writers++;
        }
    }
}

/* Release a pipe endpoint's references; used by close and process exit. */
void kpipe_release_fd(fd_entry_t* e) {
    if (!e) return;
    if (e->type == 6 || e->type == 7) {
        int pi = (int)(unsigned long)e->data.vnode - 1;
        if (pi >= 0 && pi < MAX_PIPES) {
            if (e->type == 6 && kpipes[pi].readers > 0) kpipes[pi].readers--;
            if (e->type == 7 && kpipes[pi].writers > 0) kpipes[pi].writers--;
            if (kpipes[pi].readers == 0 && kpipes[pi].writers == 0) memset(&kpipes[pi], 0, sizeof(kpipes[pi]));
        }
    }
}

static long sys_close(trap_frame_t* frame, long fd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9; /* EBADF */
    if (p->fds[fd].type == 6 || p->fds[fd].type == 7) {
        int pi=(int)(unsigned long)p->fds[fd].data.vnode-1; if(pi>=0&&pi<MAX_PIPES){ if(p->fds[fd].type==6 && kpipes[pi].readers>0) kpipes[pi].readers--; if(p->fds[fd].type==7 && kpipes[pi].writers>0) kpipes[pi].writers--; if(kpipes[pi].readers==0 && kpipes[pi].writers==0) memset(&kpipes[pi],0,sizeof(kpipes[pi])); }
        p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0;
    }
    if (p->fds[fd].type == 8) { epoll_close_ref(p->fds[fd].data.vnode); p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0; }
    if (p->fds[fd].type == 9) {
        int ei=(int)(unsigned long)p->fds[fd].data.vnode-1;
        if(ei>=0&&ei<MAX_EVENTFDS&&eventfds[ei].used){ eventfds[ei].refs--; if(eventfds[ei].refs<=0) memset(&eventfds[ei],0,sizeof(eventfds[ei])); }
        p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0;
    }
    if (p->fds[fd].type == 10) { timerfd_close_ref(p->fds[fd].data.vnode); p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0; }
    if (p->fds[fd].type == 11){ p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0; }
    if (p->fds[fd].type == FD_TYPE_INOTIFY) { inotify_close_ref(p->fds[fd].data.vnode); p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0; }
    if (p->fds[fd].type == FD_TYPE_PTYM || p->fds[fd].type == FD_TYPE_PTYS) { pty_ref_dec(&p->fds[fd]); p->fds[fd].used=0; p->fds[fd].data.vnode=NULL; p->fds[fd].type=0; return 0; }
    if (p->fds[fd].type == FD_TYPE_KCHAN) return kchan_close_fd(p, fd);
    if ((p->fds[fd].type == FD_TYPE_FILE || p->fds[fd].type == FD_TYPE_DRM) &&
        p->fds[fd].data.vnode) {
        vfs_close(p->fds[fd].data.vnode);
    } else if (p->fds[fd].type == FD_TYPE_UNIX) {
        unix_close(fd);
    }
    p->fds[fd].used = 0;
    memset(&p->fds[fd], 0, sizeof(fd_entry_t));
    return 0;
}

static long sys_brk(trap_frame_t* frame, long addr, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;

    if (addr == 0) return p->heap_end;

    if ((u64)addr > p->heap_end) {
        u64 old_page = (p->heap_end + 4095) & ~4095ULL;
        u64 new_page = ((u64)addr + 4095) & ~4095ULL;
        u64* pml4 = (u64*)p->cr3;

        u64 old_cr3;
        __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
        if (old_cr3 != p->cr3) {
            __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
        }

        for (u64 virt = old_page; virt < new_page; virt += 4096) {
            u64 phys = (u64)pmm_alloc_page();
            if (!phys) {
                extern void print(const char*);
                print("[brk: no pages]\n");
                if (old_cr3 != p->cr3) {
                    __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
                }
                return -1;
            }
            paging_map_for_process(pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX | PAGE_ZRAMABLE);
            memset((void*)virt, 0, 4096);
        }

        if (old_cr3 != p->cr3) {
            __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
        }
    }

    p->heap_end = addr;
    return addr;
}

static long sys_getpid(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_get_pid();
}


static long sys_getrlimit(trap_frame_t* f,long res,long rlim,long a3,long a4,long a5,long a6){(void)f;(void)a3;(void)a4;(void)a5;(void)a6; if(rlim){ u64 v[2]={0x7FFFFFFFFFFFFFFFULL,0x7FFFFFFFFFFFFFFFULL}; if(res==7){ process_t* p=sched_current(); v[0]=p&&p->rlim_nofile_cur?p->rlim_nofile_cur:1048576; v[1]=1048576; } copy_to_user((void*)rlim,v,sizeof(v)); } return 0;}
static long sys_setrlimit(trap_frame_t* f,long res,long rlim,long a3,long a4,long a5,long a6){(void)f;(void)a3;(void)a4;(void)a5;(void)a6; if(res==7&&rlim){ u64 v[2]; if(copy_from_user(v,(void*)rlim,sizeof(v))!=0) return -14; process_t* p=sched_current(); if(p) p->rlim_nofile_cur=v[0]; } return 0;}
static long sys_sysinfo(trap_frame_t* f,long buf,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; if(!buf) return -14; /* Linux struct sysinfo is 112 bytes; writing 128 overflows the caller's buffer. */ u8 z[112]; memset(z,0,sizeof(z)); u64 up=get_ticks()/1000; memcpy(z,&up,8); u64 ram=memory_used()+memory_free(); memcpy(z+32,&ram,8); u64 freer=memory_free(); memcpy(z+40,&freer,8); copy_to_user((void*)buf,z,sizeof(z)); return 0;}
static long sys_gettimeofday(trap_frame_t* f,long tv,long tz,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    if(tv && is_user_pointer((void*)tv)){ u64 t=get_ticks(); u64 v[2]={t/1000,(t%1000)*1000}; copy_to_user((void*)tv,v,16);} 
    if(tz && is_user_pointer((void*)tz)){ int z[2]={0,0}; copy_to_user((void*)tz,z,8);} 
    return 0;
}
static long sys_getrusage(trap_frame_t* f,long who,long usage,long a3,long a4,long a5,long a6){(void)f;(void)who;(void)a3;(void)a4;(void)a5;(void)a6; if(usage&&is_user_pointer((void*)usage)){ u8 z[144]; memset(z,0,sizeof(z)); copy_to_user((void*)usage,z,sizeof(z)); } return 0;}
static long sys_umask(trap_frame_t* f,long mask,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; static u32 m=022; u32 o=m; m=(u32)mask; return o; }
static long sys_personality(trap_frame_t* f,long persona,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; if((unsigned long)persona==0xffffffffUL) return 0; return 0; }
static long sys_prctl(trap_frame_t* f,long opt,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a3;(void)a4;(void)a5;(void)a6; if(opt==16){ if(a2&&is_user_pointer((void*)a2)){ char n[16]={0}; process_t* p=sched_current(); if(p){ strncpy(n,p->name,15); copy_to_user((void*)a2,n,16);} } return 0; } if(opt==38){ process_t* p=sched_current(); if(p) p->no_new_privs=a2?1:0; return 0; } if(opt==39){ process_t* p=sched_current(); if(a2&&is_user_pointer((void*)a2)){ int v=p?p->no_new_privs:0; copy_to_user((void*)a2,&v,4);} return 0; } return 0; }
static long sys_sched_getaffinity(trap_frame_t* f,long pid,long len,long mask,long a4,long a5,long a6){(void)f;(void)pid;(void)a4;(void)a5;(void)a6; if(mask&&is_user_pointer((void*)mask)){ u8 z[128]; memset(z,0,sizeof(z)); if(len>0){ z[0]=1; if(len>(long)sizeof(z)) len=sizeof(z); copy_to_user((void*)mask,z,(u64)len);} } return 8; }
static long sys_sched_setaffinity(trap_frame_t* f,long pid,long len,long mask,long a4,long a5,long a6){(void)f;(void)pid;(void)len;(void)mask;(void)a4;(void)a5;(void)a6; return 0; }
static long sys_clock_getres(trap_frame_t* f,long clk,long res,long a3,long a4,long a5,long a6){(void)f;(void)clk;(void)a3;(void)a4;(void)a5;(void)a6; if(res){ u64 ts[2]={0,1}; copy_to_user((void*)res,ts,sizeof(ts)); } return 0;}



static long sys_membarrier(trap_frame_t*f,long cmd,long flags,long a3,long a4,long a5,long a6){(void)f;(void)cmd;(void)flags;(void)a3;(void)a4;(void)a5;(void)a6; return 0;}
static long sys_getppid(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_get_ppid();
}

static long sys_setpgid(trap_frame_t* frame, long pid, long pgid, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    extern void sched_set_process_pgid(int, u32);
    /* POSIX: pid==0 -> caller, pgid==0 -> pid */
    process_t* cur = sched_current();
    if (pid == 0) pid = cur ? (long)cur->pid : 0;
    if (pgid == 0) pgid = pid;
    sched_set_process_pgid((int)pid, (u32)pgid);
    return 0;
}

static long sys_set_terminal_pgid(trap_frame_t* frame, long pid, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    extern void sched_set_terminal_pgid(u32);
    sched_set_terminal_pgid((u32)pid);
    return 0;
}

static long sys_sleep(trap_frame_t* frame, long ms, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    sched_sleep(ms);
    return 0;
}


static long sys_nanosleep(trap_frame_t* f,long req,long rem,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    if(!is_user_pointer((void*)req)) return -14;
    u64 ts[2]={0,0};
    if(copy_from_user(ts,(void*)req,16)!=0) return -14;
    u64 ms = ts[0]*1000 + ts[1]/1000000;
    if(ms==0) ms=1;
    sched_sleep((long)ms);
    if(rem && is_user_pointer((void*)rem)){ u64 z[2]={0,0}; copy_to_user((void*)rem,z,16); }
    return 0;
}
static long sys_clock_nanosleep(trap_frame_t* f,long clockid,long flags,long req,long rem,long a5,long a6){
    (void)clockid;(void)flags;(void)a5;(void)a6;
    return sys_nanosleep(f,req,rem,0,0,0,0);
}
static long sys_yield(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    sched_yield();
    return 0;
}

#define MAP_SHARED    0x01
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20
#define MAP_PRIVATE   0x02
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4

/* Demand-populated anonymous VMAs, keyed by address-space CR3.
 * A PROT_NONE anonymous reservation (musl/glibc stack + arena
 * reserve) records a VMA only; pages populate on first fault via
 * mmap_demand_fault(). Eagerly populating a 1 GiB reservation held
 * a GiB of RAM and broke fork() under the resulting pressure. */
typedef struct { u64 cr3, start, end; u32 prot; int used; } mmap_vma_t;
static mmap_vma_t mmap_vmas[1024];
static int vma_find_free(void) { for (int i = 0; i < 1024; i++) if (!mmap_vmas[i].used) return i; return -1; }
static mmap_vma_t* vma_lookup(u64 cr3, u64 va) {
    for (int i = 0; i < 1024; i++) { mmap_vma_t* v = &mmap_vmas[i]; if (v->used && v->cr3 == cr3 && va >= v->start && va < v->end) return v; }
    return 0;
}
static int vma_range_conflict(u64 cr3, u64 start, u64 end, u64* jump_end) {
    for (int i = 0; i < 1024; i++) { mmap_vma_t* v = &mmap_vmas[i];
        if (v->used && v->cr3 == cr3 && start < v->end && end > v->start) { *jump_end = v->end; return 1; }
    }
    return 0;
}
static void vma_add(u64 cr3, u64 start, u64 end, u32 prot) {
    int i = vma_find_free(); if (i < 0) return;
    mmap_vmas[i].cr3 = cr3; mmap_vmas[i].start = start; mmap_vmas[i].end = end; mmap_vmas[i].prot = prot; mmap_vmas[i].used = 1;
}
void vma_clear_cr3(u64 cr3) { for (int i = 0; i < 1024; i++) if (mmap_vmas[i].used && mmap_vmas[i].cr3 == cr3) mmap_vmas[i].used = 0; }
static void vma_copy(u64 from_cr3, u64 to_cr3) {
    if (from_cr3 == to_cr3) return;
    for (int i = 0; i < 1024; i++) if (mmap_vmas[i].used && mmap_vmas[i].cr3 == from_cr3) {
        int j = vma_find_free(); if (j < 0) return;
        mmap_vmas[j] = mmap_vmas[i]; mmap_vmas[j].cr3 = to_cr3;
    }
}
static void vma_split(u64 cr3, u64 va) {
    for (int i = 0; i < 1024; i++) { mmap_vma_t* v = &mmap_vmas[i];
        if (v->used && v->cr3 == cr3 && va > v->start && va < v->end) {
            int j = vma_find_free(); if (j < 0) return;
            mmap_vmas[j] = *v; mmap_vmas[j].start = va; v->end = va; return;
        }
    }
}
static void vma_set_prot(u64 cr3, u64 start, u64 end, u32 prot) {
    vma_split(cr3, start); vma_split(cr3, end);
    for (int i = 0; i < 1024; i++) { mmap_vma_t* v = &mmap_vmas[i];
        if (v->used && v->cr3 == cr3 && v->start >= start && v->end <= end) v->prot = prot;
    }
}
static void vma_remove_range(u64 cr3, u64 start, u64 end) {
    vma_split(cr3, start); vma_split(cr3, end);
    for (int i = 0; i < 1024; i++) { mmap_vma_t* v = &mmap_vmas[i];
        if (v->used && v->cr3 == cr3 && v->start >= start && v->end <= end) v->used = 0;
    }
}
int mmap_demand_fault(u64* pml4, u64 fault_addr, int error_code) {
    /* Already-present pages faulting here are protection faults, not
     * absence: never remap over a live page. */
    if (paging_virt_to_phys_for(pml4, fault_addr) != 0) return -1;
    mmap_vma_t* v = vma_lookup((u64)pml4, fault_addr);
    if (!v) return -1;
    int need = (error_code & 0x10) ? 4 : ((error_code & 0x2) ? 2 : 1);
    if (!(v->prot & (u32)need)) return -1;
    u64 phys = (u64)pmm_alloc_page();
    if (!phys) return -1;
    u64 fl = PAGE_PRESENT | PAGE_USER | PAGE_ZRAMABLE;
    if (v->prot & 2) fl |= PAGE_WRITABLE;
    if (!(v->prot & 4)) fl |= PAGE_NX;
    if (paging_map_for_process(pml4, phys, fault_addr & ~0xFFFULL, fl) != 0) { pmm_free_page((void*)phys); return -1; }
    return 0;
}

static long sys_mmap(trap_frame_t* frame, long addr, long size, long prot, long flags, long fd, long offset) {
    (void)frame;
    process_t *p = sched_current();
    if (!p) return -1;
    if (size <= 0) return -22;

    u64 pages = ((u64)size + 4095) / 4096;
    u64 virt;
    if (flags & MAP_FIXED) {
        virt = (u64)addr & ~0xFFFULL;
        if (virt == 0) return -22;
    } else {
        virt = p->mmap_end;
        if (addr) {
            u64 hint = (u64)addr & ~0xFFFULL;
            /* A hint is advisory: only take it when it lies in the mmap
             * region and the range is free, like Linux. */
            { u64 je = 0;
              if (hint >= MMAP_BASE && hint + pages*4096 < 0x0000800000000000ULL &&
                  paging_range_free((u64*)p->cr3, hint, pages) &&
                  !vma_range_conflict((u64)p->cr3, hint, hint + pages * 4096, &je)) virt = hint; }
        }
        /* Never hand out an address range that is mapped or reserved
         * by a demand VMA (not-present reservations are invisible to
         * paging_range_free and would alias on later faults). */
        for (;;) {
            u64 je = 0;
            if (vma_range_conflict((u64)p->cr3, virt, virt + pages * 4096, &je)) { virt = je; continue; }
            if (paging_range_free((u64*)p->cr3, virt, pages)) break;
            virt += 0x1000;
        }
    }

    if (fd >= 0 && fd < MAX_FDS && p->fds[fd].used && p->fds[fd].type == FD_TYPE_DMABUF) {
        u64 gpaddr = 0, gvaddr = 0, gsize = 0; u32 gpitch = 0;
        if (gem_lookup((u32)p->fds[fd].pos, &gpaddr, &gvaddr, &gpitch, &gsize) != 0) return -1;
        if ((u64)offset >= gsize) return -22;
        u64* pml4 = (u64*)p->cr3;
        u64 old_cr3; __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
        if (old_cr3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
        for (u64 i = 0; i < pages; i++)
            paging_map_for_process(pml4, gpaddr + (u64)offset + i * 4096, virt + i * 4096, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX);
        if (old_cr3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
        if (!(flags & MAP_FIXED) && virt + pages * 4096 > p->mmap_end) p->mmap_end = virt + pages * 4096;
        return (long)virt;
    }
    if (fd >= 0 && fd < MAX_FDS && p->fds[fd].used && p->fds[fd].type == FD_TYPE_DRM) {
        u64 phys = drm_mmap_fb(offset, size);
        if (phys == 0) {
            /* fb0 fallback: allow mmap by fd node private offset 0 */
            vfs_node_t* vn = p->fds[fd].data.vnode;
            if (vn && devfs_is_fb0_node(vn)) { extern drm_device_t drm_dev; phys = drm_dev.primary_fb.paddr; }
        }
        if (phys == 0) return -1;
        u64* pml4 = (u64*)p->cr3;
        u64 old_cr3; __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
        if (old_cr3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
        /* GPU-visible memory: never hand it to zram reclaim. */
        for (u64 i = 0; i < pages; i++)
            paging_map_for_process(pml4, phys + i * 4096, virt + i * 4096, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX);
        if (old_cr3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
        if (!(flags & MAP_FIXED) && virt + pages * 4096 > p->mmap_end) p->mmap_end = virt + pages * 4096;
        return (long)virt;
    }

    if ((flags & MAP_ANONYMOUS) && !(flags & MAP_SHARED) && vma_find_free() >= 0 &&
        (prot == 0 || pages >= 256)) {
        paging_unmap_range((u64*)p->cr3, virt, pages);
        vma_remove_range((u64)p->cr3, virt, virt + pages * 4096);
        vma_add((u64)p->cr3, virt, virt + pages * 4096, (u32)prot);
        if (!(flags & MAP_FIXED) && virt + pages * 4096 > p->mmap_end) p->mmap_end = virt + pages * 4096;
        return (long)virt;
    }

    u64* pml4 = (u64*)p->cr3;
    /* DEBUG (temporary): MAP_SHARED file-mapping outcome counters */
    u64 dbg_shared_ok = 0, dbg_shared_sp0 = 0, dbg_fallback = 0, dbg_capacity = 0;
    int dbg_any_shared = 0;
    /* Release any replaced range in ONE batched CR3 window. The old
     * per-page paging_unmap_for_process entered/exited kcr3 (2 CR3
     * writes + TLB flushes) for every page: a 1 GiB reservation cost
     * 262144 rounds and took minutes under emulation. */
    paging_unmap_range(pml4, virt, pages);
    {
        const u64 CHUNK = 1024;
        u64* physbuf = kmalloc(CHUNK * 8);
        if (!physbuf) return -12;
        u64 done_pages = 0;
        u64 fail_at = 0;
        int failed = 0; /* 1 = alloc fail, 2 = map fail */
        while (done_pages < pages && !failed) {
            u64 chunk = pages - done_pages < CHUNK ? pages - done_pages : CHUNK;
            for (u64 j = 0; j < chunk; j++) physbuf[j] = (u64)-1;
            u64 kold = kcr3_enter();
            for (u64 j = 0; j < chunk; j++) {
                u64 i = done_pages + j;
                /* MAP_SHARED file mapping: map the file's own pages so every
                 * process mapping the same file sees the same memory (Wayland
                 * shm buffers, etc.).  The ramfs backing store is stable as
                 * long as the file is not reallocated (ftruncate once, then
                 * write through the mapping). */
                if (!(flags & MAP_ANONYMOUS) && (flags & MAP_SHARED) &&
                    fd >= 0 && fd < MAX_FDS && p->fds[fd].used && p->fds[fd].data.vnode) {
                    vfs_node_t* svn = p->fds[fd].data.vnode;
                    u64 sfoff = (u64)offset + i * 4096;
                    dbg_any_shared = 1; dbg_capacity = svn->capacity;
                    if (svn->data && sfoff < svn->capacity) {
                        u64 sp = paging_virt_to_phys_for(pml4, ((u64)svn->data + sfoff) & ~0xFFFULL);
                        if (sp) {
                            u64 spf = PAGE_PRESENT | PAGE_USER | PAGE_WRITABLE;
                            if (!(prot & PROT_EXEC)) spf |= PAGE_NX;
                            if (paging_map_for_process(pml4, sp, virt + i * 4096, spf) == 0) { dbg_shared_ok++; continue; }
                        } else dbg_shared_sp0++;
                    }
                }
                dbg_fallback++;
                u64 phys = (u64)pmm_alloc_page();
                if (!phys) { failed = 1; fail_at = i; break; }
                u64 p_flags = PAGE_PRESENT | PAGE_USER;
                if (prot & PROT_WRITE) p_flags |= PAGE_WRITABLE;
                if (!(prot & PROT_EXEC)) p_flags |= PAGE_NX;
                if (flags & MAP_ANONYMOUS) p_flags |= PAGE_ZRAMABLE;
                if (paging_map_for_process(pml4, phys, virt + i * 4096, p_flags) != 0) {
                    pmm_free_page((void*)phys);
                    failed = 2; fail_at = i; break;
                }
                physbuf[j] = phys;
            }
            if (!failed) {
                for (u64 j = 0; j < chunk; j++) if (physbuf[j] != (u64)-1) memset((void*)physbuf[j], 0, 4096);
            }
            kcr3_exit(kold);
            if (failed) break;
            if (!(flags & MAP_ANONYMOUS) && fd >= 0 && fd < MAX_FDS && p->fds[fd].used && p->fds[fd].data.vnode) {
                u64 oc3; __asm__ volatile("mov %%cr3, %0" : "=r"(oc3));
                if (oc3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
                vfs_node_t* vn = p->fds[fd].data.vnode;
                for (u64 j = 0; j < chunk; j++) {
                    if (physbuf[j] == (u64)-1) continue;
                    u64 i = done_pages + j;
                    u64 foff = (u64)offset + i * 4096;
                    u32 to_read = 4096;
                    if ((u64)size < i*4096 + 4096) to_read = (u32)((u64)size - i*4096);
                    vfs_read(vn, (u8*)(virt + i * 4096), to_read, foff);
                }
                if (oc3 != p->cr3) __asm__ volatile("mov %0, %%cr3" : : "r"(oc3) : "memory");
            }
            done_pages += chunk;
        }
        kfree(physbuf);
        if (failed) {
            if (failed == 1) print("[mmap: no pages]\n");
            paging_unmap_range(pml4, virt, fail_at);
            return -12;
        }
    }

    if (!(flags & MAP_FIXED) && virt + pages * 4096 > p->mmap_end) p->mmap_end = virt + pages * 4096;
    if ((flags & MAP_ANONYMOUS) && pages >= 256) {
        vma_remove_range((u64)p->cr3, virt, virt + pages * 4096);
        vma_add((u64)p->cr3, virt, virt + pages * 4096, (u32)prot);
    }
    (void)dbg_shared_ok; (void)dbg_shared_sp0; (void)dbg_fallback; (void)dbg_capacity; (void)dbg_any_shared; /* counters retained, print removed (serial flood slowed guest) */
    return (long)virt;
}

static long sys_munmap(trap_frame_t* frame, long addr, long size, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p) return -1;
    u64 v = (u64)addr & ~0xFFFULL;
    u64 pages = ((u64)size + 4095) / 4096;
    if (v >= 0x40000000ULL && v + pages*4096 <= 0x0000800000000000ULL) {
        paging_free_user_range((u64*)p->cr3, v, pages);
        vma_remove_range((u64)p->cr3, v, v + pages * 4096);
        if (v + pages*4096 == p->heap_end && v >= p->heap_start) p->heap_end = v;
    }
    return 0;
}

#define MREMAP_MAYMOVE 1
#define MREMAP_FIXED 2

/* Raw PTE of a user VA in an arbitrary address space (0 if not present).
 * Tables are reached phys-as-VA, so the walk runs under kernel CR3. */
static u64 mremap_pte_of(u64* pml4, u64 va) {
    u64 pe = 0;
    if (!pml4) return 0;
    u64 kold = kcr3_enter();
    if (pml4[(va >> 39) & 0x1FF] & 1) {
        u64* q = (u64*)(pml4[(va >> 39) & 0x1FF] & ~0xFFFULL);
        if (q[(va >> 30) & 0x1FF] & 1) {
            u64 rv = q[(va >> 30) & 0x1FF] & ~0xFFFULL;
            u64* r = (u64*)rv;
            if (r[(va >> 21) & 0x1FF] & 1) {
                u64 pdv = r[(va >> 21) & 0x1FF];
                if (pdv & 0x80) pe = pdv; /* 2 MiB huge page: flags live in the PD entry */
                else {
                    u64* t = (u64*)(pdv & ~0xFFFULL);
                    if (t[(va >> 12) & 0x1FF] & 1) pe = t[(va >> 12) & 0x1FF];
                }
            }
        }
    }
    kcr3_exit(kold);
    return pe;
}

static long sys_mremap(trap_frame_t* frame, long old_addr, long old_size, long new_size, long flags, long new_addr, long a6) {
    (void)frame; (void)a6;
    process_t* p = sched_current();
    if (!p) return -22;
    if (old_size <= 0 || new_size <= 0) return -22;
    if ((u64)old_addr & 0xFFFULL) return -22; /* EINVAL: old_address must be page-aligned */
    if (flags & ~(long)(MREMAP_MAYMOVE | MREMAP_FIXED)) return -22;
    if ((flags & MREMAP_FIXED) && !(flags & MREMAP_MAYMOVE)) return -22;
    u64 ov = (u64)old_addr;
    if (ov < USER_ADDR_MIN) return -22;
    u64 opg = ((u64)old_size + 4095) / 4096;
    u64 npg = ((u64)new_size + 4095) / 4096;
    u64* pml4 = (u64*)p->cr3;

    if (npg < opg) { /* shrink in place */
        paging_free_user_range(pml4, ov + npg * 4096, opg - npg);
        vma_remove_range((u64)p->cr3, ov + npg * 4096, ov + opg * 4096);
        return (long)ov;
    }
    if (npg == opg) return (long)ov;
    if (!(flags & MREMAP_MAYMOVE)) return -12; /* ENOMEM: cannot grow in place */

    /* Destination VA.  This MUST come from the mmap allocator space --
     * the old code mapped the copy at p->heap_end and advanced heap_end
     * past it, after which sys_brk(0) reported the copied range as heap
     * and glibc malloc allocated chunks inside it, corrupting live
     * pointers (deterministic CPython arena crash: DECREF on a malloc
     * chunk header).  heap_end/mmap_end bookkeeping now follows the
     * same rules as sys_mmap. */
    u64 nv = 0;
    if (flags & MREMAP_FIXED) {
        nv = (u64)new_addr & ~0xFFFULL;
        if (nv < USER_ADDR_MIN || nv + npg * 4096 > 0x0000800000000000ULL) return -22;
        if (nv < ov + opg * 4096 && ov < nv + npg * 4096) return -22; /* overlap: unsupported */
        paging_free_user_range(pml4, nv, npg); /* Linux unmaps the destination first */
        vma_remove_range((u64)p->cr3, nv, nv + npg * 4096);
    } else {
        nv = p->mmap_end;
        for (;;) {
            u64 je = 0;
            if (nv + npg * 4096 > 0x0000800000000000ULL) return -12;
            if (vma_range_conflict((u64)p->cr3, nv, nv + npg * 4096, &je)) { nv = je; continue; }
            if (paging_range_free(pml4, nv, npg)) break;
            nv += 0x1000;
        }
    }

    /* Protections for the new pages: preserve the old first page's flags
     * when present; else fall back to the demand VMA prot; else RW/NX.
     * (The old code forced NX on every grown page.) */
    u64 fl = PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX | PAGE_ZRAMABLE;
    u32 prot = 3; /* PROT_READ|PROT_WRITE */
    u64 opte = mremap_pte_of(pml4, ov);
    if (opte & 1) {
        fl = PAGE_PRESENT | PAGE_ZRAMABLE;
        prot = 1;
        if (opte & PAGE_WRITABLE) { fl |= PAGE_WRITABLE; prot |= 2; }
        if (opte & PAGE_USER) fl |= PAGE_USER;
        if (opte & PAGE_NX) fl |= PAGE_NX; else prot |= 4;
    } else {
        mmap_vma_t* ovma = vma_lookup((u64)p->cr3, ov);
        if (ovma) {
            fl = PAGE_PRESENT | PAGE_USER | PAGE_ZRAMABLE;
            prot = ovma->prot;
            if (prot & 2) fl |= PAGE_WRITABLE;
            if (!(prot & 4)) fl |= PAGE_NX;
        }
    }

    u8* kbuf = kmalloc(4096);
    if (!kbuf) return -12;
    for (u64 i = 0; i < npg; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys || paging_map_for_process(pml4, phys, nv + i * 4096, fl) != 0) {
            if (phys) pmm_free_page((void*)phys);
            paging_free_user_range(pml4, nv, npg);
            kfree(kbuf);
            return -12;
        }
    }
    memset(kbuf, 0, 4096);
    for (u64 i = 0; i < npg; i++) {
        if (copy_to_user((void*)(nv + i * 4096), kbuf, 4096) != 0) {
            paging_free_user_range(pml4, nv, npg);
            kfree(kbuf);
            return -14;
        }
    }
    /* Copy old contents, demand-loading each source page first (zram
     * slot, then demand VMA).  The old code memcpy'ed directly, which
     * faults on evicted/demand pages in syscall context. */
    u64 total = (u64)old_size < (u64)new_size ? (u64)old_size : (u64)new_size;
    for (u64 done = 0; done < total; ) {
        u64 pg = ov + done;
        if (paging_virt_to_phys_for(pml4, pg) == 0) {
            if (paging_zram_fault(pml4, pg) != 0 && mmap_demand_fault(pml4, pg, 0) != 0) {
                paging_free_user_range(pml4, nv, npg);
                kfree(kbuf);
                return -14;
            }
        }
        u64 chunk = 4096 - (done & 0xFFFULL);
        if (chunk > total - done) chunk = total - done;
        if (copy_from_user(kbuf, (void*)pg, chunk) != 0 ||
            copy_to_user((void*)(nv + done), kbuf, chunk) != 0) {
            paging_free_user_range(pml4, nv, npg);
            kfree(kbuf);
            return -14;
        }
        done += chunk;
    }
    kfree(kbuf);

    paging_free_user_range(pml4, ov, opg);
    vma_remove_range((u64)p->cr3, ov, ov + opg * 4096);
    vma_remove_range((u64)p->cr3, nv, nv + npg * 4096);
    vma_add((u64)p->cr3, nv, nv + npg * 4096, prot);
    if (!(flags & MREMAP_FIXED) && nv + npg * 4096 > p->mmap_end) p->mmap_end = nv + npg * 4096;
    return (long)nv;
}

static int resolve_applet(const char* cmd, char* out_path) {
    u8* data = NULL;
    u32 size = 0;
    if (vfs_read_entire("/bin/applets", &data, &size) != 0) return -1;

    char* p = (char*)data;
    char* end = p + size;
    int cmd_len = strlen(cmd);

    while (p < end) {
        char* line_start = p;
        while (p < end && *p != '\n') p++;

        char* c = line_start;
        while (c < p && (*c == ' ' || *c == '\t')) c++;
        if (c >= p) { if (p < end) p++; continue; }

        char* cmd_start = c;
        while (c < p && *c != ' ' && *c != '\t') c++;
        int cur_cmd_len = c - cmd_start;

        while (c < p && (*c == ' ' || *c == '\t')) c++;
        if (c >= p) { if (p < end) p++; continue; }

        char* bin_start = c;
        while (c < p && *c != ' ' && *c != '\t' && *c != '\r' && *c != '\n') c++;
        int bin_len = c - bin_start;

        if (cur_cmd_len == cmd_len && strncmp(cmd_start, cmd, cmd_len) == 0) {
            if (bin_len > 0 && bin_len < 200) {
                int has_slash = 0;
                for (int i = 0; i < bin_len; i++) {
                    if (bin_start[i] == '/') has_slash = 1;
                }

                if (has_slash) {
                    memcpy(out_path, bin_start, bin_len);
                    out_path[bin_len] = '\0';
                } else {
                    out_path[0] = '/';
                    out_path[1] = 'b';
                    out_path[2] = 'i';
                    out_path[3] = 'n';
                    out_path[4] = '/';
                    memcpy(out_path + 5, bin_start, bin_len);
                    out_path[5 + bin_len] = '\0';
                }
                kfree(data);
                return 0;
            }
        }
        if (p < end) p++;
    }
    kfree(data);
    return -1;
}

static long sys_exec(trap_frame_t* frame, long path, long argv_ptr, long envp_ptr, long a4, long a5, long a6) {
    (void)a4; (void)a5; (void)a6;
    __asm__ volatile("cli");

    process_t *p = sched_current();
    if (!p) return -1;


    if (!is_user_pointer((void*)path)) return -1;

    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) { print("[exec] path copy fail\n"); return -1; }

    char (*argv_buf)[256] = kmalloc(64 * 256);
    if (!argv_buf) { print("[exec] argv kmalloc fail\n"); return -1; }

    int argc = 0;
    if (argv_ptr && is_user_pointer((void*)argv_ptr)) {
        for (int i = 0; i < 63; i++) {
            u64 str_ptr;
            if (copy_from_user(&str_ptr, (void*)((char*)argv_ptr + i * 8), 8) != 0) break;
            if (str_ptr == 0) break;
            if (!is_user_pointer((void*)str_ptr)) break;
            if (copy_string_from_user(argv_buf[argc], (const char*)str_ptr, 255) != 0) break;
            argc++;
        }
    }

    if (argc == 0) {
        const char* name = path_buf;
        const char* slash = strrchr(path_buf, '/');
        if (slash) name = slash + 1;
        strncpy(argv_buf[0], name, 255);
        argv_buf[0][255] = '\0';
        argc = 1;
    }

    char (*envp_buf)[256] = kmalloc(64 * 256);
    if (!envp_buf) { print("[exec] envp kmalloc fail\n"); kfree(argv_buf); return -1; }
    int envc = 0;
    if (envp_ptr && is_user_pointer((void*)envp_ptr)) {
        for (int i = 0; i < 63; i++) {
            u64 str_ptr;
            if (copy_from_user(&str_ptr, (void*)((char*)envp_ptr + i * 8), 8) != 0) break;
            if (str_ptr == 0) break;
            if (!is_user_pointer((void*)str_ptr)) break;
            if (copy_string_from_user(envp_buf[envc], (const char*)str_ptr, 255) != 0) break;
            envc++;
        }
    }

    u8 *elf_data = NULL;
    u32 elf_size = 0;
    char resolved_path[256];
    strncpy(resolved_path, path_buf, 255);
    resolved_path[255] = '\0';

    extern int vfs_readlink(const char*, char*, u32);
    for (int depth = 0; depth < 8; depth++) {
        char link_target[256];
        int res = vfs_readlink(resolved_path, link_target, 255);
        if (res <= 0) break;
        link_target[255] = '\0';

        if (link_target[0] == '/') {
            strncpy(resolved_path, link_target, 255);
            resolved_path[255] = '\0';
        } else {
            char dir[256];
            strncpy(dir, resolved_path, 255);
            dir[255] = '\0';

            char* slash = strrchr(dir, '/');
            if (slash && slash != dir) {
                *slash = '\0';
            } else if (slash == dir) {
                dir[1] = '\0';
            } else {
                strcpy(dir, "/");
            }

            char tmp[512];
            if (strcmp(dir, "/") == 0) {
                strcpy(tmp, "/");
                strcat(tmp, link_target);
            } else {
                strcpy(tmp, dir);
                strcat(tmp, "/");
                strcat(tmp, link_target);
            }

            strncpy(resolved_path, tmp, 255);
            resolved_path[255] = '\0';
        }
    }

    char exe_resolved[256]; exe_resolved[0] = 0;
    if (vfs_read_entire(resolved_path, &elf_data, &elf_size) != 0) {
        extern int get_module_data(const char* name, u8** buf, u32* size);
        const char* mod_name = strrchr(resolved_path, '/');
        if (mod_name) mod_name++;
        else mod_name = resolved_path;

        if (get_module_data(mod_name, &elf_data, &elf_size) != 0) {
            kfree(envp_buf);
            kfree(argv_buf);
            return -2;
        }
        snprintf(exe_resolved, sizeof(exe_resolved), "/bin/%s", mod_name);
    } else {
        strncpy(exe_resolved, resolved_path, sizeof(exe_resolved) - 1);
        exe_resolved[sizeof(exe_resolved) - 1] = 0;
    }
    {
        const char* bname = strrchr(resolved_path, '/'); bname = bname ? bname + 1 : resolved_path;
        strncpy(p->name, bname, 15); p->name[15]=0;
    }

    u64* new_pml4 = create_address_space();
    if (!new_pml4) { print("[exec] create_address_space fail\n");
        kfree(elf_data);
        kfree(envp_buf);
        kfree(argv_buf);
        return -1;
    }

    char interp_path[256]; interp_path[0]=0;
    int has_interp = (elf_get_interp(elf_data, elf_size, interp_path, sizeof(interp_path)) == 0);
    u64 max_vaddr = 0;
    elf_tls_info_t tls = {0};
    u64 entry = elf_load(elf_data, elf_size, new_pml4, &max_vaddr, &tls);
    
    { u64 va=0x403000ULL; u64*pp=(u64*)((u64)new_pml4&~0xFFFULL); u64 pe=0;
      if(pp[(va>>39)&0x1FF]&1){u64*q=(u64*)(pp[(va>>39)&0x1FF]&~0xFFFULL); if(q[(va>>30)&0x1FF]&1){u64*r=(u64*)(q[(va>>30)&0x1FF]&~0xFFFULL); if(r[(va>>21)&0x1FF]&1&&!(r[(va>>21)&0x1FF]&0x80)){u64*t=(u64*)(r[(va>>21)&0x1FF]&~0xFFFULL); pe=t[(va>>12)&0x1FF];}}}
      if(pe&1) {  }
    }
    if (entry != 0 && !p->no_new_privs) {
        vfs_node_t* xn = vfs_resolve_path(resolved_path);
        if (xn) {
            if (xn->mode & 04000) { p->euid = xn->uid; p->suid = xn->uid; }
            if (xn->mode & 02000) { p->egid = xn->gid; p->sgid = xn->gid; }
        }
    }
    if (entry == 0) {
        print("[exec] elf_load entry==0 path="); print(resolved_path); print("\n");
        free_address_space(new_pml4);
        kfree(elf_data);
        kfree(envp_buf);
        kfree(argv_buf);
        return -1;
    }
    u64 interp_base = 0, interp_entry = 0;
    u8* interp_data = NULL; u32 interp_size = 0;
    if (has_interp) {
        if (vfs_read_entire(interp_path, &interp_data, &interp_size) != 0) {
            const char* iname = strrchr(interp_path,'/'); iname = iname?iname+1:interp_path;
            extern int get_module_data(const char* name, u8** buf, u32* size);
            int ok = get_module_data(iname, &interp_data, &interp_size);
            if (ok != 0 && strcmp(iname,"ld-linux-x86-64.so.2")==0) ok = get_module_data("ld-linux.so.2", &interp_data, &interp_size);
            if (ok != 0) {
                /* try /modules path */
                char mpath[256]; strcpy(mpath,"/modules/"); strcat(mpath, iname);
                ok = vfs_read_entire(mpath, &interp_data, &interp_size);
                if (ok != 0 && strcmp(iname,"ld-linux-x86-64.so.2")==0) ok = vfs_read_entire("/modules/ld-linux.so.2", &interp_data, &interp_size);
            }
            if (ok != 0) {
                print("[exec] interp missing: "); print(interp_path); print("\n");
                free_address_space(new_pml4); kfree(elf_data); kfree(envp_buf); kfree(argv_buf); return -1;
            }
        }
        /* load interp as ET_DYN at high user addr */
        u64 interp_max = 0;
        u64 interp_load_bias = 0x20000000ULL;
        elf_tls_info_t interp_tls = {0};
        interp_entry = elf_load_at(interp_data, interp_size, new_pml4, &interp_max, interp_load_bias, &interp_tls);
        if (interp_entry == 0) { print("[exec] interp entry==0\n");
            free_address_space(new_pml4); kfree(elf_data); kfree(interp_data); kfree(envp_buf); kfree(argv_buf); return -1;
        }
        {
            elf64_hdr_t* ih=(elf64_hdr_t*)interp_data; u64 imin=~0ULL;
            for(int ii=0;ii<ih->phnum;ii++){ elf64_phdr_t* iph=(elf64_phdr_t*)(interp_data+ih->phoff+ii*ih->phentsize); if(iph->type==PT_LOAD && iph->vaddr<imin) imin=iph->vaddr; }
            if(imin==~0ULL) imin=0;
            interp_base = (ih->type==ET_EXEC)?0:(interp_load_bias - (imin & ~0xFFFULL));
        }
        if (interp_max > max_vaddr) max_vaddr = interp_max;
        if (!tls.present && interp_tls.present) tls = interp_tls;
        kfree(interp_data);
        interp_data = NULL;
    }

    u64 user_stack_top = 0x0000004000000000ULL;
    u64 stack_pages = 256; /* 1MB initial stack - ld-linux needs space */
    u64 stack_bottom = user_stack_top - stack_pages * 4096;
    for (u64 i = 0; i < stack_pages; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys) {
            print("[exec] user stack pmm fail i="); printnum((u64)i); print("\n");
            free_address_space(new_pml4);
            kfree(elf_data);
            kfree(envp_buf);
            kfree(argv_buf);
            return -1;
        }
        { u64 kold = kcr3_enter(); memset((void*)phys, 0, 4096); kcr3_exit(kold); }
        u64 virt = stack_bottom + i * 4096;
        if (paging_map_for_process(new_pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER | PAGE_NX) != 0) {
            print("[exec] stack map fail i="); printnum((u64)i); print("\n");
            pmm_free_page((void*)phys);
            free_address_space(new_pml4);
            kfree(elf_data);
            kfree(envp_buf);
            kfree(argv_buf);
            return -1;
        }
    }

    u64 guard_phys = (u64)pmm_alloc_page();
    if (guard_phys) {
        memset((void*)guard_phys, 0, 4096);
        paging_map_for_process(new_pml4, guard_phys, stack_bottom - 4096, PAGE_PRESENT | PAGE_USER | PAGE_NX);
    }

    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(new_pml4) : "memory");

    u64 rsp = user_stack_top;
    rsp &= ~0xFULL;

    /* For static executables with PT_TLS, provide a minimal TCB.
     * For dynamically linked executables, ld-linux sets up TLS itself. */
    u64 tls_tcb = 0;
    if (!has_interp && tls.present && tls.memsz > 0) {
        u64 talign = tls.align ? tls.align : 16;
        if (talign < 16) talign = 16;
        u64 tls_data_size = (tls.memsz + talign - 1) & ~(talign - 1);
        u64 tls_block = tls_data_size + 0x200;
        tls_block = (tls_block + 15) & ~0xFULL;
        rsp -= tls_block;
        rsp &= ~0xFULL;
        memset((void*)rsp, 0, tls_block);
        if (tls.filesz > 0 && tls.vaddr) {
            u64 src = tls.vaddr;
            for (u64 off = 0; off < tls.filesz; off += 4096) {
                u64 sp = paging_virt_to_phys_for(new_pml4, src + off);
                if (!sp) break;
                u64 chunk = tls.filesz - off;
                if (chunk > 4096) chunk = 4096;
                memcpy((void*)(rsp + off), (void*)sp, (u32)chunk);
            }
        }
        tls_tcb = rsp + tls_data_size;
        *(u64*)tls_tcb = tls_tcb;
        /* Placeholder; filled with AT_RANDOM-derived values below. */
        *(u64*)(tls_tcb + 0x28) = 0;
        *(u64*)(tls_tcb + 0x30) = 0;
    }

    u64 argv_ptrs[64];
    for (int i = 0; i < argc; i++) {
        u64 len = strlen(argv_buf[i]) + 1;
        rsp -= len;
        rsp &= ~0xFULL;
        memcpy((void*)rsp, argv_buf[i], len);
        argv_ptrs[i] = rsp;
    }

    static u64 rand_seed = 0xA5A5F00D12345678ULL;
    u8 random_bytes[16];
    for (int ri=0; ri<16; ri++) { rand_seed = rand_seed*6364136223846793005ULL + 1442695040888963407ULL; random_bytes[ri] = (u8)(rand_seed>>33); }

    rsp -= 16;
    rsp &= ~0xFULL;
    memcpy((void*)rsp, random_bytes, 16);
    u64 at_random_ptr = rsp;
    if (tls_tcb) {
        u64 canary = 0; memcpy(&canary, random_bytes, 8);
        u64 guard = 0; memcpy(&guard, random_bytes+8, 8);
        /* x86_64 glibc pointer guard is used as-is by pointer mangling. */
        *(u64*)(tls_tcb + 0x28) = canary;
        *(u64*)(tls_tcb + 0x30) = guard;
    }

    u64 auxv[32]; int ai=0;
    /* AT_PAGESZ */ auxv[ai++]=6; auxv[ai++]=4096;
    /* AT_PHDR */   elf64_hdr_t *eh=(elf64_hdr_t*)elf_data;
    u64 main_base = (eh->type == ET_DYN) ? (entry - eh->entry) : 0;
    u64 phdr_addr=0;
    for(int pi=0;pi<eh->phnum;pi++){ elf64_phdr_t *ph=(elf64_phdr_t*)(elf_data+eh->phoff+pi*eh->phentsize);
        if(ph->type==PT_PHDR){ phdr_addr = main_base + ph->vaddr; break; }
    }
    if(!phdr_addr){
        for(int pi=0;pi<eh->phnum;pi++){ elf64_phdr_t *ph=(elf64_phdr_t*)(elf_data+eh->phoff+pi*eh->phentsize);
            if(ph->type==PT_LOAD && eh->phoff >= ph->offset && eh->phoff < ph->offset+ph->filesz){ phdr_addr = main_base + ph->vaddr + (eh->phoff-ph->offset); break; }
        }
    }
    auxv[ai++]=3; auxv[ai++]=phdr_addr;
    auxv[ai++]=4; auxv[ai++]=eh->phentsize;
    auxv[ai++]=5; auxv[ai++]=eh->phnum;
    auxv[ai++]=9; auxv[ai++]=entry;
    auxv[ai++]=7; auxv[ai++]=interp_base; /* AT_BASE */
    auxv[ai++]=23; auxv[ai++]=0; /* AT_SECURE */
    auxv[ai++]=11; auxv[ai++]=0; /* AT_UID */
    auxv[ai++]=12; auxv[ai++]=0; /* AT_EUID */
    auxv[ai++]=13; auxv[ai++]=0; /* AT_GID */
    auxv[ai++]=14; auxv[ai++]=0; /* AT_EGID */
    auxv[ai++]=17; auxv[ai++]=100; /* AT_CLKTCK */
    auxv[ai++]=31; auxv[ai++]=argv_ptrs[0]; /* AT_EXECFN */
    auxv[ai++]=25; auxv[ai++]=at_random_ptr;
    auxv[ai++]=0; auxv[ai++]=0;

    u64 envp_ptrs[64];
    for (int i = 0; i < envc; i++) {
        u64 len = strlen(envp_buf[i]) + 1;
        rsp -= len;
        rsp &= ~0xFULL;
        memcpy((void*)rsp, envp_buf[i], len);
        envp_ptrs[i] = rsp;
    }

    u64 args_area = ((u64)argc + (u64)envc + 3) * 8 + (u64)ai*8;
    rsp -= args_area;
    rsp &= ~0xFULL;

    *(u64*)rsp = (u64)argc;

    u64 argv_base = rsp + 8;
    for (int i = 0; i < argc; i++) {
        *(u64*)(argv_base + (u64)i * 8) = argv_ptrs[i];
    }
    *(u64*)(argv_base + (u64)argc * 8) = 0;

    u64 envp_base = argv_base + ((u64)argc + 1) * 8;
    for (int i = 0; i < envc; i++) {
        *(u64*)(envp_base + (u64)i * 8) = envp_ptrs[i];
    }
    *(u64*)(envp_base + (u64)envc * 8) = 0;

    u64 auxv_base = envp_base + ((u64)envc + 1) * 8;
    memcpy((void*)auxv_base, auxv, (u64)ai*8);

    p->cr3 = (u64)new_pml4;
    {
        char joined[512];
        if (exe_resolved[0]) { strncpy(joined, exe_resolved, sizeof(joined) - 1); joined[sizeof(joined) - 1] = 0; }
        else if (path_buf[0] == '/') { strncpy(joined, path_buf, sizeof(joined) - 1); joined[sizeof(joined) - 1] = 0; }
        else { const char* cd = fs_get_current_dir(); snprintf(joined, sizeof(joined), "%s/%s", cd, path_buf); }
        /* canonicalize: collapse "//", "/./", "/x/../" */
        char norm[512]; int ni = 0;
        norm[ni++] = '/';
        int i = 0;
        while (joined[i]) {
            while (joined[i] == '/') i++;
            if (!joined[i]) break;
            int start = i;
            while (joined[i] && joined[i] != '/') i++;
            int clen = i - start;
            if (clen == 1 && joined[start] == '.') continue;
            if (clen == 2 && joined[start] == '.' && joined[start + 1] == '.') {
                while (ni > 1 && norm[ni - 1] != '/') ni--;
                if (ni > 1) ni--;
                continue;
            }
            for (int k = start; k < i; k++) norm[ni++] = joined[k];
            if (joined[i] == '/') norm[ni++] = '/';
        }
        if (ni > 1 && norm[ni - 1] == '/') ni--;
        norm[ni] = 0;
        strncpy(p->exe_path, norm, 255);
        p->exe_path[255] = 0;
    }
    vma_clear_cr3(old_cr3);
    sched_cr3_hold((u64)new_pml4);
    sched_vfork_done(old_cr3);
    __asm__ volatile("mov %0, %%cr3" : : "r"(new_pml4) : "memory");
    u64 target_rip = has_interp ? interp_entry : entry;
    p->user_rip = target_rip;
    p->user_rsp = rsp;
    p->heap_start = (max_vaddr + 4095) & ~4095ULL;
    p->heap_end = p->heap_start;
    p->fs_base = tls_tcb;
    p->gs_base = 0;
    {
        u32 fsl = (u32)p->fs_base, fsh = (u32)(p->fs_base >> 32);
        u32 gsl = 0, gsh = 0;
        __asm__ volatile("wrmsr" : : "c"(0xC0000100), "a"(fsl), "d"(fsh));
        __asm__ volatile("wrmsr" : : "c"(0xC0000102), "a"(gsl), "d"(gsh));
    }

    frame->rax = 0;
    frame->rcx = target_rip;
    frame->r11 = 0x202;
    frame->user_rsp = rsp;
    frame->rdi = argc;
    frame->rsi = argv_base;
    frame->rdx = 0; /* x86-64 ABI: RDX is rtld_fini, envp is on the stack */
    frame->r10 = 0;
    frame->r8 = 0;
    frame->r9 = 0;
    frame->rbp = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;

    /* POSIX exec signal reset: pending cleared, caught handlers back to
     * SIG_DFL (ignored dispositions preserved), blocked mask cleared.
     * Without the mask clear, a SIGINT blocked by an ancestor (shells
     * block around fork) stays blocked in every exec'd program and
     * Ctrl-C is silently swallowed. */
    p->pending_signal = 0;
    p->sig_mask = 0;
    for (int sgi = 1; sgi < 32; sgi++) {
        if (p->sig_disp[sgi] != 1) { p->sig_disp[sgi] = 0; p->sig_handlers[sgi] = 0; }
    }

    /* Close-on-exec: only now that the new image has loaded successfully
     * (a failed exec must leave the fd table untouched).  Without this,
     * pipe2(O_CLOEXEC)/accept4(SOCK_CLOEXEC) fds leak into the exec'd
     * program and can hold pipes/sockets open past their lifetime. */
    for (int cfd = 0; cfd < MAX_FDS; cfd++) {
        if (p->fds[cfd].used && (p->fds[cfd].flags & O_CLOEXEC))
            sys_close(frame, cfd, 0, 0, 0, 0, 0);
    }

    kfree(envp_buf);
    kfree(argv_buf);

    if (old_cr3 != (u64)new_pml4) {
        sched_cr3_drop(old_cr3);
    }
    { extern u64 g_watch_phys; u64 va=entry&~0xFFFULL; u64*pp=(u64*)((u64)new_pml4&~0xFFFULL); u64 pe=0;
      if(pp[(va>>39)&0x1FF]&1){u64*q=(u64*)(pp[(va>>39)&0x1FF]&~0xFFFULL); if(q[(va>>30)&0x1FF]&1){u64*r=(u64*)(q[(va>>30)&0x1FF]&~0xFFFULL); if(r[(va>>21)&0x1FF]&1&&!(r[(va>>21)&0x1FF]&0x80)){u64*t=(u64*)(r[(va>>21)&0x1FF]&~0xFFFULL); pe=t[(va>>12)&0x1FF];}}}
      (void)pe; }
    kfree(elf_data);
    return 0;
}

static long sys_waitpid(trap_frame_t* frame, long pid, long status, long options, long rusage, long a5, long a6) {
    (void)frame; (void)rusage; (void)a5; (void)a6;
    int st = 0;
    int r = sched_waitpid((int)pid, &st, (int)options);
    if (r > 0 && status && is_user_pointer((void*)status)) {
        int wst = ((st & 0xff) << 8); /* normal exit */
        copy_to_user((void*)status, &wst, sizeof(wst));
    }
    return r;
}

static long sys_kill(trap_frame_t* frame, long pid, long sig, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_kill_signal((int)pid, (int)sig);
}

static long sys_lseek(trap_frame_t* frame, long fd, long offset, long whence, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9; /* EBADF */
    if (p->fds[fd].type != 0) return -29; /* ESPIPE: not seekable */
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -9;
    switch (whence) {
        case 0: p->fds[fd].pos = offset; break;
        case 1: p->fds[fd].pos += offset; break;
        case 2: p->fds[fd].pos = node->size + offset; break;
        default: return -22; /* EINVAL */
    }
    return p->fds[fd].pos;
}

static long sys_access(trap_frame_t* frame, long path, long mode, long a3, long a4, long a5, long a6) {
    (void)frame; (void)mode; (void)a3; (void)a4; (void)a5; (void)a6;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -14;
    extern vfs_node_t* vfs_open(const char*, int, int);
    extern int vfs_close(vfs_node_t*);
    vfs_node_t* node = vfs_open(path_buf, 0, 0);
    if (!node) return -2;  /* ENOENT */
    vfs_close(node);
    /* Single-user root: permission checks always pass. */
    return 0;
}

/* libdrm classifies DRM nodes by S_IFCHR + st_rdev (226:0 primary,
 * 226:128 render); without this drmGetDevices2 finds no devices and
 * Mesa's wayland dri2 screen creation fails (fd -1). */
static void stat_fix_drm(vfs_node_t* node, struct linux_stat* st) {
    extern int devfs_is_drm_node(const vfs_node_t*);
    if (!node || !devfs_is_drm_node(node)) return;
    u32 minor = (node->name[0] == 'r') ? 128 : 0;
    st->st_mode = 0020666;
    st->st_rdev = ((u64)226 << 8) | minor;
}

static long sys_stat(trap_frame_t* frame, long path, long statbuf, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path) || !is_user_pointer((void*)statbuf)) return -14;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -14;
    vfs_node_t* node = vfs_resolve_path(path_buf);
    if (!node) return -2;
    struct linux_stat st; memset(&st, 0, sizeof(st));
    u64 size; u32 mode; u8 is_dir;
    vfs_stat(node, &size, &mode, &is_dir);
    st.st_size = size;
    if (node->type == VFS_DIR) st.st_mode = 0040000 | (mode ? mode : 0755);
    else if (node->type == VFS_SYMLINK) st.st_mode = 0120777;
    else st.st_mode = 0100000 | (mode ? mode : 0644);
    st.st_nlink = 1; st.st_blksize = 4096; st.st_blocks = (size + 511) / 512;
    st.st_ino = (u64)node;
    stat_fix_drm(node, &st);
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -14;
    return 0;
}

static long sys_lstat(trap_frame_t* frame, long path, long statbuf, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path) || !is_user_pointer((void*)statbuf)) return -14;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -14;
    vfs_node_t* node = vfs_resolve_path_nofollow(path_buf);
    if (!node) return -2;
    struct linux_stat st; memset(&st, 0, sizeof(st));
    u64 size; u32 mode; u8 is_dir;
    vfs_stat(node, &size, &mode, &is_dir);
    st.st_size = size;
    if (node->type == VFS_DIR) st.st_mode = 0040000 | (mode ? mode : 0755);
    else if (node->type == VFS_SYMLINK) st.st_mode = 0120777;
    else st.st_mode = 0100000 | (mode ? mode : 0644);
    st.st_nlink = 1; st.st_blksize = 4096; st.st_blocks = (size + 511) / 512;
    st.st_ino = (u64)node;
    stat_fix_drm(node, &st);
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -14;
    return 0;
}

static long sys_fstat(trap_frame_t* frame, long fd, long statbuf, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS) return -9;
    /* Inherited stdio fds may be !used with a NULL vnode (kernel-spawned
     * console); report them as character devices like Linux /dev/null
     * stdio instead of EBADF (breaks CPython stream init). */
    if (!p->fds[fd].used && fd > 2) return -9;
    if (!is_user_pointer((void*)statbuf)) return -14;
    struct linux_stat st; memset(&st, 0, sizeof(st));
    if (p->fds[fd].used && p->fds[fd].type == FD_TYPE_FILE && p->fds[fd].data.vnode) {
        vfs_node_t* node = p->fds[fd].data.vnode;
        u64 size; u32 mode; u8 is_dir;
        vfs_stat(node, &size, &mode, &is_dir);
        st.st_size = size;
        if (node->type == VFS_DIR) st.st_mode = 0040000 | (mode ? mode : 0755);
        else if (node->type == VFS_SYMLINK) st.st_mode = 0120777;
        else st.st_mode = 0100000 | (mode ? mode : 0644);
        st.st_nlink = 1; st.st_blksize = 4096; st.st_blocks = (size + 511) / 512;
        st.st_ino = (u64)node;
    } else {
        st.st_mode = 0020600; /* chrdev/pipe-ish, good enough for stdio */
        st.st_nlink = 1;
        if (p->fds[fd].used && p->fds[fd].type == FD_TYPE_DRM && p->fds[fd].data.vnode)
            stat_fix_drm(p->fds[fd].data.vnode, &st);
    }
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -14;
    return 0;
}

static long sys_mkdir(trap_frame_t* frame, long path, long mode, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path)) return -1;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;
    return vfs_mkdir(path_buf, (u32)mode);
}

static long sys_rmdir(trap_frame_t* frame, long path, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path)) return -1;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;
    return vfs_rmdir(path_buf);
}

static long sys_unlink(trap_frame_t* frame, long path, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;
    return vfs_unlink(path_buf);
}

static long sys_rename(trap_frame_t* frame, long old, long new, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)old) || !is_user_pointer((void*)new)) return -1;
    char old_buf[256], new_buf[256];
    if (copy_string_from_user(old_buf, (const char*)old, 255) != 0) return -1;
    if (copy_string_from_user(new_buf, (const char*)new, 255) != 0) return -1;
    return vfs_rename(old_buf, new_buf);
}

static void normalize_path(const char* input, char* output, u32 out_size) {
    if (!input || !output || out_size == 0) return;

    char* tmp = kmalloc(1024);
    char (*parts)[256] = kmalloc(64 * 256);

    if (!tmp || !parts) {
        if (tmp) kfree(tmp);
        if (parts) kfree(parts);
        output[0] = '/';
        output[1] = '\0';
        return;
    }

    int part_count = 0;

    strncpy(tmp, input, 1024 - 1);
    tmp[1024 - 1] = '\0';

    char* p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;

        char* start = p;
        while (*p && *p != '/') p++;
        char saved = *p;
        *p = '\0';

        if (strcmp(start, "..") == 0) {
            if (part_count > 0) part_count--;
        } else if (strcmp(start, ".") != 0) {
            if (part_count < 64) {
                strncpy(parts[part_count], start, 255);
                parts[part_count][255] = '\0';
                part_count++;
            }
        }

        if (saved) *p = saved;
        else break;
        if (*p) p++;
    }

    if (part_count == 0) {
        output[0] = '/';
        output[1] = '\0';
    } else {
        u32 pos = 0;
        for (int i = 0; i < part_count; i++) {
            if (pos + 1 + strlen(parts[i]) >= out_size - 1) break;
            output[pos++] = '/';
            for (int j = 0; parts[i][j]; j++) {
                output[pos++] = parts[i][j];
            }
        }
        output[pos] = '\0';
    }

    kfree(parts);
    kfree(tmp);
}

static long sys_chroot(trap_frame_t* frame, long path, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path)) return -1;

    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;

    char abs_path[256];
    const char* resolved = vfs_absolute_path(path_buf, abs_path, sizeof(abs_path));
    if (!resolved) return -1;

    process_t *p = sched_current();
    char real_path[512];

    if (p && p->chroot_path[0] && strcmp(p->chroot_path, "/") != 0 && resolved[0] == '/') {
        if (strcmp(resolved, "/") == 0) {
            strncpy(real_path, p->chroot_path, sizeof(real_path) - 1);
        } else {
            snprintf(real_path, sizeof(real_path), "%s%s", p->chroot_path, resolved);
        }
    } else {
        strncpy(real_path, resolved, sizeof(real_path) - 1);
    }
    real_path[sizeof(real_path) - 1] = '\0';

    char normalized[256];
    normalize_path(real_path, normalized, sizeof(normalized));

    if (!vfs_isdir(normalized)) return -1;

    strncpy(p->chroot_path, normalized, 255);
    p->chroot_path[255] = '\0';

    fs_set_current_dir("/");
    return 0;
}

static long sys_chdir(trap_frame_t* frame, long path, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path)) return -1;

    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;

    char abs_path[256];
    const char* resolved = vfs_absolute_path(path_buf, abs_path, sizeof(abs_path));
    if (!resolved) return -1;

    char normalized[256];
    normalize_path(resolved, normalized, sizeof(normalized));

    if (!vfs_isdir(normalized)) return -1;

    void fs_set_current_dir(const char*);
    fs_set_current_dir(normalized);
    return 0;
}

static long sys_getcwd(trap_frame_t* frame, long buf, long size, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)buf)) return -1;

    const char* cwd = fs_get_current_dir();
    if (!cwd) cwd = "/";

    process_t *p = sched_current();
    const char* real_cwd = cwd;
    if (p && p->chroot_path[0] && strcmp(p->chroot_path, "/") != 0) {
        u32 chroot_len = strlen(p->chroot_path);
        if (strncmp(cwd, p->chroot_path, chroot_len) == 0) {
            real_cwd = cwd + chroot_len;
            if (real_cwd[0] == '\0') real_cwd = "/";
        } else {
            real_cwd = "/";
        }
    }

    unsigned long len = strlen(real_cwd) + 1;
    if (len > (unsigned long)size) return -34;
    if (copy_to_user((void*)buf, real_cwd, len) != 0) return -14;
    return (long)buf;
}

static long sys_getdents64(trap_frame_t* frame, long fd, long buf_ptr, long count, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != FD_TYPE_FILE) return -9;
    if (!is_user_pointer((void*)buf_ptr) || count <= 0 || count > 1048576) return -14;
    vfs_node_t* dir = p->fds[fd].data.vnode;
    if (!dir || dir->type != VFS_DIR) return -20; /* ENOTDIR */

    u32 max_entries = 256;
    vfs_dirent_t* kernel_entries = kmalloc(max_entries * sizeof(vfs_dirent_t));
    if (!kernel_entries) return -12;
    if (vfs_readdir(dir, kernel_entries, &max_entries) != 0) { kfree(kernel_entries); return -5; }

    /* synthesize . and .. at positions 0,1 */
    u32 total = max_entries + 2;
    u32 start = (u32)p->fds[fd].pos;
    if (start >= total) { kfree(kernel_entries); return 0; }

    u8* out_buf = kmalloc((u64)count);
    if (!out_buf) { kfree(kernel_entries); return -12; }
    u32 pos = 0;
    u32 cur = start;
    while (cur < total) {
        const char* name = NULL; u8 dtype = 0; char tmp[3];
        if (cur == 0) { tmp[0]='.'; tmp[1]=0; name=tmp; dtype=4; }
        else if (cur == 1) { tmp[0]='.'; tmp[1]='.'; tmp[2]=0; name=tmp; dtype=4; }
        else {
            vfs_dirent_t* e = &kernel_entries[cur-2];
            name = e->name;
            if (e->type == VFS_DIR) dtype = 4;
            else if (e->type == VFS_SYMLINK) dtype = 10;
            else if (e->type == VFS_BLOCK_DEVICE) dtype = 6;
            else dtype = 8;
        }
        u16 name_len = (u16)(strlen(name) + 1);
        u16 reclen = (u16)((sizeof(struct linux_dirent64) + name_len + 7) & ~7);
        if (pos + reclen > (u32)count) break;
        struct linux_dirent64* ent = (struct linux_dirent64*)(out_buf + pos);
        ent->d_ino = cur + 1;
        ent->d_off = (long)(cur + 1);
        ent->d_reclen = reclen;
        ent->d_type = dtype;
        memcpy(ent->d_name, name, name_len);
        pos += reclen;
        cur++;
    }
    if (pos == 0 && cur < total) { kfree(out_buf); kfree(kernel_entries); return -22; /* EINVAL buffer too small */ }
    if (copy_to_user((void*)buf_ptr, out_buf, pos) != 0) { kfree(out_buf); kfree(kernel_entries); return -14; }
    p->fds[fd].pos = cur;
    kfree(out_buf);
    kfree(kernel_entries);
    return pos;
}

static long sys_disk_list(trap_frame_t* frame, long disks_ptr, long max, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)disks_ptr)) return -1;

    udisk_scan();

    int count = 0;
    for (int i = 0; i < 4 && count < max; i++) {
        disk_info_t* d = udisk_get_info(i);
        if (d && d->present) {
            if (copy_to_user((void*)((char*)disks_ptr + count * sizeof(disk_info_t)), d, sizeof(disk_info_t)) != 0) {
                return -1;
            }
            count++;
        }
    }
    return count;
}

static int probe_fs_type(const char* dev, char* out, u32 outsz) {
    vfs_node_t* node = vfs_resolve_path(dev);
    if (!node || node->type != VFS_BLOCK_DEVICE) return -1;
    u8 sec[512];
    if (vfs_block_read(node, sec, 512, 0) != 512) return -1;
    /* FAT32: bytes 82-89 "FAT32   " and 510-511 55AA */
    if (sec[510]==0x55 && sec[511]==0xAA && sec[82]=='F' && sec[83]=='A' && sec[84]=='T' && sec[85]=='3' && sec[86]=='2') {
        strncpy(out, "fat32", outsz-1); out[outsz-1]=0; return 0;
    }
    /* UFS: magic at offset 0 in block 0? UFS_MAGIC is at sb.magic; try reading as u32 */
    u32 magic = *(u32*)sec;
    if (magic == 0x55544D53) { strncpy(out, "ufs", outsz-1); out[outsz-1]=0; return 0; } /* "UTMS" */
    /* ext4 superblock at 1024 */
    u8 sb[512];
    if (vfs_block_read(node, sb, 512, 1024) == 512) {
        u16 sig = *(u16*)(sb + 56);
        if (sig == 0xEF53) { strncpy(out, "ext4", outsz-1); out[outsz-1]=0; return 0; }
    }
    return -1;
}

static long sys_partition_mount(trap_frame_t* frame, long dev, long point, long fstype_arg, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)dev) || !is_user_pointer((void*)point)) return -1;

    char dev_buf[32], point_buf[256], fs_buf[32];
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    if (copy_string_from_user(point_buf, (const char*)point, 255) != 0) return -1;
    fs_buf[0] = 0;

    if (fstype_arg && is_user_pointer((void*)fstype_arg)) {
        if (copy_string_from_user(fs_buf, (const char*)fstype_arg, 31) != 0) fs_buf[0] = 0;
    }
    if (fs_buf[0] == 0 || strcmp(fs_buf, "auto") == 0) {
        if (probe_fs_type(dev_buf, fs_buf, sizeof(fs_buf)) != 0) strcpy(fs_buf, "ufs");
    }

    print("[mount] dev="); print(dev_buf); print(" fs="); print(fs_buf); print(" point="); print(point_buf); print("\n");
    if (vfs_mount_fs(fs_buf, dev_buf, point_buf) != 0) { print("[mount] vfs_mount_fs FAILED\n"); return -1; }
    print("[mount] OK\n");

    if (point_buf[0] == '/' && point_buf[1] == '\0') {
        void fs_set_current_dir(const char*);
        fs_set_current_dir("/");
    }

    return 0;
}

static long sys_partition_umount(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    char path_buf[256];
    if (a1 && is_user_pointer((void*)a1) && copy_string_from_user(path_buf, (const char*)a1, 255) == 0 && path_buf[0]) {
        return vfs_unmount(path_buf);
    }
    return -22; /* EINVAL: no-arg umount used to silently unmount "/" */
}

/* Standard mount(2)/umount2(2) (Linux syscall 165/166) over the
 * partition_mount machinery, so plain Linux binaries (CRinit,
 * util-linux mount, busybox mount) mount exactly as on Linux.
 * Per-mount flags beyond the operation selectors are accepted and
 * ignored for now (MS_RDONLY mounts RW; nosuid/nodev/noexec/atime
 * not enforced). Bind/move/remount/propagation -> EINVAL. */
#define UTMS_MS_REMOUNT 32UL
#define UTMS_MS_BIND    4096UL
#define UTMS_MS_MOVE    8192UL
#define UTMS_MS_REC     16384UL
#define UTMS_MS_PRIVATE (1UL << 18)
#define UTMS_MS_SHARED  (1UL << 20)
#define UTMS_MS_SLAVE   (1UL << 19)
static long sys_mount(trap_frame_t* frame, long source, long target, long fstype, long flags, long data, long a6) {
    (void)data; (void)a6;
    if (!is_user_pointer((void*)source) || !is_user_pointer((void*)target)) return -14; /* EFAULT */
    if (fstype && !is_user_pointer((void*)fstype)) return -14;
    process_t* p = sched_current();
    if (p && p->euid != 0) return -1; /* EPERM */
    unsigned long fl = (unsigned long)flags;
    if (fl & (UTMS_MS_REMOUNT | UTMS_MS_MOVE | UTMS_MS_BIND | UTMS_MS_REC |
             UTMS_MS_PRIVATE | UTMS_MS_SHARED | UTMS_MS_SLAVE)) return -22; /* EINVAL: unsupported op */
    char tb[256];
    if (copy_string_from_user(tb, (const char*)target, 255) != 0) return -14;
    if (tb[0] == '/' && !vfs_resolve_path(tb)) return -2; /* ENOENT: target missing */
    long r = sys_partition_mount(frame, source, target, fstype, 0, 0, 0);
    return r == 0 ? 0 : -19; /* ENODEV: unknown fs type / device / mount failure */
}
static long sys_umount2(trap_frame_t* frame, long target, long flags, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)target)) return -14; /* EFAULT */
    if (flags & ~7L) return -22; /* EINVAL: MNT_FORCE|MNT_DETACH|UMOUNT_NOFOLLOW */
    process_t* p = sched_current();
    if (p && p->euid != 0) return -1; /* EPERM */
    char tb[256];
    if (copy_string_from_user(tb, (const char*)target, 255) != 0) return -14;
    int r = vfs_unmount(tb);
    return r == 0 ? 0 : -22; /* EINVAL: not mounted */
}

/* SOCK_NONBLOCK/SOCK_CLOEXEC ride in the socket type word (Linux). */
#define UTMS_SOCK_FLAG_BITS 0x800
#define UTMS_SOCK_CLOEXEC_BITS 0x80000
static long sys_socket(trap_frame_t* frame, long domain, long type, long protocol, long a4, long a5, long a6) {
    (void)frame; (void)protocol; (void)a4; (void)a5; (void)a6;
    if (domain == 1) return unix_socket_create_flags((int)type);
    return -97;
}

static long sys_socketpair(trap_frame_t* frame, long domain, long type, long protocol, long sv, long a5, long a6) {
    (void)frame; (void)protocol; (void)a5; (void)a6;
    if (domain != 1) return -97;
    if (!is_user_pointer((void*)sv)) return -14;
    int kfds[2]={-1,-1};
    int r = unix_socketpair_flags(kfds, (int)type & (UTMS_SOCK_FLAG_BITS | UTMS_SOCK_CLOEXEC_BITS));
    if (r < 0) return r;
    if (copy_to_user((void*)sv, kfds, sizeof(kfds)) != 0) return -14;
    return 0;
}

static long sys_connect(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        struct { u16 fam; char path[108]; } un;
        memset(&un, 0, sizeof(un));
        /* Honor addrlen: libxcb passes a short sockaddr (path length only);
         * copying the full 110 bytes can cross into an unmapped page. */
        u64 n = (u64)addrlen;
        if (n == 0 || n > sizeof(un)) n = sizeof(un);
        if (copy_from_user(&un, (void*)addr, n) != 0) return -1;
        un.path[sizeof(un.path) - 1] = 0;
        return unix_connect(fd, un.path);
    }
    return -1;
}

static long sys_send(trap_frame_t* frame, long fd, long buf, long len, long flags, long a5, long a6) {
    /* flags is honored below (MSG_DONTWAIT); other bits ignored. */
    (void)frame; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8 *data = kmalloc(len);
        if (!data) return -1;
        if (copy_from_user(data, (void*)buf, len) != 0) { kfree(data); return -1; }
        int res = unix_send_flags(fd, data, len, (int)flags);
        kfree(data);
        return res;
    }
    return -1;
}

static long sys_recv(trap_frame_t* frame, long fd, long buf, long len, long flags, long a5, long a6) {
    /* flags is honored below (MSG_DONTWAIT/MSG_PEEK). */
    (void)frame; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8 *data = kmalloc(len);
        if (!data) return -1;
        int res = unix_recv_flags(fd, data, len, (int)flags);
        if (res > 0) {
            if (copy_to_user((void*)buf, data, res) != 0) { kfree(data); return -1; }
        }
        kfree(data);
        return res;
    }
    return -1;
}

/* ---- sendmsg/recvmsg with SCM_RIGHTS fd passing (AF_UNIX) ---- */
struct utms_msghdr {
    u64 msg_name; u32 msg_namelen; u32 pad1;
    u64 msg_iov; u64 msg_iovlen;
    u64 msg_control; u64 msg_controllen;
    u32 msg_flags; u32 pad2;
};
struct utms_iovec { u64 iov_base; u64 iov_len; };
struct utms_cmsghdr { u64 cmsg_len; int cmsg_level; int cmsg_type; };
#define UTMS_SOL_SOCKET 1
#define UTMS_SCM_RIGHTS 1
#define UTMS_CMSG_ALIGN(l) (((l) + 7) & ~7ULL)

static void fd_entry_retain(fd_entry_t* e) {
    if ((e->type == FD_TYPE_FILE || e->type == FD_TYPE_DRM) && e->data.vnode) vfs_retain(e->data.vnode);
    else if (e->type == 8 && e->data.vnode) epoll_fork_ref(e->data.vnode);
    else if (e->type == 9 && e->data.vnode) eventfd_fork_ref(e->data.vnode);
    else if (e->type == 10 && e->data.vnode) timerfd_fork_ref(e->data.vnode);
    else if (e->type == FD_TYPE_INOTIFY && e->data.vnode) inotify_fork_ref(e->data.vnode);
    else if (e->type == FD_TYPE_PTYM || e->type == FD_TYPE_PTYS) pty_ref_inc(e);
    else if (e->type == FD_TYPE_UNIX && e->data.unix_sock) ((unix_socket_t*)e->data.unix_sock)->refs++;
    kpipe_fd_ref(e);
}

static void fd_entry_release(fd_entry_t* e) {
    if ((e->type == FD_TYPE_FILE || e->type == FD_TYPE_DRM) && e->data.vnode) vfs_close(e->data.vnode);
    else if (e->type == 8 && e->data.vnode) epoll_close_ref(e->data.vnode);
    else if (e->type == 9 && e->data.vnode) eventfd_close_ref(e->data.vnode);
    else if (e->type == 10 && e->data.vnode) timerfd_close_ref(e->data.vnode);
    else if (e->type == FD_TYPE_INOTIFY && e->data.vnode) inotify_close_ref(e->data.vnode);
    else if (e->type == FD_TYPE_PTYM || e->type == FD_TYPE_PTYS) pty_ref_dec(e);
    else if (e->type == FD_TYPE_UNIX && e->data.unix_sock) {
        unix_socket_t* s = (unix_socket_t*)e->data.unix_sock;
        if (s->refs > 0) s->refs--;
    }
}

static int fd_entry_install(process_t* p, fd_entry_t* e) {
    for (int i = 3; i < MAX_FDS; i++) {
        if (!p->fds[i].used) { p->fds[i] = *e; kpipe_fd_ref(&p->fds[i]); return i; }
    }
    return -1;
}

static long sys_sendmsg(trap_frame_t* frame, long fd, long msgp, long flags, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -95;
    struct utms_msghdr mh;
    if (copy_from_user(&mh, (void*)msgp, sizeof(mh)) != 0) return -14;
    if (mh.msg_iovlen > 64) return -22;
    u64 total = 0;
    for (u64 i = 0; i < mh.msg_iovlen; i++) {
        struct utms_iovec iov;
        if (copy_from_user(&iov, (void*)(mh.msg_iov + i * sizeof(iov)), sizeof(iov)) != 0) return -14;
        if (iov.iov_len > 65536 || total + iov.iov_len > 65536) return -22;
        total += iov.iov_len;
    }
    u8* data = kmalloc(total ? total : 1);
    if (!data) return -12;
    u64 off = 0;
    for (u64 i = 0; i < mh.msg_iovlen; i++) {
        struct utms_iovec iov;
        copy_from_user(&iov, (void*)(mh.msg_iov + i * sizeof(iov)), sizeof(iov));
        if (iov.iov_len && copy_from_user(data + off, (void*)iov.iov_base, iov.iov_len) != 0) { kfree(data); return -14; }
        off += iov.iov_len;
    }
    fd_entry_t passed[UNIX_MAX_FDS_PER_MSG];
    int nfds = 0;
    if (mh.msg_control && mh.msg_controllen >= sizeof(struct utms_cmsghdr)) {
        u8 cbuf[256];
        u64 clen = mh.msg_controllen;
        if (clen > sizeof(cbuf)) clen = sizeof(cbuf);
        if (copy_from_user(cbuf, (void*)mh.msg_control, clen) != 0) { kfree(data); return -14; }
        u64 coff = 0;
        while (coff + sizeof(struct utms_cmsghdr) <= clen) {
            struct utms_cmsghdr ch;
            memcpy(&ch, cbuf + coff, sizeof(ch));
            if (ch.cmsg_len < sizeof(ch) || coff + ch.cmsg_len > clen) break;
            if (ch.cmsg_level == UTMS_SOL_SOCKET && ch.cmsg_type == UTMS_SCM_RIGHTS) {
                int* fdp = (int*)(cbuf + coff + sizeof(ch));
                u64 n = (ch.cmsg_len - sizeof(ch)) / sizeof(int);
                for (u64 i = 0; i < n && nfds < UNIX_MAX_FDS_PER_MSG; i++) {
                    int sfd = fdp[i];
                    if (sfd < 0 || sfd >= MAX_FDS || !p->fds[sfd].used) continue;
                    passed[nfds] = p->fds[sfd];
                    fd_entry_retain(&passed[nfds]);
                    nfds++;
                }
            }
            coff += UTMS_CMSG_ALIGN(ch.cmsg_len);
        }
    }
    int res = unix_send_fds_flags(fd, data, (int)total, passed, nfds, (int)flags);
    if (res < 0) for (int i = 0; i < nfds; i++) fd_entry_release(&passed[i]);
    kfree(data);
    return res;
}

static long sys_recvmsg(trap_frame_t* frame, long fd, long msgp, long flags, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -95;
    struct utms_msghdr mh;
    if (copy_from_user(&mh, (void*)msgp, sizeof(mh)) != 0) return -14;
    if (mh.msg_iovlen > 64) return -22;
    u64 total = 0;
    for (u64 i = 0; i < mh.msg_iovlen; i++) {
        struct utms_iovec iov;
        if (copy_from_user(&iov, (void*)(mh.msg_iov + i * sizeof(iov)), sizeof(iov)) != 0) return -14;
        if (iov.iov_len > 65536 || total + iov.iov_len > 65536) return -22;
        total += iov.iov_len;
    }
    u8* data = kmalloc(total ? total : 1);
    if (!data) return -12;
    fd_entry_t rfds[UNIX_MAX_FDS_PER_MSG];
    int nfds = 0;
    int res = unix_recv_fds_flags(fd, data, (int)total, rfds, &nfds, (int)flags);
    if (res < 0) { kfree(data); return res; }
    u64 off = 0;
    for (u64 i = 0; i < mh.msg_iovlen && off < (u64)res; i++) {
        struct utms_iovec iov;
        copy_from_user(&iov, (void*)(mh.msg_iov + i * sizeof(iov)), sizeof(iov));
        u64 n = iov.iov_len;
        if (n > (u64)res - off) n = (u64)res - off;
        if (n && copy_to_user((void*)iov.iov_base, data + off, n) != 0) {
            for (int k = 0; k < nfds; k++) fd_entry_release(&rfds[k]);
            kfree(data);
            return -14;
        }
        off += n;
    }
    int installed[UNIX_MAX_FDS_PER_MSG];
    int ni = 0;
    for (int i = 0; i < nfds; i++) {
        int nfd = fd_entry_install(p, &rfds[i]);
        if (nfd >= 0) installed[ni++] = nfd;
        else fd_entry_release(&rfds[i]);
    }
    if (mh.msg_control && mh.msg_controllen >= sizeof(struct utms_cmsghdr) && ni > 0) {
        u8 cbuf[64];
        memset(cbuf, 0, sizeof(cbuf));
        struct utms_cmsghdr ch;
        ch.cmsg_len = sizeof(ch) + (u64)ni * sizeof(int);
        ch.cmsg_level = UTMS_SOL_SOCKET;
        ch.cmsg_type = UTMS_SCM_RIGHTS;
        memcpy(cbuf, &ch, sizeof(ch));
        for (int i = 0; i < ni; i++) memcpy(cbuf + sizeof(ch) + i * sizeof(int), &installed[i], sizeof(int));
        u64 clen = UTMS_CMSG_ALIGN(ch.cmsg_len);
        if (clen > mh.msg_controllen) clen = mh.msg_controllen;
        if (copy_to_user((void*)mh.msg_control, cbuf, clen) != 0) { kfree(data); return -14; }
        mh.msg_controllen = clen;
    } else {
        mh.msg_controllen = 0;
    }
    mh.msg_flags = 0;
    if (copy_to_user((void*)msgp, &mh, sizeof(mh)) != 0) { kfree(data); return -14; }
    kfree(data);
    return res;
}

static long sys_meminfo(trap_frame_t* frame, long total, long used, long free, long a4, long a5, long a6) {    (void)frame; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)total) || !is_user_pointer((void*)used) || !is_user_pointer((void*)free))
        return -1;

    u64 t = memory_used() + memory_free();
    u64 u = memory_used();
    u64 f = memory_free();

    if (copy_to_user((void*)total, &t, 8) != 0) return -1;
    if (copy_to_user((void*)used, &u, 8) != 0) return -1;
    if (copy_to_user((void*)free, &f, 8) != 0) return -1;
    return 0;
}

static long sys_ps(trap_frame_t* frame, long processes, long max, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)processes)) return -1;

    process_t* kernel_procs[MAX_PROCESSES];
    int count = sched_get_processes(kernel_procs, MAX_PROCESSES);

    int to_copy = (count < max) ? count : max;

    typedef struct {
        int pid;
        int ppid;
        char name[32];
        int state;
    } ps_entry_t;

    for (int i = 0; i < to_copy; i++) {
        ps_entry_t entry;
        entry.pid = kernel_procs[i]->pid;
        entry.ppid = kernel_procs[i]->ppid;
        strcpy(entry.name, kernel_procs[i]->name);
        entry.state = kernel_procs[i]->state;
        if (copy_to_user((void*)((char*)processes + i * sizeof(ps_entry_t)), &entry, sizeof(ps_entry_t)) != 0) {
            return -1;
        }
    }

    return to_copy;
}

static long sys_gettime(trap_frame_t* frame, long clk, long tp, long a3, long a4, long a5, long a6) {
    (void)frame; (void)clk; (void)a3; (void)a4; (void)a5; (void)a6;
    if (tp && is_user_pointer((void*)tp)) {
        u64 t = (clk == 0) ? sched_realtime_ms() : get_ticks();
        if (clk == 0) { u64 ts2[2] = { t/1000, (t%1000)*1000000ULL }; if (copy_to_user((void*)tp, ts2, sizeof(ts2)) != 0) return -14; return 0; }
        u64 ts[2] = { t/1000, (t%1000)*1000000ULL };
        if (copy_to_user((void*)tp, ts, sizeof(ts)) != 0) return -14;
        return 0;
    }
    return (long)get_ticks();
}

/* A vnode is a terminal iff it is a devfs console/tty node. Termios
 * ioctls must fail ENOTTY on pipes/files/sockets (isatty() depends on
 * TCGETS failing; unix_chkpwd and many tools probe exactly this). */
static int vnode_is_tty(vfs_node_t* vn){
    if(!vn || !vn->fs || !vn->fs->name || !vn->name) return 0;
    if(strcmp(vn->fs->name,"devfs")!=0) return 0;
    if(strcmp(vn->name,"console")==0) return 1;
    if(strncmp(vn->name,"tty",3)==0) return 1;
    return 0;
}

static long sys_ioctl(trap_frame_t* frame, long fd, long request, long arg, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9; /* EBADF */
    if (request == 0x5421) { /* FIONBIO */ return 0; }

    if (p->fds[fd].type == FD_TYPE_PTYM || p->fds[fd].type == FD_TYPE_PTYS) {
        pty_pair_t* pp = pty_of(&p->fds[fd]); if (!pp) return -5;
        int pidx = (int)((unsigned long)p->fds[fd].data.vnode - 1);
        if (request == 0x80045430) { /* TIOCGPTN */
            if (copy_to_user((void*)arg, &pidx, 4) != 0) return -14; return 0;
        }
        if (request == 0x40045431) { /* TIOCSPTLCK */
            int v = 0; if (copy_from_user(&v, (void*)arg, 4) != 0) return -14;
            pp->locked = v; return 0;
        }
        if (request == 0x80045431) { /* TIOCGPTLCK */
            if (copy_to_user((void*)arg, &pp->locked, 4) != 0) return -14; return 0;
        }
        if (request == TCGETS || request == TCSETS || request == TCSETSW || request == TCSETSF) {
            if (!is_user_pointer((void*)arg)) return -14;
            if (request == TCGETS) { if (copy_to_user((void*)arg, &pp->term, sizeof(pp->term)) != 0) return -14; }
            else {
                int was_canon = (pp->term.c_lflag & ICANON) != 0;
                if (copy_from_user(&pp->term, (void*)arg, sizeof(pp->term)) != 0) return -14;
                if (was_canon && !(pp->term.c_lflag & ICANON) && pp->line_len > 0) pty_flush_line(pp);
            }
            return 0;
        }
        if (request == 0x802C542A || request == 0x402C542B || request == 0x402C542C || request == 0x402C542D) {
            if (!is_user_pointer((void*)arg)) return -14;
            u8 t2[44]; u32 *u = (u32*)t2;
            if (request == 0x802C542A) { /* TCGETS2 */
                memset(t2, 0, 44);
                u[0]=pp->term.c_iflag; u[1]=pp->term.c_oflag; u[2]=pp->term.c_cflag; u[3]=pp->term.c_lflag;
                memcpy(t2+16, pp->term.c_cc, 19); t2[35]=0; /* c_cc@16..34, c_line@35 */
                u[9]=15; u[10]=15;
                if (copy_to_user((void*)arg, t2, 44) != 0) return -14;
            } else {
                if (copy_from_user(t2, (void*)arg, 44) != 0) return -14;
                pp->term.c_iflag=u[0]; pp->term.c_oflag=u[1]; pp->term.c_cflag=u[2]; pp->term.c_lflag=u[3];
                memcpy(pp->term.c_cc, t2+16, 19);
            }
            return 0;
        }
        if (request == TIOCGWINSZ) {
            struct winsize ws; ws.ws_row = pp->ws_row; ws.ws_col = pp->ws_col; ws.ws_xpixel = pp->ws_x; ws.ws_ypixel = pp->ws_y;
            if (copy_to_user((void*)arg, &ws, sizeof(ws)) != 0) return -14; return 0;
        }
        if (request == TIOCSWINSZ) {
            struct winsize ws; if (copy_from_user(&ws, (void*)arg, sizeof(ws)) != 0) return -14;
            pp->ws_row = ws.ws_row; pp->ws_col = ws.ws_col; pp->ws_x = ws.ws_xpixel; pp->ws_y = ws.ws_ypixel; return 0;
        }
        if (request == 0x540E) return 0; /* TIOCSCTTY: accepted, no ctty tracking yet */
        if (request == 0x541B) { /* FIONREAD */
            int n = (p->fds[fd].type == FD_TYPE_PTYM) ? pp->tm_n : pp->ts_n;
            if (copy_to_user((void*)arg, &n, 4) != 0) return -14; return 0;
        }
        return 0;
    }

    if (fd == 0 || fd == 1 || fd == 2) {
        /* Stdio fds may have been redirected (userland dup2): only treat
         * them as the console when the fd really is a tty/file, never for
         * pipes/sockets (isatty(pipe) must be false). */
        {
            int ft = p->fds[fd].type;
            if (ft==6 || ft==7 || ft==FD_TYPE_UNIX || ft==FD_TYPE_TCP) {
                if (request == 0x541B) { /* FIONREAD */
                    int n = 0;
                    if (ft==6) { int pi=(int)(unsigned long)p->fds[fd].data.vnode-1; if(pi>=0&&pi<MAX_PIPES) n = (int)((kpipes[pi].w + PIPE_BUF_SZ - kpipes[pi].r) % PIPE_BUF_SZ); }
                    if(copy_to_user((void*)arg,&n,4)!=0) return -14; return 0;
                }
                return -25; /* ENOTTY */
            }
        }
        if (request == TCGETS) {
            if (!is_user_pointer((void*)arg)) return -1;
            if (copy_to_user((void*)arg, &global_termios, sizeof(global_termios)) != 0) return -1;
            return 0;
        }
        if (request == TCSETS || request == TCSETSW || request == TCSETSF) {
            if (!is_user_pointer((void*)arg)) return -1;
            if (copy_from_user(&global_termios, (void*)arg, sizeof(global_termios)) != 0) return -1;
            return 0;
        }
        if (request == TIOCGWINSZ) {
            if (!is_user_pointer((void*)arg)) return -1;
            struct winsize ws;
            ws.ws_row = drm_dev.text_rows;
            ws.ws_col = drm_dev.text_cols;
            ws.ws_xpixel = drm_dev.primary_fb.width;
            ws.ws_ypixel = drm_dev.primary_fb.height;
            if (copy_to_user((void*)arg, &ws, sizeof(ws)) != 0) return -1;
            return 0;
        }
        if (request == 0x540F) { /* TIOCGPGRP */
            extern u32 sched_get_terminal_pgid(void);
            int pg = (int)sched_get_terminal_pgid();
            if (pg == 0) { process_t* cur = sched_current(); pg = cur ? (int)cur->pgid : 1; if (pg == 0) pg = 1; }
            if (copy_to_user((void*)arg,&pg,4)!=0) return -14; return 0; }
        if (request == 0x5410) { /* TIOCSPGRP */
            int pg = 0;
            if (!arg || !is_user_pointer((void*)arg) || copy_from_user(&pg, (void*)arg, 4) != 0) return -14;
            { extern void sched_set_terminal_pgid(u32); sched_set_terminal_pgid((u32)pg); }
            return 0;
        }
        if (request == 0x541B) { /* FIONREAD */ int n=keyboard_data_ready()?1:0; if(copy_to_user((void*)arg,&n,4)!=0) return -14; return 0; }
        if (request == 0x802C542A) { /* TCGETS2 */ 
            if (!is_user_pointer((void*)arg)) return -14;
            /* struct termios2: 4+4+4+4+1+19 = 44 bytes approx; zero it and fill basics */
            u8 t2[44]; memset(t2,0,44);
            /* termios2: flags@0..15, c_cc@16..34, c_line@35, speeds@36,40 */
            u32 *u=(u32*)t2; u[0]=global_termios.c_iflag; u[1]=global_termios.c_oflag; u[2]=global_termios.c_cflag; u[3]=global_termios.c_lflag;
            memcpy(t2+16, global_termios.c_cc, 19); t2[35]=0; /* c_cc@16..34, c_line@35 */
            u32 speed=15; u[9]=speed; u[10]=speed; /* c_ispeed,c_ospeed */
            if (copy_to_user((void*)arg, t2, 44) != 0) return -14;
            return 0;
        }
        if (request == 0x402C542B || request == 0x402C542C || request == 0x402C542D) { /* TCSETS2* */
            if (!is_user_pointer((void*)arg)) return -14;
            u8 t2[44]; if (copy_from_user(t2,(void*)arg,44)!=0) return -14;
            u32 *u=(u32*)t2; global_termios.c_iflag=u[0]; global_termios.c_oflag=u[1]; global_termios.c_cflag=u[2]; global_termios.c_lflag=u[3];
            memcpy(global_termios.c_cc, t2+16, 19);
            return 0;
        }
        return 0;
    }

    if (p->fds[fd].type == FD_TYPE_DRM) {
        vfs_node_t* vn = p->fds[fd].data.vnode;
        if (vn && devfs_is_fb0_node(vn)) {
            if (vn->fs && vn->fs->ioctl) return vfs_ioctl(vn, request, arg);
            return -25;
        }
        u32 size = (request >> 16) & 0x3FFF;
        void *kdata = NULL;
        if (size > 0 && arg != 0) {
            kdata = kmalloc(size);
            if (copy_from_user(kdata, (void*)arg, size) != 0) { kfree(kdata); return -14; }
        }
        int ret = drm_ioctl(request, (unsigned long)kdata);
        if (size > 0 && arg != 0 && ret >= 0) {
            if (copy_to_user((void*)arg, kdata, size) != 0) { if(kdata) kfree(kdata); return -14; }
        }
        if (kdata) kfree(kdata);
        return ret;
    }
    if (p->fds[fd].type == FD_TYPE_FILE && p->fds[fd].data.vnode) {
        vfs_node_t *vn = p->fds[fd].data.vnode;
        if (request == 0x4E01 || request == 0xF001) {
            u8 mac[6];
            int ret = vfs_ioctl(vn, request, (unsigned long)mac);
            if (ret == 0 && arg) { if (copy_to_user((void*)arg, mac, 6) != 0) return -14; }
            return ret;
        }
        /* terminal ioctls on devfs tty/console nodes */
        int istty = vnode_is_tty(vn);
        if (istty && (request == TCGETS || request == 0x802C542A)) {
            if (!is_user_pointer((void*)arg)) return -14;
            if (request == TCGETS) { if (copy_to_user((void*)arg,&global_termios,sizeof(global_termios))!=0) return -14; return 0; }
            u8 t2[44]; memset(t2,0,44); u32 *u=(u32*)t2; u[0]=global_termios.c_iflag; u[1]=global_termios.c_oflag; u[2]=global_termios.c_cflag; u[3]=global_termios.c_lflag; t2[16]=0; memcpy(t2+17,global_termios.c_cc,19); u[9]=15; u[10]=15;
            if (copy_to_user((void*)arg,t2,44)!=0) return -14; return 0;
        }
        if (istty && (request == TCSETS || request == TCSETSW || request == TCSETSF || request == 0x402C542B || request == 0x402C542C || request == 0x402C542D)) {
            if (!is_user_pointer((void*)arg)) return -14;
            if (request == TCSETS || request == TCSETSW || request == TCSETSF) { if(copy_from_user(&global_termios,(void*)arg,sizeof(global_termios))!=0) return -14; return 0; }
            u8 t2[44]; if(copy_from_user(t2,(void*)arg,44)!=0) return -14; u32 *u=(u32*)t2; global_termios.c_iflag=u[0]; global_termios.c_oflag=u[1]; global_termios.c_cflag=u[2]; global_termios.c_lflag=u[3]; memcpy(global_termios.c_cc,t2+17,19); return 0;
        }
        if (istty && request == TIOCGWINSZ) {
            if (!is_user_pointer((void*)arg)) return -14;
            struct winsize ws; ws.ws_row=drm_dev.text_rows; ws.ws_col=drm_dev.text_cols; ws.ws_xpixel=drm_dev.primary_fb.width; ws.ws_ypixel=drm_dev.primary_fb.height;
            if (copy_to_user((void*)arg,&ws,sizeof(ws))!=0) return -14; return 0;
        }
        if (istty && request == 0x540F) { /* TIOCGPGRP */
            extern u32 sched_get_terminal_pgid(void);
            int pg = (int)sched_get_terminal_pgid();
            if (pg == 0) { process_t* cur = sched_current(); pg = cur ? (int)cur->pgid : 1; if (pg == 0) pg = 1; }
            if (copy_to_user((void*)arg,&pg,4)!=0) return -14; return 0; }
        if (istty && request == 0x5410) { /* TIOCSPGRP */
            int pg = 0;
            if (!arg || !is_user_pointer((void*)arg) || copy_from_user(&pg, (void*)arg, 4) != 0) return -14;
            { extern void sched_set_terminal_pgid(u32); sched_set_terminal_pgid((u32)pg); }
            return 0;
        }
        if (request == 0x541B) { int n=keyboard_data_ready()?1:0; if(copy_to_user((void*)arg,&n,4)!=0) return -14; return 0; }
        if (istty && (request == 0x5401 || request == 0x5413 || request == 0x5414)) return 0; /* TCGETS/tty ioctls - ignore unknown tty */
        if (vn->fs && vn->fs->ioctl) return vfs_ioctl(vn, request, arg);
        return -25; /* ENOTTY */
    }
    return -25;
}

#define CLONE_VM            0x00000100
#define CLONE_FS            0x00000200
#define CLONE_FILES         0x00000400
#define CLONE_SIGHAND       0x00000800
#define CLONE_THREAD        0x00010000
#define CLONE_SYSVSEM       0x00040000
#define CLONE_SETTLS        0x00080000
#define CLONE_PARENT_SETTID 0x00100000
#define CLONE_CHILD_CLEARTID 0x00200000


typedef struct {
    u64 flags; u64 pidfd; u64 child_tid; u64 parent_tid; u64 exit_signal;
    u64 stack; u64 stack_size; u64 tls; u64 set_tid; u64 set_tid_size; u64 cgroup;
} clone_args_t;

static long sys_clone3(trap_frame_t* frame, long cl_args, long size, long a3, long a4, long a5, long a6) {
    (void)frame;(void)a3;(void)a4;(void)a5;(void)a6;
    if (!is_user_pointer((void*)cl_args) || size < (long)sizeof(u64)*2) return -22;
    clone_args_t ka; memset(&ka,0,sizeof(ka));
    u64 n = (u64)size; if (n > sizeof(ka)) n = sizeof(ka);
    if (copy_from_user(&ka,(void*)cl_args,n)!=0) return -14;
    return sched_create_thread(ka.flags, ka.stack + ka.stack_size, ka.parent_tid, ka.child_tid, ka.tls, frame->rcx, frame);
}
static long sys_clone(trap_frame_t* frame, long flags, long child_stack, long parent_tidptr, long child_tidptr, long tls, long a6) {
    (void)a6;
    u64 f = (u64)flags;
    int fork_like = !(f & 0x00000100) && !(f & 0x00010000); /* no CLONE_VM, no CLONE_THREAD */
    if (fork_like) {
        long r = sched_fork(frame);
        if (r > 0) {
            process_t* child = sched_find_by_pid((u32)r);
            process_t* parent = sched_current();
            if (child) {
                if (parent) vma_copy(parent->cr3, child->cr3);
                if (f & 0x00200000) child->clear_child_tid = (int*)child_tidptr;
                if ((f & 0x01000000) && child_tidptr) {
                    u64 ca = paging_virt_to_phys_for((u64*)child->cr3, (u64)child_tidptr);
                    if (ca) { u64 old = kcr3_enter(); *(int*)ca = (int)r; kcr3_exit(old); }
                }
                if ((f & 0x00100000) && parent_tidptr && parent) {
                    u64 pa = paging_virt_to_phys_for((u64*)parent->cr3, (u64)parent_tidptr);
                    if (pa) { u64 old = kcr3_enter(); *(int*)pa = (int)r; kcr3_exit(old); }
                }
                if (f & 0x00080000) child->fs_base = (u64)tls;
            }
        }
        return r;
    }
    return sched_create_thread(f, (u64)child_stack, (u64)parent_tidptr, (u64)child_tidptr, (u64)tls, frame->rcx, frame);
}

#define ARCH_SET_GS 0x1001
#define ARCH_SET_FS 0x1002
#define ARCH_GET_FS 0x1003
#define ARCH_GET_GS 0x1004

static long sys_arch_prctl(trap_frame_t* frame, long code, long addr, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;

    if (code == 0x1001) {
        p->gs_base = (u64)addr;
        u32 low = (u32)addr;
        u32 high = (u32)((u64)addr >> 32);
        __asm__ volatile("wrmsr" : : "c"(0xC0000102), "a"(low), "d"(high));
        return 0;
    }
    if (code == 0x1002) {
        p->fs_base = (u64)addr;
        u32 low = (u32)addr;
        u32 high = (u32)((u64)addr >> 32);
        __asm__ volatile("wrmsr" : : "c"(0xC0000100), "a"(low), "d"(high));
        return 0;
    }
    if (code == 0x1003) {
        if (!is_user_pointer((void*)addr)) return -1;
        if (copy_to_user((void*)addr, &p->fs_base, sizeof(u64)) != 0) return -1;
        return 0;
    }
    if (code == 0x1004) {
        if (!is_user_pointer((void*)addr)) return -1;
        if (copy_to_user((void*)addr, &p->gs_base, sizeof(u64)) != 0) return -1;
        return 0;
    }
    return -1;
}

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
#define FUTEX_WAIT_BITSET 9
#define FUTEX_WAKE_BITSET 10

static long sys_futex(trap_frame_t* frame, long uaddr, long op, long val, long timeout, long uaddr2, long val3) {
    (void)frame; (void)uaddr2; (void)val3;
    if (!is_user_pointer((void*)uaddr)) return -14;

    int op_cmd = op & 0x7F;
    if (op_cmd == FUTEX_WAIT || op_cmd == FUTEX_WAIT_BITSET) {
        /* FUTEX_WAIT takes a relative timeout; WAIT_BITSET's is absolute
         * (not supported here: block until woken, like a spurious wake). */
        u64 deadline = ~0ULL;
        if (op_cmd == FUTEX_WAIT && timeout) {
            long ts[2] = {0, 0};
            if (copy_from_user(ts, (void*)timeout, 16) != 0) return -14;
            if (ts[0] < 0 || ts[1] < 0 || ts[1] >= 1000000000L) return -22;
            deadline = (u64)get_ticks() + (u64)ts[0] * 1000ULL + (u64)ts[1] / 1000000ULL;
        }
        process_t *p = sched_current();
        {
            /* Atomic check-and-block: a wake landing between the value
             * check and sched_block_on would otherwise be lost forever
             * (classic futex race; threaded linkers hit it under load). */
            sched_irqflags_t_pub fl = sched_irq_save_any();
            int cur_val;
            if (copy_from_user(&cur_val, (void*)uaddr, sizeof(int)) != 0) {
                sched_irq_restore_any(fl);
                return -14;
            }
            if (cur_val != (int)val) {
                sched_irq_restore_any(fl);
                return -11; /* EAGAIN: value changed before blocking */
            }
            if ((u64)get_ticks() >= deadline) {
                sched_irq_restore_any(fl);
                return -110; /* ETIMEDOUT */
            }
            if (p) p->futex_deadline_ms = (deadline == ~0ULL) ? 0 : deadline;
            sched_block_on((void*)uaddr);
            sched_irq_restore_any(fl);
        }
        if (p) p->futex_deadline_ms = 0;
        if (p && signal_interruptible(p)) return -4; /* EINTR */
        /* Woken (by FUTEX_WAKE or by the tick-driven deadline wake): Linux
         * returns 0 here and userspace rechecks the word; it must NOT loop
         * in-kernel until the value changes (that made FUTEX_WAKE(w/o value
         * change) never release waiters and double-counted in later wakes).
         * A timed-out waiter whose word still matches reports ETIMEDOUT. */
        {
            int cur_val;
            if (copy_from_user(&cur_val, (void*)uaddr, sizeof(int)) != 0) return -14;
            if (cur_val == (int)val && deadline != ~0ULL && (u64)get_ticks() >= deadline)
                return -110; /* ETIMEDOUT */
        }
        return 0;
    }
    if (op_cmd == FUTEX_WAKE || op_cmd == FUTEX_WAKE_BITSET) {
        if (val <= 0) return 0;
        /* Linux returns the number of waiters actually woken. */
        return (long)sched_wake_n((void*)uaddr, (u32)val);
    }
    return -38;
}

static long sys_set_tid_address(trap_frame_t* frame, long tidptr, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    p->clear_child_tid = (int*)tidptr;
    return p->pid;
}

/* ------------------------------------------------------------------ */
/* Linux compatibility syscalls for glibc                              */
/* ------------------------------------------------------------------ */

/* Enforce NX/W permissions on user mappings. PROT_EXEC clears NX. */
static long sys_mprotect(trap_frame_t* frame, long addr, long len, long prot,
                         long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (len <= 0) return -22;  /* EINVAL */
    u64 start = (u64)addr & ~0xFFFULL;
    u64 end = ((u64)addr + (u64)len + 0xFFFULL) & ~0xFFFULL;
    if (start < USER_ADDR_MIN || end > USER_ADDR_MAX || end <= start) return -22;
    process_t* p = sched_current();
    if (!p || !p->cr3) return -1;
    u64* pml4 = (u64*)p->cr3;
    int any_demand = 0;
    /* Tables are reached phys-as-VA: the walk must run under the kernel
     * CR3 (kcr3_enter), like mremap_pte_of. Unwrapped, entries whose
     * table frames sit above the user <1 GiB VA design fault (t282:
     * gbmprobe mprotect over a PD frame at phys 0x4253b020). */
    extern u64 kcr3_enter(void);
    extern void kcr3_exit(u64);
    u64 kold = kcr3_enter();
    long result = 0;
    for (u64 va = start; va < end; va += 4096) {
        u64 pml4_idx=(va>>39)&0x1FF, pdpt_idx=(va>>30)&0x1FF, pd_idx=(va>>21)&0x1FF, pt_idx=(va>>12)&0x1FF;
        if (!(pml4[pml4_idx] & PAGE_PRESENT)) { if (vma_lookup((u64)p->cr3, va)) { any_demand = 1; continue; } result = -12; break; }
        u64* pdpt=(u64*)(pml4[pml4_idx]&~0xFFFULL);
        if (!(pdpt[pdpt_idx] & PAGE_PRESENT)) { if (vma_lookup((u64)p->cr3, va)) { any_demand = 1; continue; } result = -12; break; }
        u64* pd=(u64*)(pdpt[pdpt_idx]&~0xFFFULL);
        if (!(pd[pd_idx] & PAGE_PRESENT)) { if (vma_lookup((u64)p->cr3, va)) { any_demand = 1; continue; } result = -12; break; }
        if (pd[pd_idx] & PAGE_HUGE) { result = -22; break; }
        u64* pt=(u64*)(pd[pd_idx]&~0xFFFULL);
        u64 pte = pt[pt_idx];
        if (!(pte & PAGE_PRESENT) || !(pte & PAGE_USER)) { if (vma_lookup((u64)p->cr3, va)) { any_demand = 1; continue; } result = -12; break; }
        extern int g_nxe_enabled;
        u64 flags = pte & ~PAGE_NX;
        if (prot & 2) flags |= PAGE_WRITABLE; else flags &= ~PAGE_WRITABLE;
        if (g_nxe_enabled && !(prot & 4)) flags |= PAGE_NX; /* no PROT_EXEC => NX */
        pt[pt_idx] = flags;
    }
    kcr3_exit(kold);
    if (result != 0) return result;
    if (any_demand) vma_set_prot((u64)p->cr3, start, end, (u32)prot);
    return 0;
}

#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

static long sys_rt_sigaction(trap_frame_t* frame, long sig, long act, long oldact,
                             long sigsetsize, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || sig <= 0 || sig >= 64) return -22;  /* EINVAL */
    if (sigsetsize != 8) return -22;

    if (act) {
        /* kernel_sigaction: handler(8), flags(8), restorer(8), mask(8) */
        u64 handler;
        if (copy_from_user(&handler, (void*)act, 8) != 0) return -14; /* EFAULT */
        p->sig_handlers[sig] = handler;
        u64 restorer = 0;
        if (copy_from_user(&restorer, (void*)(act + 16), 8) != 0) return -14;
        p->sig_restorer = restorer;
        u64 sa_flags = 0;
        if (copy_from_user(&sa_flags, (void*)(act + 8), 8) != 0) return -14;
        p->sig_flags[sig] = sa_flags;
        if (sig < 32) p->sig_disp[sig] = (handler == 1) ? 1 : 0; /* SIG_IGN */
    }
    if (oldact) {
        u64 old[4] = { p->sig_handlers[sig], p->sig_flags[sig], 0, 0 };
        if (copy_to_user((void*)oldact, old, sizeof(old)) != 0) return -14;
    }
    return 0;
}

static long sys_rt_sigprocmask(trap_frame_t* frame, long how, long set, long oldset,
                               long sigsetsize, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    process_t *p = sched_current();

    if (!p || sigsetsize != 8) return -22;
    u64 old_mask = p->sig_mask; /* snapshot BEFORE applying: oldset is the
                                 * pre-change mask (glibc signal() restores
                                 * from it; returning the new mask left
                                 * SIGINT blocked after every signal()). */
    if (set) {
        u64 mask;
        if (copy_from_user(&mask, (void*)set, 8) != 0) return -14;
        if (how == SIG_BLOCK)        p->sig_mask |= mask;
        else if (how == SIG_UNBLOCK) p->sig_mask &= ~mask;
        else if (how == SIG_SETMASK) p->sig_mask = mask;
        else return -22;
    }
    if (oldset) {
        if (copy_to_user((void*)oldset, &old_mask, 8) != 0) return -14;
    }
    return 0;
}

/* rt_sigtimedwait: consume a pending signal from `set`.  Used by
 * sigwait() (e.g. Xorg's input thread).  The kernel tracks one pending
 * signal per process, so this is a simple polling wait. */
static long sys_rt_sigtimedwait(trap_frame_t* frame, long set, long info, long timeout,
                               long sigsetsize, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || sigsetsize != 8) return -22;
    u64 mask;
    if (copy_from_user(&mask, (void*)set, 8) != 0) return -14;
    u64 deadline = 0;
    int has_timeout = 0;
    if (timeout) {
        u64 ts[2];
        if (copy_from_user(ts, (void*)timeout, 16) != 0) return -14;
        deadline = sched_uptime_ms() + ts[0] * 1000 + ts[1] / 1000000;
        has_timeout = 1;
    }
    for (;;) {
        int sig = p->pending_signal;
        if (sig > 0 && sig < 64 && (mask & (1ULL << (sig - 1)))) {
            p->pending_signal = 0;
            if (info) {
                u8 si[128];
                for (int i = 0; i < 128; i++) si[i] = 0;
                *(int*)si = sig;      /* si_signo */
                *(int*)(si + 8) = 0;   /* si_code = SI_USER */
                if (copy_to_user((void*)info, si, sizeof(si)) != 0) return -14;
            }
            return sig;
        }
        if (has_timeout) {
            u64 now = sched_uptime_ms();
            if (now >= deadline) return -11; /* EAGAIN */
            sched_sleep(deadline - now > 10 ? 10 : (u32)(deadline - now));
        } else {
            sched_sleep(10);
        }
    }
}

static long sys_set_robust_list(trap_frame_t* frame, long head, long len,
                                long a3, long a4, long a5, long a6) {
    (void)frame; (void)len; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    p->robust_list = (u64)head;
    return 0;
}

static long sys_get_robust_list(trap_frame_t* frame, long pid, long head_ptr,
                                long len_ptr, long a4, long a5, long a6) {
    (void)frame; (void)pid; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    u64 len = 24;  /* sizeof(struct robust_list_head) */
    if (head_ptr && copy_to_user((void*)head_ptr, &p->robust_list, 8) != 0) return -14;
    if (len_ptr  && copy_to_user((void*)len_ptr, &len, 8) != 0) return -14;
    return 0;
}

static long sys_sigaltstack(trap_frame_t* frame, long ss, long old_ss,
                            long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p) return -1;
    if (old_ss) {
        u64 old[3] = {p->sigaltstack_sp, (u64)p->sigaltstack_flags, p->sigaltstack_size};
        if (copy_to_user((void*)old_ss, old, sizeof(old)) != 0) return -14;
    }
    if (ss) {
        u64 in[3] = {0,0,0};
        if (copy_from_user(in, (void*)ss, sizeof(in)) != 0) return -14;
        /* SS_DISABLE=2, SS_ONSTACK=1 */
        if (in[1] == 2) { p->sigaltstack_sp=0; p->sigaltstack_size=0; p->sigaltstack_flags=2; }
        else { p->sigaltstack_sp=in[0]; p->sigaltstack_flags=(u32)in[1]; p->sigaltstack_size=in[2]; }
    }
    return 0;
}

static long sys_getpgrp(trap_frame_t* frame, long a1, long a2, long a3,
                        long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    return p ? (long)p->pgid : -1;
}

static u64 urandom_state;
static int urandom_seeded;
static u64 urandom_next64(void) {
    /* splitmix64 */
    u64 z = (urandom_state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
static long sys_getrandom(trap_frame_t* frame, long buf, long count, long flags,
                          long a4, long a5, long a6) {
    (void)frame; (void)flags; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)buf) || count < 0) return -14;
    /* Seed once from TSC + uptime + caller pid (the old fixed-seed LCG
     * produced the identical byte stream on every boot), then mix TSC and
     * uptime into the state on every call so successive buffers differ
     * even if the caller correlates call timing. */
    {
        u32 lo, hi;
        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        u64 tsc = ((u64)hi << 32) | lo;
        process_t *p = sched_current();
        if (!urandom_seeded) {
            urandom_state = tsc ^ (sched_uptime_ms() * 0x9E3779B97F4A7C15ULL)
                          ^ ((u64)(p ? p->pid : 0) << 32) ^ 0x2545F4914F6CDD1DULL;
            urandom_seeded = 1;
        }
        urandom_state += tsc ^ (sched_uptime_ms() << 17);
    }
    u8 tmp[64];
    long done = 0;
    while (done < count) {
        u64 chunk = count - done;
        if (chunk > sizeof(tmp)) chunk = sizeof(tmp);
        u64 w = urandom_next64();
        for (u64 i = 0; i < chunk; i++) {
            if ((i & 7) == 0 && i) w = urandom_next64();
            tmp[i] = (u8)(w >> (8 * (i & 7)));
        }
        if (copy_to_user((void*)(buf + done), tmp, chunk) != 0) return -14;
        done += chunk;
    }
    return count;
}

/* rlimit64: report a generous stack limit, ignore set requests. */
static long sys_prlimit64(trap_frame_t* frame, long pid, long resource,
                          long new_limit, long old_limit, long a5, long a6) {
    (void)frame; (void)pid; (void)resource; (void)new_limit; (void)a5; (void)a6;
    if (old_limit) {
        u64 rlim[2] = { 8u * 1024u * 1024u, 0x7FFFFFFFFFFFFFFFULL };
        if (resource==7){ process_t* p=sched_current(); rlim[0]=p&&p->rlim_nofile_cur?p->rlim_nofile_cur:1048576; rlim[1]=1048576; }
        if (copy_to_user((void*)old_limit, rlim, sizeof(rlim)) != 0) return -14;
    }
    if (new_limit && resource==7) {
        u64 v[2]; if (copy_from_user(v,(void*)new_limit,sizeof(v))!=0) return -14;
        process_t* p=sched_current(); if(p) p->rlim_nofile_cur=v[0];
    }
    return 0;
}

#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif
#ifndef AT_SYMLINK_NOFOLLOW
#define AT_SYMLINK_NOFOLLOW 0x100
#endif
#ifndef AT_EMPTY_PATH
#define AT_EMPTY_PATH 0x1000
#endif

static inline long normalize_dirfd(long dirfd) {
    /* Linux passes -100 as int AT_FDCWD; some ABIs/regs give 0xFFFFFF9C */
    if ((int)dirfd == -100) return -100L;
    return dirfd;
}
static int resolve_at_path(long dirfd, const char* path, int flags, char* out, u32 outsz) {
    if (!path || !out || outsz == 0) return -14;
    dirfd = normalize_dirfd(dirfd);
    if ((flags & AT_EMPTY_PATH) && path[0] == '\0') {
        process_t* p = sched_current();
        if (!p || dirfd < 0 || dirfd >= MAX_FDS || !p->fds[dirfd].used) return -9;
        /* fstatat(AT_EMPTY_PATH): caller wants fstat semantics */
        out[0] = '\0';
        return 1; /* special: use fd */
    }
    if (path[0] == '/') {
        char abs[1024];
        if (!vfs_absolute_path(path, abs, sizeof(abs))) return -36;
        strncpy(out, abs, outsz - 1); out[outsz - 1] = 0;
        return 0;
    }
    if (dirfd == -100L) {
        const char* cwd = fs_get_current_dir();
        if (!cwd || !cwd[0]) cwd = "/";
        char tmp[1024];
        u64 cl=strlen(cwd), pl=strlen(path);
        if (cl + 1 + pl + 1 > sizeof(tmp)) return -36;
        strncpy(tmp, cwd, sizeof(tmp)-1); tmp[sizeof(tmp)-1]=0;
        u64 l=strlen(tmp);
        if (l==0 || tmp[l-1]!='/') { if (l+1<sizeof(tmp)){ tmp[l]='/'; tmp[l+1]=0; l++; } }
        strncpy(tmp+l, path, sizeof(tmp)-l-1); tmp[sizeof(tmp)-1]=0;
        char abs[1024];
        if (!vfs_absolute_path(tmp, abs, sizeof(abs))) return -36;
        strncpy(out, abs, outsz - 1); out[outsz - 1] = 0;
        return 0;
    }
    process_t* p = sched_current();
    if (!p || dirfd < 0 || dirfd >= MAX_FDS || !p->fds[dirfd].used) return -9;
    fd_entry_t* e = &p->fds[dirfd];
    if (e->type != FD_TYPE_FILE || !e->data.vnode) return -20;
    char base[512];
    if (vfs_node_path(e->data.vnode, base, sizeof(base)) != 0) return -20;
    char tmp[1024];
    u64 l = strlen(base);
    if (l + 1 + strlen(path) + 1 > sizeof(tmp)) return -36;
    strcpy(tmp, base);
    if (l == 0 || tmp[l-1] != '/') { tmp[l] = '/'; tmp[l+1] = 0; l++; }
    strncpy(tmp + l, path, sizeof(tmp) - l - 1);
    tmp[sizeof(tmp) - 1] = 0;
    char abs[1024];
    if (!vfs_absolute_path(tmp, abs, sizeof(abs))) return -36;
    strncpy(out, abs, outsz - 1); out[outsz - 1] = 0;
    return 0;
}

static long sys_statx(trap_frame_t* frame, long dirfd, long path, long flags, long mask, long statxbuf, long a6) {
    (void)frame; (void)mask; (void)a6;
    char p_buf[256];
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -14;
    dirfd = normalize_dirfd(dirfd);
    char full[512];
    int rr = resolve_at_path(dirfd, p_buf, (int)flags, full, sizeof(full));

    vfs_node_t* node = NULL;
    if (rr < 0) return rr;
    if (rr == 1) {
        process_t* p = sched_current();
        if (!p || dirfd < 0 || dirfd >= MAX_FDS || !p->fds[dirfd].used || p->fds[dirfd].type != FD_TYPE_FILE) return -9;
        node = p->fds[dirfd].data.vnode;
    } else {
        node = (flags & AT_SYMLINK_NOFOLLOW) ? vfs_resolve_path_nofollow(full) : vfs_resolve_path(full);
    }
    if (!node) return -2;
    u8 buf[256]; memset(buf,0,sizeof(buf));
    u32 stx_mask = 0x000007ffu;
    memcpy(buf+0, &stx_mask, 4);
    u32 blksize = 512; memcpy(buf+4,&blksize,4);
    u64 ino = (u64)(unsigned long)node; memcpy(buf+32,&ino,8);
    u16 mode = node->mode;
    if (node->type == VFS_DIR) mode = 0040000 | (mode ? mode : 0755);
    else if (node->type == VFS_SYMLINK) mode = 0120777;
    else mode = 0100000 | (mode ? mode : 0644);
    { struct linux_stat tmpst; memset(&tmpst,0,sizeof(tmpst)); stat_fix_drm(node, &tmpst);
      if (tmpst.st_mode) { mode = (u16)tmpst.st_mode;
        u32 rmaj = 226, rmin = (u32)(tmpst.st_rdev & 0xFF);
        memcpy(buf+128, &rmaj, 4); memcpy(buf+132, &rmin, 4); } }
    memcpy(buf+28,&mode,2);
    u32 nlink = 1; memcpy(buf+16,&nlink,4);
    u32 uid=0,gid=0; memcpy(buf+20,&uid,4); memcpy(buf+24,&gid,4);
    u64 size = node->size; memcpy(buf+40,&size,8);
    u64 blocks = (size+511)/512; memcpy(buf+48,&blocks,8);
    if (copy_to_user((void*)statxbuf, buf, sizeof(buf)) != 0) return -14;
    return 0;
}



static long sys_sendfile(trap_frame_t* frame, long out_fd, long in_fd, long offsetp, long count, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || out_fd<0||out_fd>=MAX_FDS||in_fd<0||in_fd>=MAX_FDS) return -9;
    if (!p->fds[in_fd].used || p->fds[in_fd].type != FD_TYPE_FILE) return -9;
    vfs_node_t* in = p->fds[in_fd].data.vnode;
    if (!in) return -9;
    /* stdout/stderr may be the console (no file vnode); sys_write has the
     * same convention.  sendfile(1, fd, ...) is what real coreutils/sfc
     * cat use, so it must work for the console too. */
    int out_console = (out_fd == 1 || out_fd == 2) &&
        (!p->fds[out_fd].used || p->fds[out_fd].data.vnode == NULL);
    vfs_node_t* out = NULL;
    if (!out_console) {
        if (!p->fds[out_fd].used || p->fds[out_fd].type != FD_TYPE_FILE) return -22;
        out = p->fds[out_fd].data.vnode;
        if (!out) return -9;
    }
    u64 off = p->fds[in_fd].pos;
    if (offsetp && is_user_pointer((void*)offsetp)) { copy_from_user(&off, (void*)offsetp, sizeof(off)); }
    u64 left = (u64)count; u64 total=0; u8 buf[512];
    while (left > 0) {
        u64 chunk = left > sizeof(buf) ? sizeof(buf) : left;
        i64 r = vfs_read(in, buf, chunk, off);
        if (r <= 0) break;
        i64 w;
        if (out_console) {
            for (i64 bi = 0; bi < r; bi++) print_char(buf[bi]);
            w = r;
        } else {
            w = vfs_write(out, buf, (u64)r, p->fds[out_fd].pos);
        }
        if (w <= 0) break;
        off += (u64)r; p->fds[out_fd].pos += (u64)w; total += (u64)w; left -= (u64)r;
        if ((u64)r < chunk) break;
    }
    if (offsetp && is_user_pointer((void*)offsetp)) copy_to_user((void*)offsetp, &off, sizeof(off));
    else p->fds[in_fd].pos = off;
    return (long)total;
}

static long sys_copy_file_range(trap_frame_t* f, long fd_in,long off_in,long fd_out,long off_out,long len,long flags) {
    (void)flags;
    return sys_sendfile(f, fd_out, fd_in, off_in ? off_in : off_out, len, 0, 0);
}

static long sys_fadvise64(trap_frame_t* f,long fd,long offset,long len,long advice,long a5,long a6){(void)f;(void)fd;(void)offset;(void)len;(void)advice;(void)a5;(void)a6; return 0;}
static long sys_stub_zero(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; return 0;}
static long sys_enosys(trap_frame_t* frame, long a1, long a2, long a3,
                       long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return -38;  /* ENOSYS */
}

static long sys_memfd_create(trap_frame_t* frame, long namep, long flags, long a3, long a4, long a5, long a6) {
    (void)frame; (void)namep; (void)flags; (void)a3; (void)a4; (void)a5; (void)a6;
    /* Minimal: create anonymous VFS temp node. Better memfd semantics pending. */
    char name[64] = "memfd";
    if (is_user_pointer((void*)namep)) copy_string_from_user(name, (const char*)namep, 63);
    vfs_node_t* n = vfs_create_node(name, VFS_FILE);
    if (!n) return -12;
    n->fs = vfs_get_ramfs_ops();
    process_t* p = sched_current();
    if (!p) { kfree(n); return -1; }
    for (int fd=0; fd<MAX_FDS; fd++) {
        if (!p->fds[fd].used) {
            p->fds[fd].used = 1;
            p->fds[fd].type = FD_TYPE_FILE;
            p->fds[fd].flags = 2; /* O_RDWR */
            p->fds[fd].pos = 0;
            p->fds[fd].data.vnode = n;
            return fd;
        }
    }
    kfree(n);
    return -24;
}

static long sys_fork(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* parent = sched_current();
    long r = sched_fork(frame);
    if (r > 0 && parent) {
        process_t* child = sched_find_by_pid((u32)r);
        if (child) vma_copy(parent->cr3, child->cr3);
    }
    return r;
}

static long sys_dup(trap_frame_t* frame, long oldfd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || oldfd < 0 || oldfd >= MAX_FDS || !p->fds[oldfd].used) return -9;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!p->fds[i].used) {
            p->fds[i] = p->fds[oldfd];
            p->fds[i].used = 1;
            p->fds[i].flags &= ~O_CLOEXEC;
            fd_entry_retain(&p->fds[i]);
            return i;
        }
    }
    return -24;
}

static long sys_dup2(trap_frame_t* frame, long oldfd, long newfd, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || oldfd < 0 || oldfd >= MAX_FDS || !p->fds[oldfd].used) return -9;
    if (newfd < 0 || newfd >= MAX_FDS) return -9;
    if (oldfd == newfd) return newfd;
    if (p->fds[newfd].used) sys_close(frame, newfd, 0, 0, 0, 0, 0);
    p->fds[newfd] = p->fds[oldfd];
    p->fds[newfd].used = 1;
    p->fds[newfd].flags &= ~O_CLOEXEC;
    fd_entry_retain(&p->fds[newfd]);
    return newfd;
}

static int resolve_dirfd_path(long dirfd, const char* path, char* out, u32 outsz) {
    return resolve_at_path(dirfd, path, 0, out, outsz);
}

static long sys_close_range(trap_frame_t* f,long first,long last,long flags,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -1;
    /* Linux: flags may carry CLOSE_RANGE_UNSHARE(2)|CLOSE_RANGE_CLOEXEC(4);
     * first/last are unsigned (callers pass ~0U for last). UNSHARE is a
     * no-op here: fd tables are already per-process. */
    if (flags & ~(long)6) return -22;
    u32 uf=(u32)first, ul=(u32)last;
    if (ul<uf) return -22;
    u32 hi = ul >= (u32)MAX_FDS ? (u32)MAX_FDS-1 : ul;
    if (flags & 4) {
        for(u32 fd=uf; fd<=hi; fd++) if(p->fds[fd].used) p->fds[fd].flags |= O_CLOEXEC;
        return 0;
    }
    for(u32 fd=uf; fd<=hi; fd++) if(p->fds[fd].used) sys_close(f,(long)fd,0,0,0,0,0);
    return 0;
}
static long sys_waitid(trap_frame_t* f,long which,long pid,long infop,long options,long rusage,long a6){
    (void)f;(void)rusage;(void)a6;
    int st=0; int id=(int)pid; int opt=(int)options;
    if (which==0) { id=-1; }
    else if (which==1) { }
    else if (which==2) { id = -id; }
    else return -22;
    int r=sched_waitpid(id,&st,opt);
    if (r>0 && infop && is_user_pointer((void*)infop)) {
        /* siginfo_t: si_signo@0, si_errno@4, si_code@8, then the child
         * union: si_pid@16, si_status@20 (raw exit code, not waitpid's
         * shifted form).  The old code left si_signo/si_code zero and
         * wrote the shifted status at offset 24, so WIFEXITED() and
         * WEXITSTATUS() on the result were both garbage. */
        u8 z[128]; memset(z,0,sizeof(z));
        int signo=17; /* SIGCHLD */ int code=1; /* CLD_EXITED */
        u32 pidv=(u32)r; int stv=(st&0xff);
        memcpy(z+0,&signo,4); memcpy(z+8,&code,4);
        memcpy(z+16,&pidv,4); memcpy(z+20,&stv,4);
        copy_to_user((void*)infop,z,sizeof(z));
    }
    return r<0 ? r : 0;
}
static long sys_execveat(trap_frame_t* f,long dirfd,long path,long argv,long envp,long flags,long a6){
    (void)flags;(void)a6;
    char pbuf[256]; if(copy_string_from_user(pbuf,(const char*)path,255)!=0) return -14;
    char full[512];
    dirfd = normalize_dirfd(dirfd);
    if(pbuf[0]=='/' || dirfd==-100) return sys_exec(f,(long)pbuf,argv,envp,0,0,0);
    int rr=resolve_dirfd_path(dirfd,pbuf,full,sizeof(full)); if(rr!=0) return rr;
    return sys_exec(f,(long)full,argv,envp,0,0,0);
}
static long sys_openat(trap_frame_t* frame, long dirfd, long path, long flags, long mode, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    char p_buf[256]; if(copy_string_from_user(p_buf,(const char*)path,255)!=0) return -14;
    char full[512];
    dirfd = normalize_dirfd(dirfd);
    if (p_buf[0]=='/') return sys_open(frame, (long)p_buf, flags, mode, 0, 0, 0);
    int rr=resolve_dirfd_path(dirfd,p_buf,full,sizeof(full));
    if(rr!=0) { return rr; }
    return sys_open(frame, (long)full, flags, mode, 0, 0, 0);
}
static long sys_openat2(trap_frame_t* f,long dirfd,long path,long how,long size,long a5,long a6){
    (void)size;(void)a5;(void)a6;
    u64 h[3]={0,0,0};
    if(how && copy_from_user(h,(void*)how,sizeof(h))!=0) return -14;
    return sys_openat(f,dirfd,path,(long)h[0],(long)h[1],0,0);
}

static long sys_newfstatat(trap_frame_t* frame, long dirfd, long path, long statbuf, long flags, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    char p_buf[256];
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -14;
    char full[512];
    int rr = resolve_at_path(dirfd, p_buf, (int)flags, full, sizeof(full));
    if (rr < 0) return rr;
    if (rr == 1) return sys_fstat(frame, dirfd, statbuf, 0,0,0,0);
    vfs_node_t* node = (flags & AT_SYMLINK_NOFOLLOW) ? vfs_resolve_path_nofollow(full) : vfs_resolve_path(full);
    if (!node) return -2;
    struct linux_stat st;
    memset(&st, 0, sizeof(st));
    u64 size; u32 mode; u8 is_dir;
    vfs_stat(node, &size, &mode, &is_dir);
    st.st_size = size;
    st.st_mode = mode | (is_dir ? 0040000 : (node->type == VFS_SYMLINK ? 0120000 : 0100000));
    st.st_nlink = 1;
    st.st_blksize = 4096;
    st.st_blocks = (size + 511) / 512;
    st.st_ino = (u64)node;
    stat_fix_drm(node, &st);
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -14;
    return 0;
}

static long sys_readv(trap_frame_t* frame, long fd, long iov, long iovcnt, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (iovcnt <= 0 || iovcnt > 1024) return -1;
    if (!is_user_pointer((void*)iov)) return -1;

    struct { u64 base; u64 len; } *user_iov = (void*)iov;
    long total = 0;

    for (int i = 0; i < iovcnt; i++) {
        struct { u64 base; u64 len; } ent;
        if (copy_from_user(&ent, &user_iov[i], sizeof(ent)) != 0) return -1;
        if (ent.len == 0) continue;

        long ret = sys_read(frame, fd, ent.base, ent.len, 0, 0, 0);
        if (ret < 0) return ret;
        total += ret;
        if ((u64)ret < ent.len) break;
    }

    return total;
}

static long sys_writev(trap_frame_t* frame, long fd, long iov, long iovcnt, long a4, long a5, long a6) {
    (void)a4; (void)a5; (void)a6;
    if (iovcnt <= 0 || iovcnt > 1024) return -22;

    if (!is_user_pointer((void*)iov)) return -14;

    struct { u64 base; u64 len; } *user_iov = (void*)iov;
    long total = 0;

    for (int i = 0; i < iovcnt; i++) {
        struct { u64 base; u64 len; } ent;
        if (copy_from_user(&ent, &user_iov[i], sizeof(ent)) != 0) return -14;
        if (ent.len == 0) continue;

        long ret = sys_write(frame, fd, ent.base, ent.len, 0, 0, 0);
        if (ret < 0) return ret;
        total += ret;
        if ((u64)ret < ent.len) break;
    }

    return total;
}

static long sys_dup3(trap_frame_t* frame, long oldfd, long newfd, long flags, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (oldfd == newfd) return -22;
    if (flags & ~O_CLOEXEC) return -22;
    process_t* p=sched_current();
    if(!p || oldfd<0 || oldfd>=MAX_FDS || !p->fds[oldfd].used) return -9;
    if(newfd<0 || newfd>=MAX_FDS) return -9;
    if(p->fds[newfd].used) sys_close(frame, newfd, 0, 0, 0, 0, 0);
    p->fds[newfd]=p->fds[oldfd];
    p->fds[newfd].used=1;
    p->fds[newfd].flags = (p->fds[newfd].flags & ~O_CLOEXEC) | ((int)flags & O_CLOEXEC);
    fd_entry_retain(&p->fds[newfd]);
    return newfd;
}

static long sys_clear(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    print_clear();
    return 0;
}

static long sys_setcolor(trap_frame_t* frame, long fg, long bg, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    print_setcolor((u8)fg, (u8)bg);
    return 0;
}

/* Linux uses 0..334; UTMS extensions live at 1000+.  The table type and size
 * live in syscall.h so feature modules can register their own entry points. */
static syscall_t syscall_table[SYSCALL_TABLE_SIZE];

void syscall_register(unsigned num, syscall_t fn) {
    if (num < SYSCALL_TABLE_SIZE) syscall_table[num] = fn;
}

#define POLLIN  0x0001
#define POLLOUT 0x0004

struct sys_pollfd {
    int fd;
    short events;
    short revents;
};

static long poll_core(struct sys_pollfd* kfds, long nfds, long timeout) {
    process_t* p = sched_current();
    u64 start = sched_uptime_ms();
    for (;;) {
        int ready = 0;
        for (int i = 0; i < nfds; i++) {
            kfds[i].revents = 0;
            int fd = kfds[i].fd;
            if (fd < 0) continue;
            if (p && fd >= 0 && fd < MAX_FDS && p->fds[fd].used) {
                if (p->fds[fd].type == 6) { int pi=(int)(unsigned long)p->fds[fd].data.vnode-1; if(pi>=0&&pi<MAX_PIPES){ if((kfds[i].events&1) && kpipes[pi].r!=kpipes[pi].w){kfds[i].revents|=1; ready++;} if(kpipes[pi].writers==0 && !(kfds[i].revents&16)){kfds[i].revents|=16; ready++;} } if((kfds[i].events&4)){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == 7) { if(kfds[i].events&4){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == 9) { eventfd_obj_t* eo=eventfd_get(p,fd); if((kfds[i].events&1) && eo && eo->count!=0){kfds[i].revents|=1; ready++;} if(kfds[i].events&4){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == 10){ timerfd_obj_t* o=timerfd_get(p,fd); if(o) timerfd_update(o); if(o && o->expirations>0 && (kfds[i].events&1)){kfds[i].revents|=1; ready++;} if(kfds[i].events&4){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == 11){ if(signalfd_pending_sig(p,fd) && (kfds[i].events&1)){kfds[i].revents|=1; ready++;} if(kfds[i].events&4){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == FD_TYPE_PTYM || p->fds[fd].type == FD_TYPE_PTYS) { pty_pair_t* pp=pty_of(&p->fds[fd]); if(pp){ int is_m=(p->fds[fd].type==FD_TYPE_PTYM); int avail=is_m?pp->tm_n:(pp->ts_n+pp->eof_pending); int peer_open=is_m?(pp->slave_open>0):(pp->master_open>0); int space=PTY_BUF_SZ-(is_m?pp->ts_n:pp->tm_n); short rr=0; if(kfds[i].events&1){ if(avail>0) rr|=1; if(!peer_open) rr|=16; } if((kfds[i].events&4)&&space>0) rr|=4; if(rr){ kfds[i].revents=rr; ready++; } } continue; }
                if (p->fds[fd].type == FD_TYPE_UNIX) { short re = unix_poll_fd(fd, kfds[i].events); if (re != 0) { kfds[i].revents = re; ready++; } continue; }
                if (p->fds[fd].type == FD_TYPE_KCHAN) { short re=0; if(kchan_poll_fd(p, fd, kfds[i].events, &re)){kfds[i].revents=re; ready++;} continue; }
                if (p->fds[fd].type == FD_TYPE_INOTIFY) { inotify_obj_t* o=inotify_get(p,fd); if((kfds[i].events&1) && o && o->count>0){kfds[i].revents|=1; ready++;} if(kfds[i].events&4){kfds[i].revents|=4; ready++;} continue; }
                if (p->fds[fd].type == FD_TYPE_DRM && p->fds[fd].data.vnode) {
                    extern int drm_events_pending(void);
                    if ((kfds[i].events & 1) && drm_events_pending()) { kfds[i].revents |= 1; ready++; }
                    if (kfds[i].events & 4) { kfds[i].revents |= 4; ready++; }
                    continue;
                }
                if ((p->fds[fd].type == FD_TYPE_FILE || p->fds[fd].type == FD_TYPE_DRM) && p->fds[fd].data.vnode) {
                    if (kfds[i].events & 1) { kfds[i].revents |= 1; ready++; }
                    if (kfds[i].events & 4) { kfds[i].revents |= 4; ready++; }
                    continue;
                }
            }
            if (fd == 0 && (kfds[i].events & 1) && keyboard_data_ready()) { kfds[i].revents |= 1; ready++; }
            if ((fd == 1 || fd == 2) && (kfds[i].events & 4)) { kfds[i].revents |= 4; ready++; }
        }
        if (ready > 0) return ready;
        if (timeout == 0) break;
        if (timeout > 0) {
            u64 now = sched_uptime_ms();
            if ((long)(now - start) >= timeout) break;
        }
        if (p && p->pending_signal) { int sig=p->pending_signal; p->pending_signal=0; sched_exit(128 + sig); }
        sched_sleep(10);
    }
    return 0;
}

static long sys_poll(trap_frame_t* frame, long fds, long nfds, long timeout, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (nfds < 0) return -22;
    if (nfds > MAX_FDS) nfds = MAX_FDS;
    if (nfds > 0 && !is_user_pointer((void*)fds)) return -14;
    struct sys_pollfd kfds[MAX_FDS];
    if (nfds > 0 && copy_from_user(kfds, (void*)fds, nfds * sizeof(struct sys_pollfd)) != 0) return -14;
    long ret = poll_core(kfds, nfds, timeout);
    if (nfds > 0 && copy_to_user((void*)fds, kfds, nfds * sizeof(struct sys_pollfd)) != 0) return -14;
    return ret;
}

#define FD_SET_BYTES 128
/* select(2)/pselect6(2) on top of the poll core: translate fd_set bitmaps
 * to pollfd entries and back.  nfds is capped at FD_SETSIZE. */
static long select_common(long nfds, long rfds, long wfds, long efds, long timeout_ms) {
    if (nfds < 0 || nfds > 1024) return -22;
    u8 rset[FD_SET_BYTES], wset[FD_SET_BYTES], eset[FD_SET_BYTES];
    int hr = rfds != 0, hw = wfds != 0, he = efds != 0;
    memset(rset, 0, sizeof(rset)); memset(wset, 0, sizeof(wset)); memset(eset, 0, sizeof(eset));
    if (hr && copy_from_user(rset, (void*)rfds, FD_SET_BYTES) != 0) return -14;
    if (hw && copy_from_user(wset, (void*)wfds, FD_SET_BYTES) != 0) return -14;
    if (he && copy_from_user(eset, (void*)efds, FD_SET_BYTES) != 0) return -14;
    struct sys_pollfd kfds[MAX_FDS];
    int n = 0;
    for (long fd = 0; fd < nfds && n < MAX_FDS; fd++) {
        int ev = 0;
        if (hr && (rset[fd >> 3] & (1 << (fd & 7)))) ev |= 1;
        if (hw && (wset[fd >> 3] & (1 << (fd & 7)))) ev |= 4;
        if (he && (eset[fd >> 3] & (1 << (fd & 7)))) ev |= 2;
        if (ev) { kfds[n].fd = (int)fd; kfds[n].events = (short)ev; kfds[n].revents = 0; n++; }
    }
    long ret = poll_core(kfds, n, timeout_ms);
    if (ret < 0) return ret;
    memset(rset, 0, sizeof(rset)); memset(wset, 0, sizeof(wset)); memset(eset, 0, sizeof(eset));
    long count = 0;
    for (int i = 0; i < n; i++) {
        int fd = kfds[i].fd; short re = kfds[i].revents; int any = 0;
        if (re & (1 | 8 | 16)) { if (hr) rset[fd >> 3] |= (u8)(1 << (fd & 7)); any = 1; }
        if (re & 4) { if (hw) wset[fd >> 3] |= (u8)(1 << (fd & 7)); any = 1; }
        if (re & 2) { if (he) eset[fd >> 3] |= (u8)(1 << (fd & 7)); any = 1; }
        if (any) count++;
    }
    if (hr && copy_to_user((void*)rfds, rset, FD_SET_BYTES) != 0) return -14;
    if (hw && copy_to_user((void*)wfds, wset, FD_SET_BYTES) != 0) return -14;
    if (he && copy_to_user((void*)efds, eset, FD_SET_BYTES) != 0) return -14;
    return count;
}

static long sys_select(trap_frame_t* frame, long nfds, long rfds, long wfds, long efds, long tv, long a6) {
    (void)frame; (void)a6;
    long timeout = -1;
    if (tv && is_user_pointer((void*)tv)) {
        long tvv[2] = {0, 0};
        if (copy_from_user(tvv, (void*)tv, 16) != 0) return -14;
        timeout = tvv[0] * 1000 + tvv[1] / 1000;
    }
    return select_common(nfds, rfds, wfds, efds, timeout);
}

static long sys_pselect6(trap_frame_t* frame, long nfds, long rfds, long wfds, long efds, long tsp, long sig) {
    (void)frame; (void)sig;
    long timeout = -1;
    if (tsp && is_user_pointer((void*)tsp)) {
        long ts[2] = {0, 0};
        if (copy_from_user(ts, (void*)tsp, 16) != 0) return -14;
        timeout = ts[0] * 1000 + ts[1] / 1000000;
    }
    return select_common(nfds, rfds, wfds, efds, timeout);
}

static long sys_ppoll(trap_frame_t* frame, long fds, long nfds, long tsp, long sigmask, long sigsetsize, long a6) {
    (void)sigmask; (void)sigsetsize; (void)a6;
    long timeout = -1;
    if (tsp && is_user_pointer((void*)tsp)) {
        long ts[2] = {0,0};
        if (copy_from_user(ts, (void*)tsp, sizeof(ts)) != 0) return -14;
        timeout = ts[0] * 1000 + ts[1] / 1000000;
    }
    return sys_poll(frame, fds, nfds, timeout, 0, 0, 0);
}

static long sys_bind(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    struct { u16 fam; char path[108]; } un;
    memset(&un, 0, sizeof(un));
    u64 n = (u64)addrlen;
    if (n == 0 || n > sizeof(un)) n = sizeof(un);
    if (copy_from_user(&un, (void*)addr, n) != 0) return -1;
    un.path[sizeof(un.path) - 1] = 0;
    return unix_bind(fd, un.path);
}

static long sys_listen(trap_frame_t* frame, long fd, long backlog, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    return unix_listen(fd, backlog);
}

/* Shared accept logic: flags is the accept4() flags word (0 for accept()).
 * The accepted peer is unnamed in our socket model, so a supplied peer
 * address buffer gets sa_family=AF_UNIX and *addrlen=sizeof(sa_family_t),
 * matching Linux for an unbound (e.g. socketpair/connected) peer. */
static long sys_accept_common(long fd, long addr, long addrlen, long flags) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -22;
    if (flags & ~(long)(UTMS_SOCK_FLAG_BITS | UTMS_SOCK_CLOEXEC_BITS)) return -22; /* EINVAL */
    if (addr && !addrlen) return -22; /* EINVAL */
    int nfd = unix_accept_flags((int)fd, (int)flags);
    if (nfd < 0 && addr) return nfd;
    if (nfd >= 0 && addr && is_user_pointer((void*)addr)) {
        u16 fam = 1; /* AF_UNIX */
        u32 len = 2;
        if (copy_to_user((void*)addr, &fam, 2) != 0) return -14;
        if (copy_to_user((void*)addrlen, &len, 4) != 0) return -14;
    }
    return nfd;
}
static long sys_accept(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    return sys_accept_common(fd, addr, addrlen, 0);
}
static long sys_accept4(trap_frame_t* frame, long fd, long addr, long addrlen, long flags, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    return sys_accept_common(fd, addr, addrlen, flags);
}

/* getsockname/getpeername for AF_UNIX: sockaddr_un { u16 family; char path[108] }.
 * An unnamed socket reports *addrlen == 2 (family only), like Linux. */
static long sys_sock_name_common(long fd, long addr, long addrlen, int peer) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -95; /* EOPNOTSUPP */
    if (!addr || !is_user_pointer((void*)addr)) return -14;
    char path[108];
    int plen = unix_sock_name((int)fd, path, peer);
    if (plen < 0) return -9;
    u32 cap = 0;
    if (addrlen && is_user_pointer((void*)addrlen)) {
        if (copy_from_user(&cap, (void*)addrlen, 4) != 0) return -14;
    }
    u32 total = 2 + (u32)plen;
    u32 to_copy = cap ? cap : total;
    if (to_copy > total) to_copy = total;
    if (to_copy >= 2) {
        u16 fam = 1;
        if (copy_to_user((void*)addr, &fam, 2) != 0) return -14;
        if (to_copy > 2 && copy_to_user((void*)(addr + 2), path, to_copy - 2) != 0) return -14;
    }
    if (addrlen && is_user_pointer((void*)addrlen)) {
        if (copy_to_user((void*)addrlen, &total, 4) != 0) return -14;
    }
    return 0;
}
static long sys_getsockname(trap_frame_t* f,long fd,long addr,long addrlen,long a4,long a5,long a6){(void)f;(void)a4;(void)a5;(void)a6; return sys_sock_name_common(fd,addr,addrlen,0);}
static long sys_getpeername(trap_frame_t* f,long fd,long addr,long addrlen,long a4,long a5,long a6){(void)f;(void)a4;(void)a5;(void)a6; return sys_sock_name_common(fd,addr,addrlen,1);}

/* getsockopt/setsockopt for AF_UNIX sockets. Value options are fixed
 * defaults (we have one socket buffer size); SO_PEERCRED reports the
 * recorded creator pid of the peer (uid/gid are 0 in the single-user
 * model). Unknown options follow Linux: ENOPROTOOPT. */
#define UTMS_SO_ERROR     4
#define UTMS_SO_TYPE      3
#define UTMS_SO_SNDBUF    7
#define UTMS_SO_RCVBUF    8
#define UTMS_SO_PASSCRED  16
#define UTMS_SO_PEERCRED  17
static long sys_getsockopt(trap_frame_t* f,long fd,long level,long optname,long optval,long optlenp,long a6){
    (void)f; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -88; /* ENOTSOCK */
    if (level != 1) return -92; /* ENOPROTOOPT (only SOL_SOCKET) */
    if (!optval || !optlenp) return -14;
    int ulen = 0;
    if (copy_from_user(&ulen, (void*)optlenp, 4) != 0) return -14;
    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return -9;
    int iv = 0;
    const void *src = &iv;
    u64 slen = 4;
    int ucred[3] = {0, 0, 0};
    switch (optname) {
        case UTMS_SO_TYPE: iv = sock->sock_type ? sock->sock_type : 1; break;
        case UTMS_SO_ERROR: iv = 0; break;
        case UTMS_SO_SNDBUF: iv = UNIX_BUF_SIZE; break;
        case UTMS_SO_RCVBUF: iv = UNIX_BUF_SIZE; break;
        case UTMS_SO_PASSCRED: iv = 0; break;
        case UTMS_SO_PEERCRED:
            ucred[0] = sock->peer_pid; ucred[1] = 0; ucred[2] = 0;
            src = ucred; slen = sizeof(ucred);
            break;
        default: return -92; /* ENOPROTOOPT */
    }
    if ((u64)ulen < slen) slen = (u64)ulen;
    if (slen && copy_to_user((void*)optval, src, slen) != 0) return -14;
    int olen = (int)slen;
    if (copy_to_user((void*)optlenp, &olen, 4) != 0) return -14;
    return 0;
}

static long sys_setsockopt(trap_frame_t* f,long fd,long level,long optname,long optval,long optlen,long a6){
    (void)f; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -88; /* ENOTSOCK */
    if (level != 1) return -92; /* ENOPROTOOPT */
    switch (optname) {
        case 2: /* SO_REUSEADDR */
        case 6: /* SO_BROADCAST */
        case UTMS_SO_SNDBUF:
        case UTMS_SO_RCVBUF:
        case UTMS_SO_PASSCRED:
        case 10: /* SO_OOBINLINE */
            break;  /* accepted and ignored: fixed buffer/single-user model */
        default: return -92; /* ENOPROTOOPT */
    }
    if (optval && optlen > 0) {
        u8 tmp[16];
        u64 n = (u64)optlen < sizeof(tmp) ? (u64)optlen : sizeof(tmp);
        if (copy_from_user(tmp, (void*)optval, n) != 0) return -14;
    }
    return 0;
}
static long sys_shutdown(trap_frame_t* f,long fd,long how,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -95; /* EOPNOTSUPP */
    int r = unix_shutdown((int)fd, (int)how);
    return r < 0 ? -22 : r;
}

static long sys_symlink(trap_frame_t* frame, long target, long linkpath, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    char t_buf[256], l_buf[256];
    if (copy_string_from_user(t_buf, (const char*)target, 255) != 0) return -1;
    if (copy_string_from_user(l_buf, (const char*)linkpath, 255) != 0) return -1;
    return vfs_symlink(t_buf, l_buf);
}

static long sys_readlink(trap_frame_t* frame, long path, long buf, long size, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    char p_buf[256], k_buf[256];
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -14;
    if ((u64)size > 4096) size = 4096;
    process_t* p = sched_current();
    if (p) {
        char selfexe[32]; snprintf(selfexe,sizeof(selfexe),"/proc/%d/exe",(int)p->pid);
        if (strcmp(p_buf, "/proc/self/exe") == 0 || strcmp(p_buf, selfexe) == 0) {
            const char* name = p->exe_path[0] ? p->exe_path : (p->name[0] ? p->name : "/init");
            char abs[256];
            if (name[0] == '/') { strncpy(abs, name, 255); abs[255]=0; }
            else { abs[0]='/'; strncpy(abs+1, name, 254); abs[255]=0; }
            u64 n = strlen(abs);
            if (n > (u64)size) n = (u64)size; /* Linux readlink does not append NUL */
            if (copy_to_user((void*)buf, abs, n) != 0) return -14;
            return (long)n;
        }
    }
    int res = vfs_readlink(p_buf, k_buf, 256);
    if (res < 0) return res;
    if ((u64)res > (u64)size) res = (int)size;
    if (copy_to_user((void*)buf, k_buf, (u64)res) != 0) return -14;
    return res;
}

static long sys_readlinkat(trap_frame_t* frame, long dirfd, long path, long buf, long bufsiz, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    char p_buf[256];
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -14;
    if ((u64)bufsiz > 4096) bufsiz = 4096;
    char full[512];
    const char *use = p_buf;
    if (p_buf[0] == '\0' && (int)dirfd != -100) {
        /* AT_EMPTY_PATH-ish best-effort: /proc/self/fd/dirfd */
        snprintf(full, sizeof(full), "/proc/self/fd/%ld", dirfd);
        use = full;
    } else if (p_buf[0] != '/' && (int)dirfd != -100) {
        int rr = resolve_dirfd_path(dirfd, p_buf, full, sizeof(full));
        if (rr != 0) return rr;
        use = full;
    }
    process_t* p = sched_current();
    if (p) {
        char selfexe[32]; snprintf(selfexe,sizeof(selfexe),"/proc/%d/exe",(int)p->pid);
        if (strcmp(use, "/proc/self/exe") == 0 || strcmp(use, selfexe) == 0) {
            const char* name = p->exe_path[0] ? p->exe_path : (p->name[0] ? p->name : "/init");
            char abs[256]; if (name[0]=='/') { strncpy(abs,name,255); abs[255]=0; } else { abs[0]='/'; strncpy(abs+1,name,254); abs[255]=0; }
            u64 n=strlen(abs); if(n>(u64)bufsiz) n=(u64)bufsiz; if(copy_to_user((void*)buf,abs,n)!=0) return -14; return (long)n;
        }
    }
    char k_buf[256];
    int res = vfs_readlink(use, k_buf, 256);
    if (res < 0) return res;
    if ((u64)res > (u64)bufsiz) res = (int)bufsiz;
    if (copy_to_user((void*)buf, k_buf, (u64)res) != 0) return -14;
    return res;
}

static long sys_faccessat(trap_frame_t* frame, long dirfd, long path, long mode, long flags, long a5, long a6) {
    (void)frame;(void)mode;(void)a5;(void)a6;
    char p_buf[256];
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -14;
    char full[512];
    int rr = resolve_at_path(dirfd, p_buf, (int)flags, full, sizeof(full));
    if (rr < 0) return rr;
    vfs_node_t* n = NULL;
    if (rr == 1) {
        process_t* p=sched_current();
        if (!p || dirfd<0 || dirfd>=MAX_FDS || !p->fds[dirfd].used) return -9;
        return 0;
    }
    n = (flags & AT_SYMLINK_NOFOLLOW) ? vfs_resolve_path_nofollow(full) : vfs_resolve_path(full);
    if (!n) return -2;
    return 0;
}

static long sys_pread64(trap_frame_t* frame, long fd, long buf, long count, long offset, long a5, long a6) {
    (void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    if(p->fds[fd].type!=FD_TYPE_FILE||!p->fds[fd].data.vnode) return -9;
    u8* tmp=kmalloc((u64)count); if(!tmp) return -12;
    long r = vfs_read(p->fds[fd].data.vnode, tmp, (u64)count, (u64)offset);
    if(r>0){ if(copy_to_user((void*)buf,tmp,(u64)r)!=0){kfree(tmp); return -14;} }
    kfree(tmp);
    return r;
}
static long sys_pwrite64(trap_frame_t* frame, long fd, long buf, long count, long offset, long a5, long a6) {
    (void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    if(p->fds[fd].type!=FD_TYPE_FILE||!p->fds[fd].data.vnode) return -9;
    if(!is_user_pointer((void*)buf)) return -14;
    if(count < 0 || offset < 0) return -22;
    /* Copy in chunks: vfs_write must never dereference the user pointer
     * directly (it runs under kernel CR3, where user VA reads garbage). */
    u64 done = 0;
    while (done < (u64)count) {
        u64 chunk = (u64)count - done;
        if (chunk > 65536) chunk = 65536;
        u8* tmp = kmalloc(chunk);
        if (!tmp) return done ? (long)done : -12;
        if (copy_from_user(tmp, (void*)(buf + done), chunk) != 0) { kfree(tmp); return done ? (long)done : -14; }
        long r = vfs_write(p->fds[fd].data.vnode, tmp, chunk, (u64)offset + done);
        kfree(tmp);
        if (r < 0) return done ? (long)done : r;
        done += (u64)r;
        if ((u64)r < chunk) break;
    }
    return (long)done;
}

static long sys_uname(trap_frame_t* frame, long buf, long a2, long a3, long a4, long a5, long a6) {
    (void)frame;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    struct { char sysname[65]; char nodename[65]; char release[65]; char version[65]; char machine[65]; char domainname[65]; } u;
    memset(&u,0,sizeof(u));
    strcpy(u.sysname,"UTMS7"); strcpy(u.nodename,"utms7"); strcpy(u.release,"utms7-" UTMS_VERSION_STRING); strcpy(u.version,"#1"); strcpy(u.machine,"x86_64");
    if(copy_to_user((void*)buf,&u,sizeof(u))!=0) return -14;
    return 0;
}

static int resolve_at(int dirfd, const char* path, char* out, u32 outsz) {
    if (!path || !out) return -14;
    if (path[0]=='/' || dirfd==-100) { strncpy(out,path,outsz-1); out[outsz-1]=0; return 0; }
    process_t* p=sched_current();
    vfs_node_t* base=(dirfd>=0&&dirfd<MAX_FDS&&p&&p->fds[dirfd].used&&p->fds[dirfd].type==FD_TYPE_FILE)?p->fds[dirfd].data.vnode:NULL;
    if (base) { char bp[512]; if(vfs_node_path(base,bp,sizeof(bp))==0){ snprintf(out,outsz,"%s/%s",bp,path); return 0; } }
    snprintf(out,outsz,"/%s",path);
    return 0;
}
static long sys_fchmodat(trap_frame_t*,long,long,long,long,long,long);
static long sys_chmod(trap_frame_t* frame,long path,long mode,long a3,long a4,long a5,long a6){
    return sys_fchmodat(frame, -100 /* AT_FDCWD */, path, mode, 0, a5, a6);
}
static long sys_fchmodat(trap_frame_t* frame,long dirfd,long path,long mode,long flags,long a5,long a6){
    (void)frame;(void)flags;(void)a5;(void)a6;
    if(!is_user_pointer((void*)path)) return -14;
    char pb[256], full[512]; if(copy_string_from_user(pb,(const char*)path,255)!=0) return -14;
    if(resolve_at((int)dirfd,pb,full,sizeof(full))!=0) return -14;
    return vfs_chmod(full,(u32)mode);
}
static long sys_fchownat(trap_frame_t* frame,long dirfd,long path,long uid,long gid,long flags,long a6){
    (void)frame;(void)flags;(void)a6;
    if(!is_user_pointer((void*)path)) return -14;
    char pb[256], full[512]; if(copy_string_from_user(pb,(const char*)path,255)!=0) return -14;
    if(resolve_at((int)dirfd,pb,full,sizeof(full))!=0) return -14;
    return vfs_chown(full,(u32)uid,(u32)gid);
}
/* fchmod/fchown/fchdir operate on the fd's node directly (via its path,
 * the same route sys_fchmodat/sys_fchownat take).  chown/lchown are
 * path-based; in the single-user model vfs_chown is a validating no-op. */
static long sys_fchmod(trap_frame_t* frame,long fd,long mode,long a3,long a4,long a5,long a6){
    (void)frame;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    if(p->fds[fd].type!=FD_TYPE_FILE||!p->fds[fd].data.vnode) return -22;
    char full[512]; if(vfs_node_path(p->fds[fd].data.vnode,full,sizeof(full))!=0) return -22;
    return vfs_chmod(full,(u32)mode);
}
static long sys_fchown(trap_frame_t* frame,long fd,long uid,long gid,long a4,long a5,long a6){
    (void)frame;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    if(p->fds[fd].type!=FD_TYPE_FILE||!p->fds[fd].data.vnode) return -22;
    char full[512]; if(vfs_node_path(p->fds[fd].data.vnode,full,sizeof(full))!=0) return -22;
    return vfs_chown(full,(u32)uid,(u32)gid);
}
static long sys_chown_common(long path,long uid,long gid){
    char pb[256]; if(copy_string_from_user(pb,(const char*)path,255)!=0) return -14;
    return vfs_chown(pb,(u32)uid,(u32)gid);
}
static long sys_chown(trap_frame_t* f,long path,long uid,long gid,long a4,long a5,long a6){(void)f;(void)a4;(void)a5;(void)a6; return sys_chown_common(path,uid,gid);}
static long sys_lchown(trap_frame_t* f,long path,long uid,long gid,long a4,long a5,long a6){(void)f;(void)a4;(void)a5;(void)a6; return sys_chown_common(path,uid,gid);}
static long sys_fchdir(trap_frame_t* frame,long fd,long a2,long a3,long a4,long a5,long a6){
    (void)frame;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    if(p->fds[fd].type!=FD_TYPE_FILE||!p->fds[fd].data.vnode) return -20;
    char full[512]; if(vfs_node_path(p->fds[fd].data.vnode,full,sizeof(full))!=0) return -20;
    if(!vfs_isdir(full)) return -20; /* ENOTDIR */
    fs_set_current_dir(full);
    return 0;
}
static long sys_setsid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -1;
    sched_set_process_pgid((int)p->pid,(u32)p->pid);
    return (long)p->pid;
}
static long sys_getpgid(trap_frame_t* f,long pid,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* cur=sched_current(); if(!cur) return -3;
    if((int)pid==0||(int)pid==(int)cur->pid) return (long)cur->pgid;
    extern process_t* sched_find_by_pid(u32);
    process_t* t=sched_find_by_pid((u32)pid);
    return t ? (long)t->pgid : -3; /* ESRCH */
}
static long sys_pause(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    for(;;){
        if(signal_interruptible(p)) return -4; /* EINTR */
        sched_sleep(10);
    }
}
static long sys_linkat(trap_frame_t* frame,long olddirfd,long oldpath,long newdirfd,long newpath,long flags,long a6){
    (void)frame;(void)a6;
    if(!is_user_pointer((void*)oldpath)||!is_user_pointer((void*)newpath)) return -14;
    char ob[256],nb[256],of[512],nf[512];
    if(copy_string_from_user(ob,(const char*)oldpath,255)!=0) return -14;
    if(copy_string_from_user(nb,(const char*)newpath,255)!=0) return -14;
    if(resolve_at((int)olddirfd,ob,of,sizeof(of))!=0) return -14;
    if(resolve_at((int)newdirfd,nb,nf,sizeof(nf))!=0) return -14;
    if (flags & 0x100) return vfs_symlink(ob,nf); /* AT_SYMLINK_FOLLOW not handled; AT_SYMLINK_FOLLOW? no, symlinkat handled separately */
    return vfs_link(of,nf);
}
static long sys_link(trap_frame_t* frame, long oldpath, long newpath, long a3, long a4, long a5, long a6){
    (void)a3;(void)a4;(void)a5;
    return sys_linkat(frame, -100, oldpath, -100, newpath, 0, a6);
}
static long sys_renameat2(trap_frame_t* frame, long olddirfd, long oldpath, long newdirfd, long newpath, long flags, long a6) {
    (void)frame;(void)flags;(void)a6;
    char ob[256],nb[256],of[512],nf[512];
    if(copy_string_from_user(ob,(const char*)oldpath,255)!=0) return -14;
    if(copy_string_from_user(nb,(const char*)newpath,255)!=0) return -14;
    if(resolve_at((int)olddirfd,ob,of,sizeof(of))!=0) return -14;
    if(resolve_at((int)newdirfd,nb,nf,sizeof(nf))!=0) return -14;
    return vfs_rename(of,nf);
}
static long sys_symlinkat(trap_frame_t* frame, long target, long newdirfd, long linkpath, long a4, long a5, long a6) {
    (void)frame;(void)a4;(void)a5;(void)a6;
    char tgt[256],lp[256],full[512];
    if(copy_string_from_user(tgt,(const char*)target,255)!=0) return -14;
    if(copy_string_from_user(lp,(const char*)linkpath,255)!=0) return -14;
    if(resolve_at((int)newdirfd,lp,full,sizeof(full))!=0) return -14;
    return vfs_symlink(tgt,full);
}
static long sys_unlinkat(trap_frame_t* frame,long dirfd,long path,long flags,long a4,long a5,long a6){
    (void)frame;(void)a4;(void)a5;(void)a6;
    if(!is_user_pointer((void*)path)) return -14;
    char pb[256], full[512]; if(copy_string_from_user(pb,(const char*)path,255)!=0) return -14;
    if(resolve_at((int)dirfd,pb,full,sizeof(full))!=0) return -14;
    if(flags & 0x200) return vfs_rmdir(full); /* AT_REMOVEDIR */
    return vfs_unlink(full);
}
static long sys_mkdirat(trap_frame_t* frame,long dirfd,long path,long mode,long a4,long a5,long a6){
    (void)frame;(void)a4;(void)a5;(void)a6;
    if(!is_user_pointer((void*)path)) return -14;
    char pb[256], full[512]; if(copy_string_from_user(pb,(const char*)path,255)!=0) return -14;
    if(resolve_at((int)dirfd,pb,full,sizeof(full))!=0) return -14;
    return vfs_mkdir(full,(u32)mode);
}
static long sys_getuid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; process_t* p=sched_current(); return p?(long)p->uid:0;}
static long sys_getgid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; process_t* p=sched_current(); return p?(long)p->gid:0;}
static long sys_geteuid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; process_t* p=sched_current(); return p?(long)p->euid:0;}
/* Credential model: UTMS7 is single-privilege by design - ids are
 * stored per-process and reported honestly (getuid/setuid/getresuid,
 * /proc status), but any id is accepted from any process (there is
 * no privilege boundary to enforce). Args are normalized through
 * (int) casts: 32-bit uid_t arrives zero-extended, -1 = unchanged. */
static long sys_getres_id(trap_frame_t* f,long p1,long p2,long p3,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    /* Distinguished by caller via separate wrappers below storing
     * into a thread-local-ish selector is fragile; instead the two
     * entry points are sys_getresuid/sys_getresgid. */
    (void)p1;(void)p2;(void)p3;
    return -38; /* replaced by wrappers */
}
static long sys_getegid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; process_t* p=sched_current(); return p?(long)p->egid:0;}
static long sys_getresuid(trap_frame_t* f,long p1,long p2,long p3,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    u32 r=p->uid, e=p->euid, sv=p->suid;
    if(p1 && copy_to_user((void*)p1,&r,4)!=0) return -14;
    if(p2 && copy_to_user((void*)p2,&e,4)!=0) return -14;
    if(p3 && copy_to_user((void*)p3,&sv,4)!=0) return -14;
    return 0;
}
static long sys_getresgid(trap_frame_t* f,long p1,long p2,long p3,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    u32 r=p->gid, e=p->egid, sv=p->sgid;
    if(p1 && copy_to_user((void*)p1,&r,4)!=0) return -14;
    if(p2 && copy_to_user((void*)p2,&e,4)!=0) return -14;
    if(p3 && copy_to_user((void*)p3,&sv,4)!=0) return -14;
    return 0;
}
/* Linux-style credential transition rules (single-privilege kernel:
 * root (euid 0) may set anything; others may only cycle among their
 * real/effective/saved ids). Callers map !ok to -EPERM. */
static int cred_target_ok(process_t* p, int v, int is_uid, int which) {
    /* which: 0=real 1=eff 2=saved. -1 (unchanged) always ok.
     * Returns 1 when the target is permitted, 0 otherwise. */
    if (v < 0) return 1;
    if (p->euid == 0) return 1;
    u32 real = is_uid ? p->uid : p->gid;
    u32 eff = is_uid ? p->euid : p->egid;
    u32 saved = is_uid ? p->suid : p->sgid;
    if (which == 0) return (u32)v == real || (u32)v == eff;
    if (which == 1) return (u32)v == real || (u32)v == eff || (u32)v == saved;
    return (u32)v == real || (u32)v == eff || (u32)v == saved;
}
static long sys_setuid(trap_frame_t* f,long id,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    int v=(int)id;
    if(v<0) return 0;
    if(!cred_target_ok(p,v,1,1)) return -1;
    if(p->euid==0){ p->uid=(u32)v; p->suid=(u32)v; }
    p->euid=(u32)v;
    return 0;
}
static long sys_setgid(trap_frame_t* f,long id,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    int v=(int)id;
    if(v<0) return 0;
    if(!cred_target_ok(p,v,0,1)) return -1;
    if(p->egid==0){ p->gid=(u32)v; p->sgid=(u32)v; }
    p->egid=(u32)v;
    return 0;
}
static long sys_setreuid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    if(!cred_target_ok(p,(int)a1,1,0) || !cred_target_ok(p,(int)a2,1,1)) return -1;
    if((int)a1>=0) p->uid=(u32)(int)a1;
    if((int)a2>=0){ p->euid=(u32)(int)a2; p->suid=p->euid; }
    return 0;
}
static long sys_setregid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    if(!cred_target_ok(p,(int)a1,0,0) || !cred_target_ok(p,(int)a2,0,1)) return -1;
    if((int)a1>=0) p->gid=(u32)(int)a1;
    if((int)a2>=0){ p->egid=(u32)(int)a2; p->sgid=p->egid; }
    return 0;
}
static long sys_setresuid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    if(!cred_target_ok(p,(int)a1,1,0) || !cred_target_ok(p,(int)a2,1,1) || !cred_target_ok(p,(int)a3,1,2)) return -1;
    if((int)a1>=0) p->uid=(u32)(int)a1;
    if((int)a2>=0) p->euid=(u32)(int)a2;
    if((int)a3>=0) p->suid=(u32)(int)a3;
    return 0;
}
static long sys_setresgid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)f;(void)a5;(void)a6;
    process_t* p=sched_current(); if(!p) return -3;
    if(!cred_target_ok(p,(int)a1,0,0) || !cred_target_ok(p,(int)a2,0,1) || !cred_target_ok(p,(int)a3,0,2)) return -1;
    if((int)a1>=0) p->gid=(u32)(int)a1;
    if((int)a2>=0) p->egid=(u32)(int)a2;
    if((int)a3>=0) p->sgid=(u32)(int)a3;
    return 0;
}
/* dma-buf: PRIME fd registry. The fd holds the GEM handle in pos;
 * the GEM buffer itself owns the backing (lifetime via GEM_CLOSE). */
int utms_fd_alloc_dmabuf(u32 handle) {
    process_t* p = sched_current(); if (!p) return -1;
    for (int i = 3; i < MAX_FDS; i++) {
        if (!p->fds[i].used) {
            p->fds[i].used = 1; p->fds[i].type = FD_TYPE_DMABUF;
            p->fds[i].data.vnode = NULL; p->fds[i].pos = handle; p->fds[i].flags = 0;
            return i;
        }
    }
    return -1;
}
int utms_fd_dmabuf_handle(int fd) {
    process_t* p = sched_current(); if (!p) return -1;
    if (fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != FD_TYPE_DMABUF) return -1;
    return (int)p->fds[fd].pos;
}

static long sys_inotify_init1(trap_frame_t*f,long flags,long a2,long a3,long a4,long a5,long a6){
    (void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -3;
    int oi=-1; for(int i=0;i<MAX_INOTIFY;i++) if(!inotifies[i].used){oi=i;break;}
    if(oi<0) return -24;
    int fd=-1; for(int i=3;i<MAX_FDS;i++) if(!p->fds[i].used){fd=i;break;}
    if(fd<0) return -24;
    memset(&inotifies[oi],0,sizeof(inotifies[oi]));
    inotifies[oi].used=1; inotifies[oi].refs=1; inotifies[oi].next_wd=1;
    p->fds[fd].used=1; p->fds[fd].type=FD_TYPE_INOTIFY;
    p->fds[fd].data.vnode=(vfs_node_t*)(unsigned long)(oi+1);
    p->fds[fd].pos=0; p->fds[fd].flags=(int)flags;
    return fd;
}
static long sys_inotify_init(trap_frame_t*f,long a1,long a2,long a3,long a4,long a5,long a6){
    (void)a1;
    return sys_inotify_init1(f,0,a2,a3,a4,a5,a6);
}
static long sys_inotify_add_watch(trap_frame_t*f,long fd_,long pathp,long mask,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -9;
    inotify_obj_t* o=inotify_get(p,(int)fd_); if(!o) return -9;
    if(!pathp || !is_user_pointer((void*)pathp)) return -14;
    char path[256];
    if(copy_string_from_user(path,(const char*)pathp,255)!=0) return -14;
    vfs_node_t* node=vfs_resolve_path(path);
    if(!node) return -2;
    for(int i=0;i<INOTIFY_MAX_WATCH;i++){
        if(o->watches[i].used && o->watches[i].node==node){ o->watches[i].mask=(u32)mask; return o->watches[i].wd; }
    }
    for(int i=0;i<INOTIFY_MAX_WATCH;i++){
        if(!o->watches[i].used){
            o->watches[i].used=1; o->watches[i].wd=o->next_wd++; o->watches[i].mask=(u32)mask; o->watches[i].node=node;
            return o->watches[i].wd;
        }
    }
    return -28;
}
static long sys_inotify_rm_watch(trap_frame_t*f,long fd_,long wd,long a4,long a5,long a6,long a7){ (void)a7;
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t*p=sched_current(); if(!p) return -9;
    inotify_obj_t* o=inotify_get(p,(int)fd_); if(!o) return -9;
    for(int i=0;i<INOTIFY_MAX_WATCH;i++){
        if(o->watches[i].used && o->watches[i].wd==(int)wd){
            inotify_enqueue(o, o->watches[i].wd, IN_IGNORED_MASK, "");
            memset(&o->watches[i],0,sizeof(o->watches[i]));
            return 0;
        }
    }
    return -22;
}
static long sys_gettid(trap_frame_t* f,long a1,long a2,long a3,long a4,long a5,long a6){(void)f;(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6; process_t* p=sched_current(); return p?p->pid:1;}
static long sys_tgkill(trap_frame_t* f,long tgid,long tid,long sig,long a4,long a5,long a6){
    (void)f;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    if(!p) return -3;
    if((u32)tgid!=p->pid && (u32)tid!=p->pid) return -3;
    if(sig==0) return 0;
    if(sig>0 && sig<64){ p->pending_signal=(int)sig; return 0; }
    return -22;
}

static long sys_sync(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return vfs_sync();
}

static long sys_fsync(trap_frame_t* frame, long fd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS) return -1;
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -1;
    return vfs_fsync(node);
}

static long sys_ftruncate(trap_frame_t* frame, long fd, long length, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9; /* EBADF */
    if (length < 0) return -22;
    if (p->fds[fd].type != FD_TYPE_FILE) return -22;
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -9;
    if (!node->fs || !node->fs->truncate) return -38; /* ENOSYS */
    return node->fs->truncate(node, (u64)length);
}

static long sys_truncate(trap_frame_t* frame, long path, long length, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path)) return -14;
    if (length < 0) return -22;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -14;
    vfs_node_t* node = vfs_resolve_path(path_buf);
    if (!node) return -2; /* ENOENT */
    if (!node->fs || !node->fs->truncate) return -38;
    return node->fs->truncate(node, (u64)length);
}

static long sys_fs_register(trap_frame_t* frame, long name, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
}

static long sys_chan_create(trap_frame_t* frame, long ufds, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)ufds)) return -14;
    int fds[2] = {-1, -1};
    int rc = kchan_create_pair(fds);
    if (rc != 0) return rc;
    if (copy_to_user((void*)ufds, fds, sizeof(fds)) != 0) {
        process_t *p = sched_current();
        if (p) { kchan_close_fd(p, fds[0]); kchan_close_fd(p, fds[1]); }
        return -14;
    }
    return 0;
}

static long sys_chan_send(trap_frame_t* frame, long fd, long buf, long len, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (len < 0) return -22;
    if (len > 0 && !is_user_pointer((void*)buf)) return -14;
    return kchan_send((int)fd, (const void*)buf, (u32)len);
}

static long sys_chan_recv(trap_frame_t* frame, long fd, long buf, long len, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (len < 0) return -22;
    if (len > 0 && !is_user_pointer((void*)buf)) return -14;
    return kchan_recv((int)fd, (void*)buf, (u32)len);
}

static long sys_chan_close(trap_frame_t* frame, long fd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    return kchan_close_fd(p, (int)fd);
}

static long sys_pci_map(trap_frame_t* frame, long bus, long slot, long func, long bar, long a5, long a6) {
    (void)frame; (void)a5; (void)a6;
    u32 vendor = pci_read_config(bus, slot, func, 0x00) & 0xFFFF;
    if (vendor == 0xFFFF) return -1;

    u32 bar_reg = 0x10 + bar * 4;
    u32 bar_val = pci_read_config(bus, slot, func, bar_reg);
    if (bar_val & 1) return -1; // IO space, not supported

    u64 phys = bar_val & 0xFFFFFFF0;
    u32 size_reg = pci_read_config(bus, slot, func, bar_reg + 4);
    u64 size = ~(size_reg & 0xFFFFFFF0) + 1;
    if (size < 4096) size = 4096;

    process_t *p = sched_current();
    if (!p) return -1;

    u64 virt = p->heap_end;
    u64* pml4 = (u64*)p->cr3;

    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
    }

    for (u64 off = 0; off < size; off += 4096) {
        if (paging_map_for_process(pml4, phys + off, virt + off,
                                   PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER) != 0) {
            if (old_cr3 != p->cr3) {
                __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
            }
            return -1;
        }
    }

    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }

    p->heap_end = virt + size;
    return virt;
}

static long sys_pci_unmap(trap_frame_t* frame, long addr, long size, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    u64* pml4 = (u64*)p->cr3;
    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
    }
    u64 start_page = (u64)addr & ~0xFFFULL;
    u64 end_page = ((u64)addr + size + 4095) & ~0xFFFULL;
    for (u64 virt = start_page; virt < end_page; virt += 4096) {
        paging_unmap_for_process(pml4, virt);
    }
    if (old_cr3 != p->cr3) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }
    return 0;
}

static long sys_irq_register(trap_frame_t* frame, long irq, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (irq < 0 || irq > 15) return -1;
    sched_irq_register((int)irq);
    return 0;
}

static long sys_irq_wait(trap_frame_t* frame, long irq, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    if (irq < 0 || irq > 15) return -1;

    while (!sched_irq_pending((int)irq)) {
        sched_yield();
    }

    sched_irq_ack((int)irq);
    return 0;
}

static long sys_ioport_in(trap_frame_t* frame, long port, long size, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    u16 p = (u16)port;
    if (size == 1) return inb(p);
    if (size == 2) return inw(p);
    if (size == 4) return inl(p);
    return -1;
}

static long sys_ioport_out(trap_frame_t* frame, long port, long val, long size, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    u16 p = (u16)port;
    if (size == 1) outb(p, (u8)val);
    else if (size == 2) outw(p, (u16)val);
    else if (size == 4) outl(p, (u32)val);
    return 0;
}

static long sys_fcntl(trap_frame_t* frame, long fd, long cmd, long arg, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -9;
    if (cmd == F_GETFL) return p->fds[fd].flags;
    if (cmd == F_SETFL) { p->fds[fd].flags = (int)arg; return 0; }
    if (cmd == 0) { /* F_DUPFD */
        int start = (int)arg; if (start < 0) start = 0;
        for (int i=start;i<MAX_FDS;i++) if(!p->fds[i].used){ p->fds[i]=p->fds[fd]; p->fds[i].used=1; p->fds[i].flags &= ~O_CLOEXEC; return i; }
        return -24;
    }
    if (cmd == 1030) { /* F_DUPFD_CLOEXEC */ 
        int start = (int)arg; if(start<0) start=0;
        for(int i=start;i<MAX_FDS;i++) if(!p->fds[i].used){ p->fds[i]=p->fds[fd]; p->fds[i].used=1; p->fds[i].flags |= O_CLOEXEC; return i; }
        return -24;
    }
    if (cmd == 1) return (p->fds[fd].flags & O_CLOEXEC) ? 1 : 0; /* F_GETFD */
    if (cmd == 2) { if (arg & 1) p->fds[fd].flags |= O_CLOEXEC; else p->fds[fd].flags &= ~O_CLOEXEC; return 0; } /* F_SETFD */
    if (cmd == 7 || cmd == 8 || cmd == 9) return 0; /* F_GETLK/F_SETLK/F_SETLKW stubs */
    return 0;
}

struct linux_statfs {
    long f_type;
    long f_bsize;
    u64 f_blocks;
    u64 f_bfree;
    u64 f_bavail;
    u64 f_files;
    u64 f_ffree;
    int f_fsid[2];
    long f_namelen;
    long f_frsize;
    long f_flags;
    long f_spare[4];
};
static long sys_statfs(trap_frame_t* frame, long path, long buf, long a3, long a4, long a5, long a6) {
    (void)frame;(void)a3;(void)a4;(void)a5;(void)a6;
    if (!buf || !is_user_pointer((void*)buf)) return -14;
    if (path && is_user_pointer((void*)path)) { char pb[256]; if (copy_string_from_user(pb,(const char*)path,255)!=0) return -14; }
    struct linux_statfs s; memset(&s,0,sizeof(s));
    s.f_type=0x55544D53; /* UTMS */
    s.f_bsize=4096; s.f_frsize=4096;
    s.f_blocks=262144; s.f_bfree=131072; s.f_bavail=131072;
    s.f_files=65536; s.f_ffree=32768; s.f_namelen=255;
    return copy_to_user((void*)buf,&s,sizeof(s))==0?0:-14;
}
static long sys_fstatfs(trap_frame_t* frame, long fd, long buf, long a3, long a4, long a5, long a6) {
    (void)frame;(void)fd;(void)a3;(void)a4;(void)a5;(void)a6;
    process_t* p=sched_current();
    if (!p||fd<0||fd>=MAX_FDS||!p->fds[fd].used) return -9;
    return sys_statfs(frame,0,buf,0,0,0,0);
}

static long sys_rt_sigreturn(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6);

int syscall_init(void) {
    for (int i = 0; i < SYSCALL_TABLE_SIZE; i++) syscall_table[i] = NULL;

    syscall_table[SYS_read] = sys_read;
    syscall_table[SYS_write] = sys_write;
    syscall_table[SYS_open] = sys_open;
    syscall_table[SYS_close] = sys_close;
    syscall_table[SYS_stat] = sys_stat;
    syscall_table[SYS_fstat] = sys_fstat;
    syscall_table[137] = sys_statfs;
    syscall_table[138] = sys_fstatfs;
    syscall_table[SYS_poll] = sys_poll;
    syscall_table[SYS_lseek] = sys_lseek;
    syscall_table[SYS_mmap] = sys_mmap;
    syscall_table[SYS_munmap] = sys_munmap;
    syscall_table[25] = sys_mremap; /* SYS_mremap */
    syscall_table[SYS_brk] = sys_brk;
    syscall_table[SYS_ioctl] = sys_ioctl;
    syscall_table[SYS_access] = sys_access;
    syscall_table[SYS_dup] = sys_dup;
    syscall_table[SYS_dup2] = sys_dup2;
    syscall_table[SYS_getpid] = sys_getpid;
        syscall_table[157] = sys_prctl;
    syscall_table[324] = sys_membarrier;
    syscall_table[SYS_getppid] = sys_getppid;
    syscall_table[SYS_socket] = sys_socket;
    syscall_table[SYS_connect] = sys_connect;
    syscall_table[SYS_accept] = sys_accept;
    syscall_table[SYS_accept4] = sys_accept4; /* SOCK_NONBLOCK/SOCK_CLOEXEC honored */
    syscall_table[SYS_sendto] = sys_send;
    syscall_table[SYS_recvfrom] = sys_recv;
    syscall_table[SYS_sendmsg] = sys_sendmsg;
    syscall_table[SYS_recvmsg] = sys_recvmsg;
    syscall_table[SYS_bind] = sys_bind;
    syscall_table[SYS_listen] = sys_listen;
    syscall_table[SYS_clone] = sys_clone;
    syscall_table[SYS_arch_prctl] = sys_arch_prctl;
    syscall_table[SYS_futex] = sys_futex;
    syscall_table[SYS_set_tid_address] = sys_set_tid_address;
    syscall_table[SYS_fork] = sys_fork;
    syscall_table[SYS_execve] = sys_exec;
    syscall_table[SYS_exit] = sys_exit;
    syscall_table[SYS_exit_group] = sys_exit;
    syscall_table[SYS_wait4] = sys_waitpid;
    syscall_table[SYS_kill] = sys_kill;
    syscall_table[SYS_chroot] = sys_chroot;
    syscall_table[SYS_fcntl] = sys_fcntl;
    syscall_table[SYS_getcwd] = sys_getcwd;
    syscall_table[SYS_chdir] = sys_chdir;
    syscall_table[SYS_rename] = sys_rename;
    syscall_table[264] = sys_renameat2;
    syscall_table[316] = sys_renameat2;
    syscall_table[SYS_mkdir] = sys_mkdir;
    syscall_table[258] = sys_mkdirat;
    syscall_table[SYS_rmdir] = sys_rmdir;
    syscall_table[SYS_unlink] = sys_unlink;
    syscall_table[263] = sys_unlinkat;
    syscall_table[SYS_symlink] = sys_symlink;
    syscall_table[266] = sys_symlinkat;
    syscall_table[SYS_readlink] = sys_readlink;
    syscall_table[SYS_sync] = sys_sync;
    syscall_table[SYS_fsync] = sys_fsync;
    syscall_table[SYS_truncate] = sys_truncate;
    syscall_table[SYS_ftruncate] = sys_ftruncate;
    syscall_table[SYS_fdatasync] = sys_fsync;

    syscall_table[96] = sys_gettimeofday;
    syscall_table[98] = sys_getrusage;
    syscall_table[95] = sys_umask;
    syscall_table[135] = sys_personality;
    syscall_table[157] = sys_prctl;

    syscall_table[324] = sys_membarrier;
    syscall_table[137] = sys_statfs;
    syscall_table[138] = sys_fstatfs; /* fstatfs(fd,buf), not statfs(path,buf) */
    syscall_table[188] = sys_stub_zero; /* setxattr */
    syscall_table[189] = sys_stub_zero; /* lsetxattr */
    syscall_table[190] = sys_stub_zero; /* fsetxattr */
    syscall_table[191] = sys_stub_zero; /* getxattr */
    syscall_table[192] = sys_stub_zero; /* lgetxattr */
    syscall_table[193] = sys_stub_zero; /* fgetxattr */
    syscall_table[194] = sys_stub_zero; /* listxattr */
    syscall_table[195] = sys_stub_zero; /* llistxattr */
    syscall_table[196] = sys_stub_zero; /* flistxattr */
    syscall_table[197] = sys_stub_zero; /* removexattr */
    syscall_table[198] = sys_stub_zero; /* lremovexattr */
    syscall_table[199] = sys_stub_zero; /* fremovexattr */
    syscall_table[79]  = sys_getcwd; /* getcwd */
    syscall_table[80]  = sys_chdir;
    syscall_table[203] = sys_sched_setaffinity;
    syscall_table[204] = sys_sched_getaffinity;
    syscall_table[SYS_getuid] = sys_getuid;
    syscall_table[SYS_getgid] = sys_getgid;
    syscall_table[SYS_geteuid] = sys_geteuid;
    syscall_table[SYS_getegid] = sys_getegid;
    syscall_table[SYS_setuid] = sys_setuid;
    syscall_table[SYS_setgid] = sys_setgid;
    syscall_table[SYS_setreuid] = sys_setreuid;
    syscall_table[SYS_setregid] = sys_setregid;
    syscall_table[SYS_setresuid] = sys_setresuid;
    syscall_table[SYS_setresgid] = sys_setresgid;
    syscall_table[SYS_tgkill] = sys_tgkill;
    syscall_table[SYS_gettid] = sys_gettid;
    syscall_table[SYS_getcwd] = sys_getcwd;
    syscall_table[SYS_uname] = sys_uname;
    syscall_table[SYS_pread64] = sys_pread64;
    syscall_table[SYS_pwrite64] = sys_pwrite64;
    syscall_table[SYS_setpgid] = sys_setpgid;    /* Linux 109 */
    syscall_table[1021] = sys_setpgid;           /* UTMS extension */
    syscall_table[1022] = sys_set_terminal_pgid; /* UTMS extension */
    syscall_table[SYS_getdents64] = sys_getdents64;
    syscall_table[SYS_clock_gettime] = sys_gettime;
    syscall_table[229] = sys_clock_getres;
    syscall_table[228] = sys_gettime;
    syscall_table[SYS_sched_yield] = sys_yield;
    syscall_table[35] = sys_nanosleep;
    syscall_table[230] = sys_clock_nanosleep;

    syscall_table[257] = sys_openat;
    syscall_table[6] = sys_lstat;
    syscall_table[262] = sys_newfstatat;
    syscall_table[19] = sys_readv;
    syscall_table[20] = sys_writev;
    syscall_table[295] = sys_readv; /* preadv */
    syscall_table[296] = sys_writev; /* pwritev */
    syscall_table[327] = sys_readv; /* preadv2 best-effort */
    syscall_table[328] = sys_writev; /* pwritev2 best-effort */
    syscall_table[SYS_pipe] = sys_pipe;
    syscall_table[293] = sys_pipe2;
    syscall_table[292] = sys_dup3;

    /* Linux compatibility syscalls for glibc */
    syscall_table[SYS_mprotect]        = sys_mprotect;
    syscall_table[SYS_rt_sigaction]    = sys_rt_sigaction;
    syscall_table[15]                 = sys_rt_sigreturn;
    syscall_table[SYS_rt_sigprocmask]  = sys_rt_sigprocmask;
    syscall_table[SYS_rt_sigtimedwait] = sys_rt_sigtimedwait;
    syscall_table[SYS_set_robust_list] = sys_set_robust_list;
    syscall_table[SYS_get_robust_list] = sys_get_robust_list;
    syscall_table[SYS_getrandom]       = sys_getrandom;
    syscall_table[318] = sys_getrandom;
    syscall_table[SYS_prlimit64]       = sys_prlimit64;
    syscall_table[SYS_execveat]        = sys_execveat;
    syscall_table[SYS_close_range] = sys_close_range;
    syscall_table[SYS_openat2] = sys_openat2;
    syscall_table[SYS_waitid] = sys_waitid;
    syscall_table[437] = sys_openat2;
    syscall_table[SYS_statx]           = sys_statx;
    syscall_table[40] = sys_sendfile;
    syscall_table[SYS_readlinkat]      = sys_readlinkat;
    syscall_table[265] = sys_linkat;
    syscall_table[86] = sys_link;
    syscall_table[SYS_faccessat]       = sys_faccessat;
    syscall_table[SYS_faccessat2]      = sys_faccessat;
    syscall_table[SYS_rseq]            = sys_enosys;
    syscall_table[SYS_sigaltstack]     = sys_sigaltstack;
    syscall_table[SYS_getpgrp]         = sys_getpgrp;
    syscall_table[289] = sys_signalfd4;
    syscall_table[287] = sys_timerfd_gettime;
    syscall_table[286] = sys_timerfd_settime;
    syscall_table[283] = sys_timerfd_create;
    syscall_table[253] = sys_inotify_init; /* __NR_inotify_init */
    syscall_table[254] = sys_inotify_add_watch;
    syscall_table[255] = sys_inotify_rm_watch;
    syscall_table[294] = sys_inotify_init1;
    syscall_table[439] = sys_faccessat; /* faccessat2 */
    syscall_table[326] = sys_copy_file_range;
    syscall_table[115] = sys_stub_zero; /* getgroups */
    syscall_table[116] = sys_stub_zero; /* setgroups */
    /* 107/108 are geteuid/getegid on x86_64: keep their real handlers.
     * glibc implements seteuid/setegid via setresuid/setresgid. */
    syscall_table[118] = sys_getresuid; /* getresuid */
    syscall_table[120] = sys_getresgid; /* getresgid */
    syscall_table[435] = sys_clone3;
    syscall_table[434] = sys_enosys; /* pidfd_open TODO */
    syscall_table[424] = sys_enosys; /* pidfd_send_signal TODO */
    syscall_table[90] = sys_chmod;
    syscall_table[268] = sys_fchmodat;
    syscall_table[452] = sys_fchmodat; /* fchmodat2 best-effort */
    syscall_table[332] = sys_statx; /* statx */
    syscall_table[439] = sys_faccessat; /* faccessat2 */
    /* NOTE: 203/204 (sched affinity), 218 (set_tid_address) and 273/274
     * (robust lists) were previously overwritten here with sys_stub_zero,
     * silently discarding the real handlers registered above.  Only the
     * deliberately-unimplemented getcpu(309)/process_vm_readv(310) stubs
     * remain. */
    syscall_table[309] = sys_stub_zero; /* getcpu (stub: writes nothing) */
    syscall_table[310] = sys_stub_zero; /* process_vm_readv (stub) */
    syscall_table[SYS_ppoll] = sys_ppoll;
    syscall_table[SYS_pselect6] = sys_pselect6;
    syscall_table[23] = sys_select; /* select */
    syscall_table[73]  = sys_stub_zero; /* flock */
    syscall_table[280] = sys_stub_zero; /* utimensat best-effort */
    syscall_table[221] = sys_fadvise64;
    syscall_table[291] = sys_epoll_create1;
    syscall_table[232] = sys_epoll_wait;
    syscall_table[233] = sys_epoll_ctl;
    syscall_table[281] = sys_epoll_pwait;
    syscall_table[441] = sys_epoll_pwait2; /* epoll_pwait2 */
    syscall_table[284] = sys_eventfd2; /* eventfd */
    syscall_table[290] = sys_eventfd2; /* eventfd2 */
    syscall_table[SYS_socketpair]  = sys_socketpair;
    
    syscall_table[SYS_madvise]         = sys_stub_zero;
    syscall_table[321] = sys_enosys; /* bpf */
    syscall_table[SYS_memfd_create]    = sys_memfd_create;

    /* Previously-defined-but-never-registered handlers (were ENOSYS). */
    syscall_table[97]  = sys_getrlimit;  /* getrlimit */
    syscall_table[160] = sys_setrlimit;  /* setrlimit */
    syscall_table[99]  = sys_sysinfo;    /* sysinfo */
    syscall_table[260] = sys_fchownat;   /* fchownat */
    syscall_table[91]  = sys_fchmod;     /* fchmod */
    syscall_table[93]  = sys_fchown;     /* fchown */
    syscall_table[92]  = sys_chown;      /* chown */
    syscall_table[94]  = sys_lchown;     /* lchown */
    syscall_table[81]  = sys_fchdir;     /* fchdir */
    syscall_table[112] = sys_setsid;     /* setsid */
    syscall_table[121] = sys_getpgid;    /* getpgid */
    syscall_table[34]  = sys_pause;      /* pause */
    /* vfork as plain fork: results are identical for the child, which
     * sched_fork() copies; only the shared-address-space fast path of
     * a real vfork is missing (parent is not suspended pre-exec). */
    syscall_table[58]  = sys_fork;       /* vfork */
    syscall_table[48]  = sys_shutdown;   /* shutdown */
    syscall_table[51]  = sys_getsockname;/* getsockname */
    syscall_table[52]  = sys_getpeername;/* getpeername */
    syscall_table[54]  = sys_setsockopt; /* setsockopt */
    syscall_table[55]  = sys_getsockopt; /* getsockopt */

    syscall_table[uSYS_disk_list] = sys_disk_list;
    syscall_table[uSYS_part_mount] = sys_partition_mount;
    syscall_table[uSYS_part_umount] = sys_partition_umount;
    syscall_table[165] = sys_mount; /* mount(2) */
    syscall_table[166] = sys_umount2; /* umount2(2) */
    syscall_table[uSYS_part_format] = sys_partition_format;
    syscall_table[uSYS_disk_table] = sys_disk_table;
    syscall_table[uSYS_part_create] = sys_partition_create;
    syscall_table[uSYS_part_delete] = sys_partition_delete;
    syscall_table[uSYS_ps] = sys_ps;
    syscall_table[uSYS_gettime] = sys_gettime;
    syscall_table[uSYS_clear] = sys_clear;
    syscall_table[uSYS_setcolor] = sys_setcolor;
    syscall_table[uSYS_meminfo] = sys_meminfo;
    syscall_table[uSYS_fs_register] = sys_fs_register;
    syscall_table[uSYS_pci_map] = sys_pci_map;
    syscall_table[uSYS_pci_unmap] = sys_pci_unmap;
    syscall_table[uSYS_irq_register] = sys_irq_register;
    syscall_table[uSYS_irq_wait] = sys_irq_wait;
    syscall_table[uSYS_ioport_in] = sys_ioport_in;
    syscall_table[uSYS_ioport_out] = sys_ioport_out;
    syscall_table[uSYS_sleep] = sys_sleep;

    syscall_table[uSYS_chan_create] = sys_chan_create;
    syscall_table[uSYS_chan_send] = sys_chan_send;
    syscall_table[uSYS_chan_recv] = sys_chan_recv;
    syscall_table[uSYS_chan_close] = sys_chan_close;

    /* UTMS math/sort fast paths register themselves from their own module. */
    math_fast_init();
    extern void ai_tensor_init(void);
    ai_tensor_init();

    wrmsr(MSR_LSTAR, (u64)syscall_entry);
    u64 star = ((u64)0x18 << 48) | ((u64)0x08 << 32);
    wrmsr(MSR_STAR, star);
    wrmsr(MSR_SFMASK, 0x200);
    wrmsr(0xC0000102, 0);

    u64 efer;
    __asm__ volatile("rdmsr" : "=a"(((u32*)&efer)[0]), "=d"(((u32*)&efer)[1]) : "c"(0xC0000080));
    efer |= 1;
    __asm__ volatile("wrmsr" : : "c"(0xC0000080), "a"((u32)efer), "d"((u32)(efer >> 32)));

    return 0;
}

/* Targeted syscall trace for fault diagnosis; disabled in normal builds. */
#define SC_TRACE_DEBUG 0
#define SC_RING 256
typedef struct { u32 pid; u32 num; u64 a1,a2,a3,a4,a5,ret,rip; } sc_ring_ent_t;
static sc_ring_ent_t sc_ring[SC_RING];
static u32 sc_ring_idx = 0;
static u32 sc_ring_count = 0;
static u32 sc_ring_dumped_pid = 0;
void syscall_dump_ring(void) {
    extern void print(const char*); extern void printhex(u64); extern void printnum(u64);
    if (sc_ring_count == 0) return;
    process_t* cp = sched_current();
    u32 pid = cp ? cp->pid : 0;
    if (pid && pid == sc_ring_dumped_pid) return;
    if (pid) sc_ring_dumped_pid = pid;
    u32 n = sc_ring_count < SC_RING ? sc_ring_count : SC_RING;
    u32 start = (sc_ring_idx + SC_RING - n) % SC_RING;
    print(" sc_ring n="); printnum(n); print(":");
    for (u32 i = 0; i < n; i++) {
        sc_ring_ent_t* e = &sc_ring[(start+i)%SC_RING];
        print(" [p="); printnum(e->pid); print(" n="); printnum(e->num);
        print(" a1="); printhex(e->a1); print(" a2="); printhex(e->a2);
        print(" a3="); printhex(e->a3); print(" a4="); printhex(e->a4);
        print(" a5="); printhex(e->a5); print(" ret="); printhex(e->ret);
        print(" rip="); printhex(e->rip); print("]");
    }
    print("\n");
}

static int sc_trace_target(process_t* p) {
    if (!p) return 0;
    return strcmp(p->name,"ls")==0 || strcmp(p->name,"sfsh")==0 || strcmp(p->name,"sleep")==0;
}

static long sys_rt_sigreturn(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t* p = sched_current();
    if (!p || p->sig_frame == 0) return -1;
    trap_frame_t saved;
    if (copy_from_user(&saved, (void*)p->sig_frame, sizeof(saved)) != 0) return -1;
    p->sig_mask = p->sig_oldmask;
    p->sig_frame = 0;
    long rax = (long)saved.rax;
    memcpy(frame, &saved, sizeof(saved));
    frame->rax = (u64)rax;
    return rax;
}

/*
 * Set up a signal handler invocation on the user stack:
 *   [base]      = restorer address (handler returns into it)
 *   [base+8]    = saved syscall frame
 *   [base+136]  = saved signal mask
 * All signals are blocked while the handler runs; rt_sigreturn restores
 * both the frame and the mask.
 */
static void deliver_signal(process_t* p, trap_frame_t* frame, int sig) {
    u64 handler = p->sig_handlers[sig];
    if (handler == 1) return; /* SIG_IGN */
    if (handler == 0) { sched_exit(128 + sig); return; }
    u64 restorer = p->sig_restorer;
    if (restorer == 0) { sched_exit(128 + sig); return; }
    u64 rsp = frame->user_rsp;
    u64 base = ((rsp - 320) & ~0xFULL) - 8;
    if (copy_to_user((void*)base, &restorer, 8) != 0) { sched_exit(128 + sig); return; }
    if (copy_to_user((void*)(base + 8), frame, sizeof(*frame)) != 0) { sched_exit(128 + sig); return; }
    u64 oldmask = p->sig_mask;
    if (copy_to_user((void*)(base + 8 + sizeof(*frame)), &oldmask, 8) != 0) { sched_exit(128 + sig); return; }
    p->sig_oldmask = oldmask;
    p->sig_frame = base + 8;
    p->sig_mask = ~0ULL;
    frame->rdi = (u64)sig;
    frame->rcx = handler;
    frame->user_rsp = base;
}

long syscall_handler_c(trap_frame_t* frame, long num) {
    long a1 = frame->rdi;
    long a2 = frame->rsi;
    long a3 = frame->rdx;
    long a4 = frame->r10;
    long a5 = frame->r8;
    long a6 = frame->r9;

    if (num < 0 || num >= SYSCALL_TABLE_SIZE || !syscall_table[num]) {
        frame->rax = -38;
        return -38;
    }
    process_t* tcp = sched_current();
    int do_trace = SC_TRACE_DEBUG && sc_trace_target(tcp);
    /* Focus on syscalls relevant to stack/control-flow corruption and TLS/signal/exec */
    /* Trace syscalls relevant to control-flow/memory/TLS/signal corruption; avoid flooding ring with statx/getdents spam */
    int interesting = (num==9||num==10||num==11||num==12||num==13||num==25||num==158||num==218||num==273||num==274||num==231||num==60||num==59||num==322||num==56||num==57||num==58||num==61||num==62||num==202||num==203||num==204||num==200||num==234||num==15||num==131||num==302||num==334||num==262||num==257||num==332||num==217||num==3);
    int quiet_noisy = (num==0||num==1||num==4||num==5||num==8||num==16||num==17||num==20||num==72||num==79||num==96);
    if (do_trace && interesting) {
        extern void print(const char*); extern void printhex(u64); extern void printnum(u64);
        print("[sc] "); print(tcp->name); print(" pid="); printnum((u64)tcp->pid);
        print(" n="); printnum((u64)num); print(" a1="); printhex((u64)a1);
        print(" a2="); printhex((u64)a2); print(" a3="); printhex((u64)a3); print(" a4="); printhex((u64)a4);
        print(" a5="); printhex((u64)a5); print(" rip="); printhex(frame->rcx); print(" rsp="); printhex(frame->user_rsp); print("\n");
    }
    long ret = syscall_table[num](frame, a1, a2, a3, a4, a5, a6);
    if (do_trace) {
        int record = interesting || !quiet_noisy;
        if (record) {
            u32 pid = tcp ? tcp->pid : 0;
            u32 prev = (sc_ring_idx + SC_RING - 1) % SC_RING;
            sc_ring_ent_t* p = &sc_ring[prev];
            if (!(sc_ring_count > 0 && p->pid==pid && p->num==(u32)num && p->a1==(u64)a1 && p->a2==(u64)a2 && p->a3==(u64)a3 && p->ret==(u64)ret)) {
                sc_ring_ent_t* e = &sc_ring[sc_ring_idx % SC_RING];
                e->pid=pid; e->num=(u32)num; e->a1=(u64)a1; e->a2=(u64)a2; e->a3=(u64)a3; e->a4=(u64)a4; e->a5=(u64)a5; e->ret=(u64)ret; e->rip=frame->rcx;
                sc_ring_idx = (sc_ring_idx+1)%SC_RING;
                if (sc_ring_count < SC_RING) sc_ring_count++;
            }
        }
        if (interesting) {
            extern void print(const char*); extern void printhex(u64);
            print("[sc ret] "); printhex((u64)ret); print("\n");
        }
    }

    // The return value must be in the frame before signal delivery: the
    // saved frame becomes the handler's return context.
    frame->rax = ret;
    process_t* cp = sched_current();
    if (cp && cp->pending_signal) {
        int sig = cp->pending_signal;
        if (sig == 2 || sig == 20) {
            extern void print(const char*); extern void printnum(u64);
            print("[sig] deliver-check pid="); printnum(cp->pid);
            print(" sig="); printnum((u64)(u32)sig);
            print(" disp="); printnum((u64)(u32)(sig < 32 ? cp->sig_disp[sig] : 0));
            print(" maskbit="); printnum((cp->sig_mask & (1ULL << (sig - 1))) ? 1 : 0); print("\n");
        }
        if (sig > 0 && sig < 64 && !(cp->sig_mask & (1ULL << (sig - 1)))) {
            cp->pending_signal = 0;
            deliver_signal(cp, frame, sig);
        }
    }
    return ret;
}


