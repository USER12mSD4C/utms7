// kernel/syscall.c
#include "syscall.h"
#include "sched.h"
#include "../arch/x86_64/idt.h"
#include "../fs/ufs.h"
#include "../drivers/gpu/drm.h"
#include "../drivers/input/keyboard.h"
#include "../drivers/storage/disk.h"
#include "../../include/udisk.h"
#include "memory.h"
#include "../arch/x86_64/paging.h"
#include "elf.h"
#include "../../include/string.h"
#include "unix.h"
#include "../../include/termios.h"
#include "../drivers/pci/pci.h"
#include "../../include/io.h"

#define MAX_FDS 32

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

static int is_user_pointer(void* ptr) {
    u64 addr = (u64)ptr;
    if (addr < 0x40000000) return 0;
    if (addr >= 0x0000004000000000ULL) return 0;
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

static int copy_from_user(void* dest, const void* src, u64 size) {
    process_t *p = sched_current();
    if (!p) return -1;

    u64 src_addr = (u64)src;
    u64 end_addr = src_addr + size;

    if (src_addr < 0x40000000) return -1;
    if (end_addr < src_addr) return -1;
    if (src_addr >= 0x0000004000000000ULL) return -1;
    if (end_addr >= 0x0000004000000000ULL) return -1;
    if (src_addr >= p->user_rsp) return -1;
    if (end_addr > p->user_rsp) return -1;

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
    if (src_addr < 0x40000000) return -1;
    if (src_addr >= 0x0000004000000000ULL) return -1;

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

static int copy_to_user(void* dest, const void* src, u64 size) {
    process_t *p = sched_current();
    if (!p) return -1;

    u64 dest_addr = (u64)dest;
    u64 end_addr = dest_addr + size;

    if (dest_addr < 0x40000000) return -1;
    if (end_addr < dest_addr) return -1;
    if (dest_addr >= 0x0000004000000000ULL) return -1;
    if (end_addr >= 0x0000004000000000ULL) return -1;
    if (dest_addr >= p->user_rsp) return -1;
    if (end_addr > p->user_rsp) return -1;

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
    sched_exit(code);
    return 0;
}

static long sys_write(trap_frame_t* frame, long fd, long buf, long count, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;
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

static long sys_read(trap_frame_t* frame, long fd, long buf, long count, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;

    if (p->pending_signal) {
        int sig = p->pending_signal;
        p->pending_signal = 0;
        sched_exit(128 + sig);
    }

    if (fd == 0 && p->fds[0].data.vnode == NULL) {
        long read_count = 0;
        u8 *user_buf = (u8*)buf;
        int raw_mode = !(global_termios.c_lflag & ICANON);

        if (raw_mode) {
            while (read_count < count) {
                if (!keyboard_data_ready()) {
                    if (read_count > 0) break;
                    __asm__ volatile("sti");
                    sched_sleep(1);
                    continue;
                }
                char c = keyboard_getc();
                u8 tmp = (u8)c;
                if (copy_to_user(user_buf + read_count, &tmp, 1) != 0) return -1;
                read_count++;
            }
        } else {
            while (!keyboard_data_ready()) {
                __asm__ volatile("sti");
                sched_sleep(1);
            }
            while (read_count < count && keyboard_data_ready()) {
                char c = keyboard_getc();
                u8 tmp = (u8)c;
                if (copy_to_user(user_buf + read_count, &tmp, 1) != 0) return -1;
                read_count++;
            }
        }
        return read_count;
    }
    if (p->fds[fd].type != 0) return -1;
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -1;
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
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;
    int fd = -1;
    for (int i = 3; i < MAX_FDS; i++) {
        if (!p->fds[i].used) { fd = i; break; }
    }
    if (fd == -1) return -1;
    vfs_node_t* node = vfs_open(path_buf, (int)flags, (int)mode);
    if (!node) return -1;
    p->fds[fd].used = 1;
    p->fds[fd].type = 0;
    p->fds[fd].data.vnode = node;
    p->fds[fd].pos = (flags & O_APPEND) ? node->size : 0;
    p->fds[fd].flags = (int)flags;
    return fd;
}

static long sys_close(trap_frame_t* frame, long fd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type == 0 && p->fds[fd].data.vnode) {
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
                if (old_cr3 != p->cr3) {
                    __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
                }
                return -1;
            }
            paging_map_for_process(pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);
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

static long sys_getppid(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_get_ppid();
}

static long sys_setpgid(trap_frame_t* frame, long pid, long pgid, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    extern void sched_set_process_pgid(int, u32);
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

static long sys_yield(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    sched_yield();
    return 0;
}

static long sys_mmap(trap_frame_t* frame, long addr, long size, long prot, long flags, long fd, long offset) {
    (void)frame; (void)addr; (void)prot; (void)flags;
    process_t *p = sched_current();
    if (!p) return -1;

    if (size == 0) return -1;

    u64 pages = (size + 4095) / 4096;
    u64 virt = p->heap_end;

    if (fd >= 0 && fd < MAX_FDS && p->fds[fd].used && p->fds[fd].type == 1) {
        u64 phys = drm_mmap_fb(offset, size);
        if (phys == 0) return -1;
        u64* pml4 = (u64*)p->cr3;
        u64 old_cr3;
        __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
        if (old_cr3 != p->cr3) {
            __asm__ volatile("mov %0, %%cr3" : : "r"(p->cr3) : "memory");
        }
        for (u64 i = 0; i < pages; i++) {
            paging_map_for_process(pml4, phys + i * 4096, virt + i * 4096,
                                   PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER);
        }
        if (old_cr3 != p->cr3) {
            __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
        }
        p->heap_end = virt + pages * 4096;
        return virt;
    }

    u64* pml4 = (u64*)p->cr3;
    for (u64 i = 0; i < pages; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys) {
            for (u64 j = 0; j < i; j++) {
                paging_unmap_for_process(pml4, virt + j * 4096);
            }
            return -1;
        }

        u64 p_flags = PAGE_PRESENT | PAGE_USER;
        if (prot & 2) p_flags |= PAGE_WRITABLE;

        if (paging_map_for_process(pml4, phys, virt + i * 4096, p_flags) != 0) {
            pmm_free_page((void*)phys);
            for (u64 j = 0; j < i; j++) {
                paging_unmap_for_process(pml4, virt + j * 4096);
            }
            return -1;
        }

        u64 old_cr3;
        __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
        __asm__ volatile("mov %0, %%cr3" : : "r"(pml4) : "memory");
        memset((void*)(virt + i * 4096), 0, 4096);
        __asm__ volatile("mov %0, %%cr3" : : "r"(old_cr3) : "memory");
    }

    p->heap_end = virt + pages * 4096;
    return virt;
}

static long sys_munmap(trap_frame_t* frame, long addr, long size, long a3, long a4, long a5, long a6) {
    (void)frame; (void)addr; (void)size; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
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
    (void)envp_ptr; (void)a4; (void)a5; (void)a6;
    __asm__ volatile("cli");

    process_t *p = sched_current();
    if (!p) return -1;
    if (!is_user_pointer((void*)path)) return -1;

    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;

    char (*argv_buf)[256] = kmalloc(64 * 256);
    if (!argv_buf) return -1;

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

    if (vfs_read_entire(resolved_path, &elf_data, &elf_size) != 0) {
        extern int get_module_data(const char* name, u8** buf, u32* size);
        const char* mod_name = strrchr(resolved_path, '/');
        if (mod_name) mod_name++;
        else mod_name = resolved_path;

        if (get_module_data(mod_name, &elf_data, &elf_size) != 0) {
            kfree(argv_buf);
            return -1;
        }
    }

    u64* new_pml4 = create_address_space();
    if (!new_pml4) {
        kfree(elf_data);
        kfree(argv_buf);
        return -1;
    }

    u64 max_vaddr = 0;
    u64 entry = elf_load(elf_data, elf_size, new_pml4, &max_vaddr);

    if (entry == 0) {
        free_address_space(new_pml4);
        kfree(elf_data);
        kfree(argv_buf);
        return -1;
    }

    u64 user_stack_top = 0x0000004000000000ULL;
    u64 stack_pages = 64;
    for (u64 i = 0; i < stack_pages; i++) {
        u64 phys = (u64)pmm_alloc_page();
        if (!phys) {
            free_address_space(new_pml4);
            kfree(elf_data);
            kfree(argv_buf);
            return -1;
        }

        u64 virt = user_stack_top - (stack_pages - i) * 4096;
        if (paging_map_for_process(new_pml4, phys, virt, PAGE_PRESENT | PAGE_WRITABLE | PAGE_USER) != 0) {
            pmm_free_page((void*)phys);
            free_address_space(new_pml4);
            kfree(elf_data);
            kfree(argv_buf);
            return -1;
        }
    }

    u64 guard_phys = (u64)pmm_alloc_page();
    if (guard_phys) {
        memset((void*)guard_phys, 0, 4096);
        paging_map_for_process(new_pml4, guard_phys, user_stack_top, PAGE_PRESENT | PAGE_USER);
    }

    u64 old_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(old_cr3));
    __asm__ volatile("mov %0, %%cr3" : : "r"(new_pml4) : "memory");

    u64 rsp = user_stack_top;
    rsp &= ~0xFULL;

    u64 argv_ptrs[64];
    for (int i = 0; i < argc; i++) {
        u64 len = strlen(argv_buf[i]) + 1;
        rsp -= len;
        rsp &= ~0xFULL;
        memcpy((void*)rsp, argv_buf[i], len);
        argv_ptrs[i] = rsp;
    }

    u8 random_bytes[16] = {
        0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC, 0xDE, 0xF0,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
    };

    rsp -= 16;
    rsp &= ~0xFULL;
    memcpy((void*)rsp, random_bytes, 16);
    u64 at_random_ptr = rsp;

    u64 auxv[8];
    auxv[0] = 6;
    auxv[1] = 4096;
    auxv[2] = 25;
    auxv[3] = at_random_ptr;
    auxv[4] = 9;
    auxv[5] = entry;
    auxv[6] = 0;
    auxv[7] = 0;

    u64 args_area = ((u64)argc + 3) * 8 + sizeof(auxv);
    rsp -= args_area;
    rsp &= ~0xFULL;

    *(u64*)rsp = (u64)argc;

    u64 argv_base = rsp + 8;
    for (int i = 0; i < argc; i++) {
        *(u64*)(argv_base + (u64)i * 8) = argv_ptrs[i];
    }
    *(u64*)(argv_base + (u64)argc * 8) = 0;

    u64 envp_base = argv_base + ((u64)argc + 1) * 8;
    *(u64*)envp_base = 0;

    u64 auxv_base = envp_base + 8;
    memcpy((void*)auxv_base, auxv, sizeof(auxv));

    p->cr3 = (u64)new_pml4;
    __asm__ volatile("mov %0, %%cr3" : : "r"(new_pml4) : "memory");
    p->user_rip = entry;
    p->user_rsp = user_stack_top;
    p->heap_start = (max_vaddr + 4095) & ~4095ULL;
    p->heap_end = p->heap_start;

    frame->rax = 0;
    frame->rcx = entry;
    frame->r11 = 0x202;
    frame->user_rsp = rsp;
    frame->rdi = argc;
    frame->rsi = argv_base;
    frame->rdx = envp_base;
    frame->r10 = 0;
    frame->r8 = 0;
    frame->r9 = 0;
    frame->rbp = 0;
    frame->r12 = 0;
    frame->r13 = 0;
    frame->r14 = 0;
    frame->r15 = 0;

    if (old_cr3 != (u64)new_pml4) {
        u64* old_pml4 = (u64*)old_cr3;
        if (old_pml4 && old_pml4 != (u64*)0x1000) {
            free_address_space(old_pml4);
        }
    }

    kfree(elf_data);
    kfree(argv_buf);
    return 0;
}

static long sys_waitpid(trap_frame_t* frame, long pid, long status, long options, long a4, long a5, long a6) {
    (void)frame; (void)options; (void)a4; (void)a5; (void)a6;
    return sched_waitpid(pid, (int*)status);
}

static long sys_kill(trap_frame_t* frame, long pid, long sig, long a3, long a4, long a5, long a6) {
    (void)frame; (void)sig; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_kill(pid);
}

static long sys_lseek(trap_frame_t* frame, long fd, long offset, long whence, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != 0) return -1;
    vfs_node_t* node = p->fds[fd].data.vnode;
    if (!node) return -1;
    switch (whence) {
        case 0: p->fds[fd].pos = offset; break;
        case 1: p->fds[fd].pos += offset; break;
        case 2: p->fds[fd].pos = node->size + offset; break;
        default: return -1;
    }
    return p->fds[fd].pos;
}

static long sys_stat(trap_frame_t* frame, long path, long statbuf, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)path) || !is_user_pointer((void*)statbuf)) return -1;
    char path_buf[256];
    if (copy_string_from_user(path_buf, (const char*)path, 255) != 0) return -1;
    vfs_node_t* node = vfs_resolve_path(path_buf);
    if (!node) return -1;
    struct linux_stat st;
    memset(&st, 0, sizeof(st));
    u64 size; u32 mode; u8 is_dir;
    vfs_stat(node, &size, &mode, &is_dir);
    st.st_size = size;
    st.st_mode = mode | (is_dir ? 0040000 : 0100000);
    st.st_nlink = 1;
    st.st_blksize = 4096;
    st.st_blocks = (size + 511) / 512;
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -1;
    return 0;
}

static long sys_fstat(trap_frame_t* frame, long fd, long statbuf, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)statbuf)) return -1;
    struct linux_stat st;
    memset(&st, 0, sizeof(st));
    if (p->fds[fd].type == 0) {
        vfs_node_t* node = p->fds[fd].data.vnode;
        if (!node) return -1;
        u64 size; u32 mode; u8 is_dir;
        vfs_stat(node, &size, &mode, &is_dir);
        st.st_size = size;
        st.st_mode = mode | (is_dir ? 0040000 : 0100000);
        st.st_nlink = 1;
        st.st_blksize = 4096;
        st.st_blocks = (size + 511) / 512;
    } else {
        st.st_mode = 0020000;
        st.st_nlink = 1;
    }
    if (copy_to_user((void*)statbuf, &st, sizeof(st)) != 0) return -1;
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
    if (len > (unsigned long)size) return -1;
    if (copy_to_user((void*)buf, real_cwd, len) != 0) return -1;
    return len;
}

static long sys_getdents64(trap_frame_t* frame, long fd, long buf_ptr, long count, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used || p->fds[fd].type != 0) return -1;
    if (!is_user_pointer((void*)buf_ptr) || count <= 0 || count > 1048576) return -1;
    vfs_node_t* dir = p->fds[fd].data.vnode;
    if (!dir) return -1;

    u32 max_entries = 256;
    vfs_dirent_t* kernel_entries = kmalloc(max_entries * sizeof(vfs_dirent_t));
    if (!kernel_entries) return -1;

    if (vfs_readdir(dir, kernel_entries, &max_entries) != 0) {
        kfree(kernel_entries);
        return -1;
    }

    u32 start = (u32)p->fds[fd].pos;
    if (start >= max_entries) {
        kfree(kernel_entries);
        return 0;
    }

    u8* out_buf = kmalloc((u64)count);
    if (!out_buf) {
        kfree(kernel_entries);
        return -1;
    }

    u32 pos = 0;
    u32 new_pos = start;

    for (u32 i = start; i < max_entries; i++) {
        u16 name_len = (u16)(strlen(kernel_entries[i].name) + 1);
        u16 reclen = (u16)((sizeof(struct linux_dirent64) + name_len + 7) & ~7);
        if (pos + reclen > (u32)count) break;

        struct linux_dirent64* ent = (struct linux_dirent64*)(out_buf + pos);
        ent->d_ino = i + 1;
        ent->d_off = i + 1;
        ent->d_reclen = reclen;
        ent->d_type = (kernel_entries[i].type == VFS_DIR) ? 4 : 8;
        memcpy(ent->d_name, kernel_entries[i].name, name_len);

        pos += reclen;
        new_pos = i + 1;
    }

    if (pos == 0) {
        kfree(out_buf);
        kfree(kernel_entries);
        return -1;
    }

    if (copy_to_user((void*)buf_ptr, out_buf, pos) != 0) {
        kfree(out_buf);
        kfree(kernel_entries);
        return -1;
    }

    p->fds[fd].pos = new_pos;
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

static long sys_partition_mount(trap_frame_t* frame, long dev, long point, long fstype_arg, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)dev) || !is_user_pointer((void*)point)) return -1;

    char dev_buf[32], point_buf[256], fs_buf[32];
    if (copy_string_from_user(dev_buf, (const char*)dev, 31) != 0) return -1;
    if (copy_string_from_user(point_buf, (const char*)point, 255) != 0) return -1;

    if (fstype_arg && is_user_pointer((void*)fstype_arg)) {
        if (copy_string_from_user(fs_buf, (const char*)fstype_arg, 31) != 0) {
            strcpy(fs_buf, "ufs");
        }
    } else {
        strcpy(fs_buf, "ufs");
    }

    if (vfs_mount_fs(fs_buf, dev_buf, point_buf) != 0) return -1;

    if (point_buf[0] == '/' && point_buf[1] == '\0') {
        void fs_set_current_dir(const char*);
        fs_set_current_dir("/");
    }

    return 0;
}

static long sys_partition_umount(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return vfs_unmount("/");
}

static long sys_socket(trap_frame_t* frame, long domain, long type, long protocol, long a4, long a5, long a6) {
    (void)frame; (void)type; (void)protocol; (void)a4; (void)a5; (void)a6;
    if (domain == 1) return unix_socket_create();
    return -1;
}

static long sys_connect(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)addrlen; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        struct { u16 fam; char path[108]; } un;
        if (copy_from_user(&un, (void*)addr, sizeof(un)) != 0) return -1;
        return unix_connect(fd, un.path);
    }
    return -1;
}

static long sys_send(trap_frame_t* frame, long fd, long buf, long len, long flags, long a5, long a6) {
    (void)frame; (void)flags; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8 *data = kmalloc(len);
        if (!data) return -1;
        if (copy_from_user(data, (void*)buf, len) != 0) { kfree(data); return -1; }
        int res = unix_send(fd, data, len);
        kfree(data);
        return res;
    }
    return -1;
}

static long sys_recv(trap_frame_t* frame, long fd, long buf, long len, long flags, long a5, long a6) {
    (void)frame; (void)flags; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (!is_user_pointer((void*)buf)) return -1;
    if (p->fds[fd].type == FD_TYPE_UNIX) {
        u8 *data = kmalloc(len);
        if (!data) return -1;
        int res = unix_recv(fd, data, len);
        if (res > 0) {
            if (copy_to_user((void*)buf, data, res) != 0) { kfree(data); return -1; }
        }
        kfree(data);
        return res;
    }
    return -1;
}

static long sys_meminfo(trap_frame_t* frame, long total, long used, long free, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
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

static long sys_gettime(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return get_ticks();
}

static long sys_ioctl(trap_frame_t* frame, long fd, long request, long arg, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;

    if (fd == 0 || fd == 1 || fd == 2) {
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
        return 0;
    }

    if (p->fds[fd].type == 1) {
        u32 size = (request >> 16) & 0x3FFF;
        void *kdata = NULL;
        if (size > 0 && arg != 0) {
            kdata = kmalloc(size);
            if (copy_from_user(kdata, (void*)arg, size) != 0) {
                kfree(kdata);
                return -1;
            }
        }
        int ret = drm_ioctl(request, (unsigned long)kdata);
        if (size > 0 && arg != 0 && ret >= 0) {
            copy_to_user((void*)arg, kdata, size);
        }
        if (kdata) kfree(kdata);
        return ret;
    }
    return -1;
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

static long sys_clone(trap_frame_t* frame, long flags, long child_stack, long parent_tidptr, long child_tidptr, long tls, long a6) {
    (void)frame; (void)a6;
    return sched_create_thread((u64)flags, (u64)child_stack, (u64)parent_tidptr, (u64)child_tidptr, (u64)tls, frame->rcx);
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

static long sys_futex(trap_frame_t* frame, long uaddr, long op, long val, long timeout, long uaddr2, long val3) {
    (void)frame; (void)timeout; (void)uaddr2; (void)val3;
    if (!is_user_pointer((void*)uaddr)) return -1;

    int op_cmd = op & 0x7F;
    if (op_cmd == 0) {
        int cur_val;
        if (copy_from_user(&cur_val, (void*)uaddr, sizeof(int)) != 0) return -1;
        if (cur_val == (int)val) {
            sched_block_on((void*)uaddr);
        }
        return 0;
    }
    if (op_cmd == 1) {
        if (val == 1) {
            sched_wake_one((void*)uaddr);
        } else {
            sched_wakeup((void*)uaddr);
        }
        return 0;
    }
    return -1;
}

static long sys_set_tid_address(trap_frame_t* frame, long tidptr, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p) return -1;
    p->clear_child_tid = (int*)tidptr;
    return p->pid;
}

static long sys_fork(trap_frame_t* frame, long a1, long a2, long a3, long a4, long a5, long a6) {
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return sched_fork(frame);
}

static long sys_dup(trap_frame_t* frame, long oldfd, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || oldfd < 0 || oldfd >= 32 || !p->fds[oldfd].used) return -1;

    int newfd = -1;
    for (int i = 0; i < 32; i++) {
        if (!p->fds[i].used) {
            newfd = i;
            break;
        }
    }
    if (newfd == -1) return -1;

    p->fds[newfd] = p->fds[oldfd];
    return newfd;
}

static long sys_dup2(trap_frame_t* frame, long oldfd, long newfd, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || oldfd < 0 || oldfd >= 32 || !p->fds[oldfd].used) return -1;
    if (newfd < 0 || newfd >= 32) return -1;

    if (oldfd == newfd) return newfd;

    p->fds[newfd] = p->fds[oldfd];
    p->fds[newfd].used = 1;
    return newfd;
}

static long sys_openat(trap_frame_t* frame, long dirfd, long path, long flags, long mode, long a5, long a6) {
    (void)frame; (void)dirfd; (void)a5; (void)a6;
    return sys_open(frame, path, flags, mode, 0, 0, 0);
}

static long sys_newfstatat(trap_frame_t* frame, long dirfd, long path, long statbuf, long flags, long a5, long a6) {
    (void)frame; (void)dirfd; (void)flags; (void)a5; (void)a6;
    return sys_stat(frame, path, statbuf, 0, 0, 0, 0);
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
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (iovcnt <= 0 || iovcnt > 1024) return -1;
    if (!is_user_pointer((void*)iov)) return -1;

    struct { u64 base; u64 len; } *user_iov = (void*)iov;
    long total = 0;

    for (int i = 0; i < iovcnt; i++) {
        struct { u64 base; u64 len; } ent;
        if (copy_from_user(&ent, &user_iov[i], sizeof(ent)) != 0) return -1;
        if (ent.len == 0) continue;

        long ret = sys_write(frame, fd, ent.base, ent.len, 0, 0, 0);
        if (ret < 0) return ret;
        total += ret;
        if ((u64)ret < ent.len) break;
    }

    return total;
}

static long sys_pipe2(trap_frame_t* frame, long pipefd, long flags, long a3, long a4, long a5, long a6) {
    (void)frame; (void)flags; (void)a3; (void)a4; (void)a5; (void)a6;
    return -1;
}

static long sys_dup3(trap_frame_t* frame, long oldfd, long newfd, long flags, long a4, long a5, long a6) {
    (void)frame; (void)flags; (void)a4; (void)a5; (void)a6;
    return sys_dup2(frame, oldfd, newfd, 0, 0, 0, 0);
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

typedef long (*syscall_t)(trap_frame_t*, long, long, long, long, long, long);
static syscall_t syscall_table[512];

#define POLLIN  0x0001
#define POLLOUT 0x0004

struct sys_pollfd {
    int fd;
    short events;
    short revents;
};

static long sys_poll(trap_frame_t* frame, long fds, long nfds, long timeout, long a4, long a5, long a6) {
    (void)frame; (void)a4; (void)a5; (void)a6;
    if (!is_user_pointer((void*)fds)) return -1;

    struct sys_pollfd kfds[32];
    if (nfds > 32) nfds = 32;
    if (nfds < 0) return -1;
    if (copy_from_user(kfds, (void*)fds, nfds * sizeof(struct sys_pollfd)) != 0) return -1;

    int ready = 0;
    for (int i = 0; i < nfds; i++) {
        kfds[i].revents = 0;
        if (kfds[i].fd == 0 && (kfds[i].events & POLLIN)) {
            if (keyboard_data_ready()) {
                kfds[i].revents |= POLLIN;
                ready++;
            }
        }
        if ((kfds[i].fd == 1 || kfds[i].fd == 2) && (kfds[i].events & POLLOUT)) {
            kfds[i].revents |= POLLOUT;
            ready++;
        }
    }

    if (ready == 0 && timeout != 0) {
        int sleep_ms = (timeout > 10) ? 10 : (timeout > 0 ? timeout : 1);
        sched_sleep(sleep_ms);
        for (int i = 0; i < nfds; i++) {
            if (kfds[i].fd == 0 && (kfds[i].events & POLLIN)) {
                if (keyboard_data_ready()) {
                    kfds[i].revents |= POLLIN;
                    ready++;
                }
            }
            if ((kfds[i].fd == 1 || kfds[i].fd == 2) && (kfds[i].events & POLLOUT)) {
                kfds[i].revents |= POLLOUT;
                ready++;
            }
        }
    }

    if (copy_to_user((void*)fds, kfds, nfds * sizeof(struct sys_pollfd)) != 0) return -1;
    return ready;
}

static long sys_bind(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)addrlen; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    struct { u16 fam; char path[108]; } un;
    if (copy_from_user(&un, (void*)addr, sizeof(un)) != 0) return -1;
    return unix_bind(fd, un.path);
}

static long sys_listen(trap_frame_t* frame, long fd, long backlog, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    return unix_listen(fd, backlog);
}

static long sys_accept(trap_frame_t* frame, long fd, long addr, long addrlen, long a4, long a5, long a6) {
    (void)frame; (void)addr; (void)addrlen; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    return unix_accept(fd);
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
    if (copy_string_from_user(p_buf, (const char*)path, 255) != 0) return -1;
    int res = vfs_readlink(p_buf, k_buf, 256);
    if (res < 0) return -1;
    if (copy_to_user((void*)buf, k_buf, res + 1) != 0) return -1;
    return res;
}

static long sys_fs_register(trap_frame_t* frame, long name, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    return 0;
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
    process_t *p = sched_current();
    if (!p || irq < 0 || irq > 15) return -1;
    p->irq_mask |= (1 << irq);
    return 0;
}

static long sys_irq_wait(trap_frame_t* frame, long irq, long a2, long a3, long a4, long a5, long a6) {
    (void)frame; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6;
    process_t *p = sched_current();
    if (!p || irq < 0 || irq > 15) return -1;

    while (!(p->irq_pending & (1 << irq))) {
        sched_yield();
    }

    p->irq_pending &= ~(1 << irq);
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
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;

    if (cmd == F_GETFL) {
        return p->fds[fd].flags;
    } else if (cmd == F_SETFL) {
        p->fds[fd].flags = (int)arg;
        return 0;
    }

    return -1;
}

int syscall_init(void) {
    for (int i = 0; i < 512; i++) syscall_table[i] = NULL;

    syscall_table[SYS_read] = sys_read;
    syscall_table[SYS_write] = sys_write;
    syscall_table[SYS_open] = sys_open;
    syscall_table[SYS_close] = sys_close;
    syscall_table[SYS_stat] = sys_stat;
    syscall_table[SYS_fstat] = sys_fstat;
    syscall_table[SYS_poll] = sys_poll;
    syscall_table[SYS_lseek] = sys_lseek;
    syscall_table[SYS_mmap] = sys_mmap;
    syscall_table[SYS_munmap] = sys_munmap;
    syscall_table[SYS_brk] = sys_brk;
    syscall_table[SYS_ioctl] = sys_ioctl;
    syscall_table[SYS_access] = sys_stat;
    syscall_table[SYS_dup] = sys_dup;
    syscall_table[SYS_dup2] = sys_dup2;
    syscall_table[SYS_getpid] = sys_getpid;
    syscall_table[SYS_getppid] = sys_getppid;
    syscall_table[SYS_socket] = sys_socket;
    syscall_table[SYS_connect] = sys_connect;
    syscall_table[SYS_accept] = sys_accept;
    syscall_table[SYS_sendto] = sys_send;
    syscall_table[SYS_recvfrom] = sys_recv;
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
    syscall_table[SYS_mkdir] = sys_mkdir;
    syscall_table[SYS_rmdir] = sys_rmdir;
    syscall_table[SYS_unlink] = sys_unlink;
    syscall_table[SYS_symlink] = sys_symlink;
    syscall_table[SYS_readlink] = sys_readlink;
    syscall_table[SYS_getuid] = sys_getpid;
    syscall_table[SYS_getgid] = sys_getpid;
    syscall_table[SYS_geteuid] = sys_getpid;
    syscall_table[SYS_getegid] = sys_getpid;
    syscall_table[SYS_gettid] = sys_getpid;
    syscall_table[321] = sys_setpgid;
    syscall_table[322] = sys_set_terminal_pgid;
    syscall_table[SYS_getdents64] = sys_getdents64;
    syscall_table[SYS_clock_gettime] = sys_gettime;
    syscall_table[SYS_sched_yield] = sys_yield;
    syscall_table[257] = sys_openat;
    syscall_table[262] = sys_newfstatat;
    syscall_table[19] = sys_readv;
    syscall_table[20] = sys_writev;
    syscall_table[293] = sys_pipe2;
    syscall_table[292] = sys_dup3;

    syscall_table[uSYS_disk_list] = sys_disk_list;
    syscall_table[uSYS_part_mount] = sys_partition_mount;
    syscall_table[uSYS_part_umount] = sys_partition_umount;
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

long syscall_handler_c(trap_frame_t* frame, long num) {
    long a1 = frame->rdi;
    long a2 = frame->rsi;
    long a3 = frame->rdx;
    long a4 = frame->r10;
    long a5 = frame->r8;
    long a6 = frame->r9;

    if (num < 0 || num >= 512 || !syscall_table[num]) {
        frame->rax = -1;
        return -1;
    }

    long ret = syscall_table[num](frame, a1, a2, a3, a4, a5, a6);
    frame->rax = ret;
    return ret;
}
