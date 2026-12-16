#include "../core/vfs.h"
#include "../core/memory.h"
#include "../core/sched.h"
#include "../core/zram.h"
#include "../../include/string.h"
#include "../../include/fs_auto.h"
#include "../../include/version.h"
#include "../drivers/gpu/drm.h"

extern int last_fault_get(char *out, int max);

extern u32 get_ticks(void);

#define PROC_UPTIME      1
#define PROC_MEMINFO     2
#define PROC_CPUINFO     3
#define PROC_VERSION     4
#define PROC_ZRAMINFO    7
#define PROC_PID_DIR     100
#define PROC_PID_CMDLINE 101
#define PROC_PID_COMM    110
#define PROC_PID_STATUS  102
#define PROC_PID_STAT    103
#define PROC_PID_MAPS    104
#define PROC_PID_FD_DIR  108
#define PROC_PID_FD_LINK 109
#define PROC_I915_DIAG   200

static vfs_fs_ops_t procfs_ops;

static void proc_cpuid(u32 leaf, u32 sub, u32* a, u32* b, u32* c, u32* d) {
    u32 ea, eb, ec, ed;
    __asm__ volatile("cpuid" : "=a"(ea), "=b"(eb), "=c"(ec), "=d"(ed)
                      : "a"(leaf), "c"(sub));
    if (a) *a = ea;
    if (b) *b = eb;
    if (c) *c = ec;
    if (d) *d = ed;
}

static void proc_cpu_topo(u32* logical, u32* cores, char* brand, u32 brandsz) {
    u32 maxleaf = 0, maxext = 0, a, b, c, d;
    proc_cpuid(0, 0, &maxleaf, 0, 0, 0);
    proc_cpuid(0x80000000u, 0, &maxext, 0, 0, 0);
    *logical = 1;
    *cores = 1;
    if (brand && brandsz > 1) { brand[0] = 0; }
    if (maxleaf >= 1) {
        proc_cpuid(1, 0, &a, &b, &c, &d);
        u32 n = (b >> 16) & 0xFF;
        if (n > 0 && n <= 256) *logical = n;
    }
    if (maxleaf >= 4) {
        proc_cpuid(4, 0, &a, &b, &c, &d);
        u32 n = ((a >> 26) & 0x3F) + 1;
        if (n > 0 && n <= 256) *cores = n;
    } else {
        *cores = *logical;
    }
    if (brand && brandsz > 4 && maxext >= 0x80000004u) {
        u32 vals[12];
        for (u32 i = 0; i < 3; i++) {
            proc_cpuid(0x80000002u + i, 0, &vals[i*4+0], &vals[i*4+1], &vals[i*4+2], &vals[i*4+3]);
        }
        u32 j = 0;
        while (j < brandsz - 1) {
            char ch = (char)((u8*)vals)[j];
            if (ch == 0) break;
            brand[j] = ch;
            j++;
        }
        brand[j] = 0;
        /* trim leading spaces */
        u32 k = 0;
        while (brand[k] == ' ' && brand[k]) k++;
        if (k > 0) {
            u32 m = 0;
            while (brand[k]) { brand[m++] = brand[k++]; }
            brand[m] = 0;
        }
    }
}

u32 proc_logical_cpus(void) {
    u32 logical = 1, cores = 1;
    proc_cpu_topo(&logical, &cores, 0, 0);
    if (logical == 0 || logical > 256) logical = 1;
    return logical;
}

static int procfs_read(vfs_node_t* node, void* buf, u64 size, u64 offset) {
    if (!node || node->type != VFS_FILE) return -1;

    char tmp[4096];
    int len = 0;
    u32 ptype = (u32)(u64)node->fs_data;

    switch (ptype) {
        case PROC_UPTIME: {
            u64 ticks = get_ticks();
            u64 sec = ticks / 1000;
            u64 frac = ticks % 1000;
            len = snprintf(tmp, sizeof(tmp), "%lu.%03lu %lu.%03lu\n",
                (unsigned long)sec, (unsigned long)frac,
                (unsigned long)sec, (unsigned long)frac);
            break;
        }
        case PROC_MEMINFO: {
            /* pmm_total covers all RAM ranges incl. the heap-reserved
             * quarters; adding heap used+free double-counted the heap
             * (MemTotal read ~200MB high on a 768MB guest). */
            u64 total = pmm_total_bytes();
            if (total == 0) total = memory_used() + memory_free() + pmm_total_bytes();
            u64 used = memory_used();
            u64 free_mem = memory_free() + pmm_free_bytes();
            len = snprintf(tmp, sizeof(tmp),
                "MemTotal:       %lu kB\n"
                "MemFree:        %lu kB\n"
                "MemAvailable:   %lu kB\n"
                "Buffers:          0 kB\n"
                "Cached:           0 kB\n"
                "SwapCached:       0 kB\n"
                "Shmem:            0 kB\n"
                "MemUsed:        %lu kB\n"
                "SwapTotal:        0 kB\n"
                "SwapFree:         0 kB\n",
                (unsigned long)(total / 1024),
                (unsigned long)(free_mem / 1024),
                (unsigned long)(free_mem / 1024),
                (unsigned long)(used / 1024));
            break;
        }
        case PROC_CPUINFO: {
            u32 logical = 1, cores = 1;
            char brand[64];
            proc_cpu_topo(&logical, &cores, brand, sizeof(brand));
            if (brand[0] == 0) { strncpy(brand, "UTMS7 Virtual CPU", sizeof(brand)-1); brand[sizeof(brand)-1]=0; }
            len = 0;
            if (logical > 32) logical = 32;
            for (u32 ci = 0; ci < logical; ci++) {
                int w = snprintf(tmp + len, sizeof(tmp) - (u32)len,
                    "processor\t: %u\n"
                    "vendor_id\t: GenuineIntel\n"
                    "model name\t: %s\n"
                    "cpu family\t: 6\n"
                    "siblings\t: %u\n"
                    "cpu cores\t: %u\n"
                    "\n",
                    ci, brand, logical, cores);
                if (w < 0) break;
                len += w;
                if ((u32)len >= sizeof(tmp) - 256) break;
            }
            break;
        }
        case PROC_VERSION: {
            len = snprintf(tmp, sizeof(tmp), "UTMS7 version " UTMS_VERSION_STRING " (utms7@utms7) (wand2c) #1\n");
            break;
        }
        case 11: { /* /proc/sys/kernel/osrelease */
            len = snprintf(tmp, sizeof(tmp), "utms7-" UTMS_VERSION_STRING "\n");
            break;
        }
        case 12: { /* /proc/sys/kernel/hostname */
            len = snprintf(tmp, sizeof(tmp), "utms7\n");
            break;
        }
        case 13: { /* /proc/sys/kernel/ostype */
            len = snprintf(tmp, sizeof(tmp), "UTMS7\n");
            break;
        }
        case 14: { /* /proc/sys/kernel/version */
            len = snprintf(tmp, sizeof(tmp), "#1 SMP PREEMPT_DYNAMIC utms7 " UTMS_VERSION_STRING "\n");
            break;
        }
        case 8: { /* filesystems */
            extern int vfs_get_fs_names(char *buf, int max);
            len = vfs_get_fs_names(tmp, (int)sizeof(tmp));
            if (len <= 0) len = snprintf(tmp, sizeof(tmp), "nodev\tramfs\nnodev\tprocfs\nnodev\tdevfs\n\tufs\n\tfat32\n\text4\n");
            break;
        }
        case 9: { /* stat */
            u64 ticks = get_ticks();
            {
                process_t* plist[MAX_PROCESSES];
                u32 pcount = (u32)sched_get_processes(plist, MAX_PROCESSES);
                u32 running = 0;
                for (u32 pi = 0; pi < pcount; pi++) {
                    if (plist[pi]->state == PROC_RUNNING || plist[pi]->state == PROC_READY) running++;
                }
                len = snprintf(tmp, sizeof(tmp),
                    "cpu  %lu 0 0 0 0 0 0 0 0 0\n"
                    "cpu0 %lu 0 0 0 0 0 0 0 0 0\n"
                    "intr 0\nctxt %lu\nbtime 0\nprocesses %u\nprocs_running %u\nprocs_blocked 0\n",
                    (unsigned long)ticks, (unsigned long)ticks,
                    (unsigned long)ticks, pcount, running);
            }
            break;
        }
        case 10: { /* loadavg */
            {
                process_t* plist2[MAX_PROCESSES];
                u32 pc = (u32)sched_get_processes(plist2, MAX_PROCESSES);
                if (pc == 0) pc = 1;
                len = snprintf(tmp, sizeof(tmp), "0.00 0.00 0.00 %u/%u %u\n", pc, pc, pc);
            }
            break;
        }
        case PROC_ZRAMINFO: {
            zram_stats_t zs;
            zram_get_stats(&zs);
            len = snprintf(tmp, sizeof(tmp),
                "enabled: %d\nslots_used: %lu\nslots_max: %lu\norig_bytes: %lu\nstored_bytes: %lu\ncompress_ops: %lu\ndecompress_ops: %lu\nreclaim_pages: %lu\nfault_pages: %lu\nraw_pages: %lu\nfail_alloc: %lu\n",
                zram_enabled(), (unsigned long)zs.slots_used, (unsigned long)zs.slots_max,
                (unsigned long)zs.orig_bytes, (unsigned long)zs.stored_bytes,
                (unsigned long)zs.compress_ops, (unsigned long)zs.decompress_ops,
                (unsigned long)zs.reclaim_pages, (unsigned long)zs.fault_pages,
                (unsigned long)zs.raw_pages, (unsigned long)zs.fail_alloc);
            break;
        }
        case PROC_I915_DIAG: {
            extern int drm_get_diag(char *out, int max);
            extern int i915_get_diag(char *out, int max);
            extern int amdgpu_get_diag(char *out, int max);
            extern int nouveau_get_diag(char *out, int max);
            len = 0;
            int n = drm_get_diag(tmp + len, (int)sizeof(tmp) - len);
            if (n > 0) len += n;
            n = i915_get_diag(tmp + len, (int)sizeof(tmp) - len);
            if (n > 0) len += n;
            n = amdgpu_get_diag(tmp + len, (int)sizeof(tmp) - len);
            if (n > 0) len += n;
            n = nouveau_get_diag(tmp + len, (int)sizeof(tmp) - len);
            if (n > 0) len += n;
            break;
        }
        case 5: { /* mounts */
            extern int vfs_list_mounts(char* buf, int max);
            len = vfs_list_mounts(tmp, (int)sizeof(tmp));
            if (len <= 0) len = snprintf(tmp, sizeof(tmp), "ramfs / ramfs rw 0 0\n");
            break;
        }
        case 210: { /* fb */
            extern drm_device_t drm_dev;
            len = snprintf(tmp, sizeof(tmp),
                "0 DRM emulated\n"
                "size=%ux%u\n"
                "pitch=%u\n"
                "bpp=%u\n"
                "phys=%llx\n"
                "vaddr=%llx\n",
                drm_dev.primary_fb.width, drm_dev.primary_fb.height,
                drm_dev.primary_fb.pitch, drm_dev.primary_fb.bpp,
                (unsigned long long)drm_dev.primary_fb.paddr,
                (unsigned long long)drm_dev.primary_fb.vaddr);
            break;
        }
        case 211: { /* last_fault */
            len = last_fault_get(tmp, (int)sizeof(tmp));
            if (len <= 0) len = snprintf(tmp, sizeof(tmp), "none\n");
            break;
        }
        case 6: { /* self/maps */ 
            process_t* p=sched_current();
            if (p) len = snprintf(tmp, sizeof(tmp), "00400000-%08lx r-xp 00000000 00:00 0 %s\n%08lx-%08lx rw-p 00000000 00:00 0 [heap]\n7ffffffde000-7ffffffff000 rw-p 00000000 00:00 0 [stack]\n",
                (unsigned long)(p->heap_start?p->heap_start:0x401000), p->name[0]?p->name:"/init",
                (unsigned long)p->heap_start, (unsigned long)p->heap_end);
            else len = snprintf(tmp, sizeof(tmp), "00400000-00401000 r-xp 00000000 00:00 0 /init\n");
            break;
        }
        case PROC_PID_CMDLINE: {
            u32 pid = (u32)(u64)node->private;
            process_t* procs[MAX_PROCESSES];
            int count = sched_get_processes(procs, MAX_PROCESSES);
            for (int i = 0; i < count; i++) {
                if (procs[i]->pid == (int)pid) {
                    len = snprintf(tmp, sizeof(tmp), "%s\n", procs[i]->name);
                    break;
                }
            }
            break;
        }
        case PROC_PID_COMM: {
            u32 pid = (u32)(u64)node->private;
            process_t* procs[MAX_PROCESSES];
            int count = sched_get_processes(procs, MAX_PROCESSES);
            for (int i = 0; i < count; i++) {
                if (procs[i]->pid == (int)pid) {
                    len = snprintf(tmp, sizeof(tmp), "%s\n", procs[i]->name);
                    break;
                }
            }
            break;
        }
        case PROC_PID_STATUS: {
            u32 pid = (u32)(u64)node->private;
            process_t* procs[MAX_PROCESSES];
            int count = sched_get_processes(procs, MAX_PROCESSES);
            for (int i = 0; i < count; i++) {
                if (procs[i]->pid == (int)pid) {
                    const char* state_str = "R";
                    if (procs[i]->state == 3) state_str = "S";
                    else if (procs[i]->state == 4) state_str = "B";
                    else if (procs[i]->state == 5) state_str = "Z";
                    {
                        u64 ign = 0;
                        for (int sg = 1; sg < 64; sg++) if (procs[i]->sig_handlers[sg] == 1) ign |= 1ULL << (sg - 1);
                        len = snprintf(tmp, sizeof(tmp),
                            "Name:\t%s\nState:\t%s\nPid:\t%d\nPPid:\t%d\nUid:\t%u\t%u\t%u\t%u\nGid:\t%u\t%u\t%u\t%u\nSigBlk:\t%016llx\nSigIgn:\t%016llx\nNoNewPrivs:\t%u\n",
                            procs[i]->name, state_str,
                            procs[i]->pid, procs[i]->ppid,
                            procs[i]->uid, procs[i]->euid, procs[i]->euid, procs[i]->euid,
                            procs[i]->gid, procs[i]->egid, procs[i]->egid, procs[i]->egid,
                            (unsigned long long)procs[i]->sig_mask,
                            (unsigned long long)ign,
                            procs[i]->no_new_privs);
                    }
                    break;
                }
            }
            break;
        }
        case PROC_PID_STAT: {
            u32 pid = (u32)(u64)node->private;
            process_t* procs[MAX_PROCESSES];
            int count = sched_get_processes(procs, MAX_PROCESSES);
            for (int i = 0; i < count; i++) {
                if (procs[i]->pid == (int)pid) {
                    char state = 'R';
                    if (procs[i]->state == 3) state = 'S';
                    else if (procs[i]->state == 4) state = 'D';
                    else if (procs[i]->state == 5) state = 'Z';
                    len = snprintf(tmp, sizeof(tmp),
                        "%d (%s) %c %d %d %d 0 0 0 0 0 0 0 0 0 0 1 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n",
                        procs[i]->pid, procs[i]->name[0]?procs[i]->name:"unknown", state,
                        procs[i]->ppid, procs[i]->pid, procs[i]->pid);
                    break;
                }
            }
            break;
        }
        case PROC_PID_MAPS: {
            u32 pid = (u32)(u64)node->private;
            process_t* procs[MAX_PROCESSES];
            int count = sched_get_processes(procs, MAX_PROCESSES);
            for (int i = 0; i < count; i++) {
                if (procs[i]->pid == (int)pid) {
                    u64 heap_s = procs[i]->heap_start ? procs[i]->heap_start : 0x401000;
                    u64 heap_e = procs[i]->heap_end ? procs[i]->heap_end : heap_s;
                    len = snprintf(tmp, sizeof(tmp),
                        "00400000-%08lx r-xp 00000000 00:00 0 %s\n"
                        "%08lx-%08lx rw-p 00000000 00:00 0 [heap]\n"
                        "7ffffffde000-7ffffffff000 rw-p 00000000 00:00 0 [stack]\n",
                        (unsigned long)heap_s, procs[i]->name[0]?procs[i]->name:"/init",
                        (unsigned long)heap_s, (unsigned long)heap_e);
                    break;
                }
            }
            break;
        }
        default:
            return -1;
    }

    if (len <= 0) return 0;
    if (offset >= (u64)len) return 0;
    u64 to_copy = (u64)len - offset;
    if (size < to_copy) to_copy = size;
    memcpy(buf, tmp + offset, to_copy);
    return (int)to_copy;
}

static vfs_node_t* procfs_make_file(const char* name, u32 ptype, vfs_node_t* parent) {
    vfs_node_t* n = vfs_create_node(name, VFS_FILE);
    if (!n) return NULL;
    n->mode = 0444;
    n->fs = &procfs_ops;
    n->fs_data = (void*)(u64)ptype;
    n->private = NULL;
    n->parent = parent;
    n->next = parent->children;
    parent->children = n;
    return n;
}

static int procfs_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || dir->type != VFS_DIR || !name || !out) return -1;

    vfs_node_t* c = dir->children;
    while (c) {
        if (strcmp(c->name, name) == 0) {
            *out = c;
            return 0;
        }
        c = c->next;
    }

    if (strcmp(name, "uptime") == 0) {
        vfs_node_t* n = procfs_make_file("uptime", PROC_UPTIME, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "meminfo") == 0) {
        vfs_node_t* n = procfs_make_file("meminfo", PROC_MEMINFO, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "cpuinfo") == 0) {
        vfs_node_t* n = procfs_make_file("cpuinfo", PROC_CPUINFO, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "version") == 0) {
        vfs_node_t* n = procfs_make_file("version", PROC_VERSION, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "zraminfo") == 0) {
        vfs_node_t* n = procfs_make_file("zraminfo", PROC_ZRAMINFO, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "filesystems") == 0) {
        vfs_node_t* n = procfs_make_file("filesystems", 8, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "stat") == 0) {
        vfs_node_t* n = procfs_make_file("stat", 9, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "loadavg") == 0) {
        vfs_node_t* n = procfs_make_file("loadavg", 10, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "mounts") == 0) {
        vfs_node_t* n = procfs_make_file("mounts", 5, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "last_fault") == 0) {
        vfs_node_t* n = procfs_make_file("last_fault", 211, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "i915_diag") == 0) {
        vfs_node_t* n = procfs_make_file("i915_diag", PROC_I915_DIAG, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "fb") == 0) {
        vfs_node_t* n = procfs_make_file("fb", 210, dir);
        if (!n) return -1;
        *out = n;
        return 0;
    }
    if (strcmp(name, "sys") == 0) {
        vfs_node_t* n = vfs_create_node("sys", VFS_DIR);
        if (!n) return -1;
        n->mode = 0555; n->fs = &procfs_ops; n->fs_data = (void*)(u64)15; n->parent = dir;
        n->next = dir->children; dir->children = n; *out = n; return 0;
    }
    if (strcmp(name, "self") == 0) {
        process_t* cur = sched_current();
        if (!cur) return -1;
        char pidname[16]; snprintf(pidname, sizeof(pidname), "%d", cur->pid);
        return procfs_lookup(dir, pidname, out);
    }

    u32 pid = 0;
    int is_num = 1;
    for (int i = 0; name[i]; i++) {
        if (name[i] < '0' || name[i] > '9') { is_num = 0; break; }
        pid = pid * 10 + (name[i] - '0');
    }

    if (is_num && pid > 0) {
        process_t* procs[MAX_PROCESSES];
        int count = sched_get_processes(procs, MAX_PROCESSES);
        int found = 0;
        for (int i = 0; i < count; i++) {
            if (procs[i]->pid == (int)pid) { found = 1; break; }
        }
        if (!found) return -1;

        vfs_node_t* n = vfs_create_node(name, VFS_DIR);
        if (!n) return -1;
        n->mode = 0555;
        n->fs = &procfs_ops;
        n->fs_data = (void*)(u64)PROC_PID_DIR;
        n->private = NULL;
        n->parent = dir;
        n->next = dir->children;
        dir->children = n;
        *out = n;
        return 0;
    }

    return -1;
}

static int procfs_pid_fd_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || !name || !out) return -1;
    u32 pid = (u32)(u64)dir->private;
    int fd = -1;
    int is_num = 1;
    for (int i=0; name[i]; i++) { if (name[i]<'0'||name[i]>'9'){is_num=0;break;} fd = (fd<0?0:fd)*10 + (name[i]-'0'); }
    if (!is_num || fd < 0) return -1;
    process_t* procs[MAX_PROCESSES];
    int count = sched_get_processes(procs, MAX_PROCESSES);
    for (int i=0;i<count;i++) {
        if (procs[i]->pid == (int)pid) {
            if (fd >= 32 || !procs[i]->fds[fd].used) return -1;
            char fdname[16]; snprintf(fdname,sizeof(fdname),"%d",fd);
            vfs_node_t* c = dir->children;
            while (c) { if (strcmp(c->name, fdname)==0) { *out=c; return 0; } c=c->next; }
            vfs_node_t* n = vfs_create_node(fdname, VFS_SYMLINK);
            if (!n) return -1;
            n->mode=0777; n->fs=&procfs_ops; n->fs_data=(void*)(u64)PROC_PID_FD_LINK;
            n->private=(void*)(u64)((pid<<16)|(u32)fd);
            n->parent=dir; n->next=dir->children; dir->children=n; *out=n; return 0;
        }
    }
    return -1;
}

static int procfs_pid_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    if (!dir || !name || !out) return -1;

    u32 pid = 0;
    const char* parent_name = dir->name;
    for (int i = 0; parent_name[i]; i++) {
        if (parent_name[i] < '0' || parent_name[i] > '9') return -1;
        pid = pid * 10 + (parent_name[i] - '0');
    }

    vfs_node_t* c = dir->children;
    while (c) {
        if (strcmp(c->name, name) == 0) {
            *out = c;
            return 0;
        }
        c = c->next;
    }

    if (strcmp(name, "cmdline") == 0) {
        vfs_node_t* n = procfs_make_file("cmdline", PROC_PID_CMDLINE, dir);
        if (!n) return -1;
        n->private = (void*)(u64)pid;
        *out = n;
        return 0;
    }
    if (strcmp(name, "comm") == 0) {
        vfs_node_t* n = procfs_make_file("comm", PROC_PID_COMM, dir);
        if (!n) return -1;
        n->private = (void*)(u64)pid;
        *out = n;
        return 0;
    }
    if (strcmp(name, "status") == 0) {
        vfs_node_t* n = procfs_make_file("status", PROC_PID_STATUS, dir);
        if (!n) return -1;
        n->private = (void*)(u64)pid;
        *out = n;
        return 0;
    }
    if (strcmp(name, "stat") == 0) {
        vfs_node_t* n = procfs_make_file("stat", PROC_PID_STAT, dir);
        if (!n) return -1;
        n->private = (void*)(u64)pid;
        *out = n;
        return 0;
    }
    if (strcmp(name, "maps") == 0) {
        vfs_node_t* n = procfs_make_file("maps", PROC_PID_MAPS, dir);
        if (!n) return -1;
        n->private = (void*)(u64)pid;
        *out = n;
        return 0;
    }
    if (strcmp(name, "exe") == 0) {
        vfs_node_t* n = vfs_create_node("exe", VFS_SYMLINK);
        if (!n) return -1;
        n->mode = 0777; n->fs=&procfs_ops; n->fs_data=(void*)(u64)105; n->private=(void*)(u64)pid;
        n->parent=dir; n->next=dir->children; dir->children=n; *out=n; return 0;
    }
    if (strcmp(name, "cwd") == 0) {
        vfs_node_t* n = vfs_create_node("cwd", VFS_SYMLINK);
        if (!n) return -1;
        n->mode = 0777; n->fs=&procfs_ops; n->fs_data=(void*)(u64)106; n->private=(void*)(u64)pid;
        n->parent=dir; n->next=dir->children; dir->children=n; *out=n; return 0;
    }
    if (strcmp(name, "root") == 0) {
        vfs_node_t* n = vfs_create_node("root", VFS_SYMLINK);
        if (!n) return -1;
        n->mode = 0777; n->fs=&procfs_ops; n->fs_data=(void*)(u64)107; n->private=(void*)(u64)pid;
        n->parent=dir; n->next=dir->children; dir->children=n; *out=n; return 0;
    }
    if (strcmp(name, "fd") == 0) {
        vfs_node_t* n = vfs_create_node("fd", VFS_DIR);
        if (!n) return -1;
        n->mode = 0555; n->fs=&procfs_ops; n->fs_data=(void*)(u64)PROC_PID_FD_DIR; n->private=(void*)(u64)pid;
        n->parent=dir; n->next=dir->children; dir->children=n; *out=n; return 0;
    }

    return -1;
}

static int procfs_sys_kernel_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    vfs_node_t* c = dir->children;
    while (c) { if (strcmp(c->name, name) == 0) { *out = c; return 0; } c = c->next; }
    u32 t = 0;
    if (strcmp(name, "osrelease") == 0) t = 11;
    else if (strcmp(name, "hostname") == 0) t = 12;
    else if (strcmp(name, "ostype") == 0) t = 13;
    else if (strcmp(name, "version") == 0) t = 14;
    else return -1;
    vfs_node_t* n = procfs_make_file(name, t, dir);
    if (!n) return -1;
    *out = n;
    return 0;
}

static int procfs_sys_lookup(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    vfs_node_t* c = dir->children;
    while (c) { if (strcmp(c->name, name) == 0) { *out = c; return 0; } c = c->next; }
    if (strcmp(name, "kernel") == 0) {
        vfs_node_t* n = vfs_create_node("kernel", VFS_DIR);
        if (!n) return -1;
        n->mode = 0555; n->fs = &procfs_ops; n->fs_data = (void*)(u64)16; n->parent = dir;
        n->next = dir->children; dir->children = n; *out = n; return 0;
    }
    return -1;
}

static int procfs_lookup_dispatch(vfs_node_t* dir, const char* name, vfs_node_t** out) {
    u32 ptype = (u32)(u64)dir->fs_data;
    if (ptype == PROC_PID_DIR) return procfs_pid_lookup(dir, name, out);
    if (ptype == PROC_PID_FD_DIR) return procfs_pid_fd_lookup(dir, name, out);
    if (ptype == 15) return procfs_sys_lookup(dir, name, out);
    if (ptype == 16) return procfs_sys_kernel_lookup(dir, name, out);
    return procfs_lookup(dir, name, out);
}

static int procfs_readdir(vfs_node_t* dir, vfs_dirent_t* entries, u32* count) {
    if (!dir || dir->type != VFS_DIR || !entries || !count) return -1;

    u32 max = *count;
    u32 n = 0;
    u32 ptype = (u32)(u64)dir->fs_data;

    if (ptype == PROC_PID_DIR) {
        vfs_node_t* c = dir->children;
        while (c && n < max) {
            strncpy(entries[n].name, c->name, VFS_MAX_NAME - 1);
            entries[n].name[VFS_MAX_NAME - 1] = '\0';
            entries[n].type = c->type;
            entries[n].size = 0;
            n++;
            c = c->next;
        }
        if (n < max) {
            strncpy(entries[n].name, "cmdline", VFS_MAX_NAME - 1);
            entries[n].type = VFS_FILE;
            entries[n].size = 0;
            n++;
        }
        if (n < max) {
            strncpy(entries[n].name, "comm", VFS_MAX_NAME - 1);
            entries[n].type = VFS_FILE;
            entries[n].size = 0;
            n++;
        }
        if (n < max) {
            strncpy(entries[n].name, "status", VFS_MAX_NAME - 1);
            entries[n].type = VFS_FILE;
            entries[n].size = 0;
            n++;
        }
        if (n < max) {
            strncpy(entries[n].name, "stat", VFS_MAX_NAME - 1);
            entries[n].type = VFS_FILE;
            entries[n].size = 0;
            n++;
        }
        if (n < max) {
            strncpy(entries[n].name, "maps", VFS_MAX_NAME - 1);
            entries[n].type = VFS_FILE;
            entries[n].size = 0;
            n++;
        }
        if (n < max) { strncpy(entries[n].name, "exe", VFS_MAX_NAME - 1); entries[n].type = VFS_SYMLINK; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "cwd", VFS_MAX_NAME - 1); entries[n].type = VFS_SYMLINK; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "root", VFS_MAX_NAME - 1); entries[n].type = VFS_SYMLINK; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "fd", VFS_MAX_NAME - 1); entries[n].type = VFS_DIR; entries[n].size = 0; n++; }
        *count = n;
        return 0;
    }

    if (ptype == PROC_PID_FD_DIR) {
        u32 pid = (u32)(u64)dir->private;
        process_t* procs[MAX_PROCESSES];
        int pcount = sched_get_processes(procs, MAX_PROCESSES);
        for (int i=0;i<pcount;i++) {
            if (procs[i]->pid == (int)pid) {
                for (int fd=0; fd<32 && n<max; fd++) {
                    if (!procs[i]->fds[fd].used) continue;
                    char fdname[16]; snprintf(fdname,sizeof(fdname),"%d",fd);
                    strncpy(entries[n].name, fdname, VFS_MAX_NAME - 1);
                    entries[n].name[VFS_MAX_NAME - 1] = 0;
                    entries[n].type = VFS_SYMLINK;
                    entries[n].size = 0;
                    n++;
                }
                break;
            }
        }
        *count = n;
        return 0;
    }
    if (ptype == 15) { /* /proc/sys */
        if (n < max) { strncpy(entries[n].name, "kernel", VFS_MAX_NAME - 1); entries[n].type = VFS_DIR; entries[n].size = 0; n++; }
        *count = n; return 0;
    }
    if (ptype == 16) { /* /proc/sys/kernel */
        if (n < max) { strncpy(entries[n].name, "osrelease", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "hostname", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "ostype", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
        if (n < max) { strncpy(entries[n].name, "version", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
        *count = n; return 0;
    }

    if (n < max) { strncpy(entries[n].name, "uptime", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "meminfo", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "cpuinfo", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "version", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "zraminfo", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "mounts", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "filesystems", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "stat", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "loadavg", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "i915_diag", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "fb", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "last_fault", VFS_MAX_NAME - 1); entries[n].type = VFS_FILE; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "self", VFS_MAX_NAME - 1); entries[n].type = VFS_DIR; entries[n].size = 0; n++; }
    if (n < max) { strncpy(entries[n].name, "sys", VFS_MAX_NAME - 1); entries[n].type = VFS_DIR; entries[n].size = 0; n++; }

    process_t* procs[MAX_PROCESSES];
    int pcount = sched_get_processes(procs, MAX_PROCESSES);
    for (int i = 0; i < pcount && n < max; i++) {
        char pname[16];
        snprintf(pname, sizeof(pname), "%d", procs[i]->pid);
        strncpy(entries[n].name, pname, VFS_MAX_NAME - 1);
        entries[n].name[VFS_MAX_NAME - 1] = '\0';
        entries[n].type = VFS_DIR;
        entries[n].size = 0;
        n++;
    }

    vfs_node_t* c = dir->children;
    while (c && n < max) {
        int dup = 0;
        for (u32 j = 0; j < n; j++) {
            if (strcmp(entries[j].name, c->name) == 0) { dup = 1; break; }
        }
        if (!dup) {
            strncpy(entries[n].name, c->name, VFS_MAX_NAME - 1);
            entries[n].name[VFS_MAX_NAME - 1] = '\0';
            entries[n].type = c->type;
            entries[n].size = 0;
            n++;
        }
        c = c->next;
    }

    *count = n;
    return 0;
}

static int procfs_stat(vfs_node_t* node, u64* size, u32* mode, u8* is_dir) {
    if (!node) return -1;
    if (size) *size = 0;
    if (mode) *mode = node->mode;
    if (is_dir) *is_dir = (node->type == VFS_DIR) ? 1 : 0;
    return 0;
}

static int procfs_mount(vfs_node_t** root, const char* dev) {
    (void)dev;
    if (!root) return -1;
    vfs_node_t* n = vfs_create_node("", VFS_DIR);
    if (!n) return -1;
    n->mode = 0555;
    n->fs = &procfs_ops;
    n->fs_data = (void*)(u64)0;
    *root = n;
    return 0;
}

static int procfs_unmount(vfs_node_t* root) {
    if (!root) return -1;
    vfs_node_t* c = root->children;
    while (c) {
        vfs_node_t* next = c->next;
        vfs_node_t* cc = c->children;
        while (cc) {
            vfs_node_t* cnext = cc->next;
            kfree(cc);
            cc = cnext;
        }
        kfree(c);
        c = next;
    }
    kfree(root);
    return 0;
}

static int procfs_readlink(vfs_node_t* node, char* buf, u32 size) {
    if (!node || !buf || size == 0) return -1;
    u32 ptype = (u32)(u64)node->fs_data;
    if (ptype == PROC_PID_FD_LINK) {
        u32 val = (u32)(u64)node->private;
        u32 pid = val >> 16;
        u32 fd = val & 0xFFFF;
        process_t* procs[MAX_PROCESSES];
        int count = sched_get_processes(procs, MAX_PROCESSES);
        for (int i = 0; i < count; i++) {
            if (procs[i]->pid == (int)pid) {
                if ((int)fd >= 32 || !procs[i]->fds[fd].used) return -1;
                fd_entry_t *e = &procs[i]->fds[fd];
                char tmpb[128];
                const char *name = tmpb;
                if (e->type == FD_TYPE_FILE || e->type == FD_TYPE_DRM) {
                    if (e->data.vnode) {
                        char pbuf[128];
                        if (vfs_node_path(e->data.vnode, pbuf, sizeof(pbuf)) == 0 && pbuf[0]) {
                            strncpy(tmpb, pbuf, sizeof(tmpb)-1); tmpb[sizeof(tmpb)-1]=0;
                        } else if (e->data.vnode->name[0]) {
                            snprintf(tmpb, sizeof(tmpb), "/%s", e->data.vnode->name);
                        } else snprintf(tmpb, sizeof(tmpb), "fd:%u", fd);
                    } else snprintf(tmpb, sizeof(tmpb), "fd:%u", fd);
                } else if (e->type == 6) snprintf(tmpb, sizeof(tmpb), "pipe:[%u]", fd);
                else if (e->type == 7) snprintf(tmpb, sizeof(tmpb), "pipe:[%u]", fd);
                else if (e->type == 8) snprintf(tmpb, sizeof(tmpb), "anon_inode:[epoll]");
                else if (e->type == 9) snprintf(tmpb, sizeof(tmpb), "anon_inode:[eventfd]");
                else if (e->type == 10) snprintf(tmpb, sizeof(tmpb), "anon_inode:[timerfd]");
                else snprintf(tmpb, sizeof(tmpb), "fd:%u", fd);
                int n = 0;
                for (int j=0; name[j] && n < (int)size-1; j++) buf[n++]=name[j];
                buf[n]='\0';
                return n;
            }
        }
        return -1;
    }
    if (ptype == 105 || ptype == 106 || ptype == 107) { /* exe/cwd/root */
        u32 pid = (u32)(u64)node->private;
        process_t* procs[MAX_PROCESSES];
        int count = sched_get_processes(procs, MAX_PROCESSES);
        for (int i = 0; i < count; i++) {
            if (procs[i]->pid == (int)pid) {
                const char *name;
                extern const char* fs_get_current_dir(void);
                if (ptype == 106) name = (procs[i] == sched_current()) ? fs_get_current_dir() : "/";
                else if (ptype == 107) name = procs[i]->chroot_path[0] ? procs[i]->chroot_path : "/";
                else name = procs[i]->exe_path[0] ? procs[i]->exe_path : (procs[i]->name[0] ? procs[i]->name : "/init");
                int n = 0;
                if (name[0] != '/') { if (n < (int)size-1) buf[n++]='/'; }
                for (int j=0; name[j] && n < (int)size-1; j++) buf[n++]=name[j];
                buf[n]='\0';
                return n;
            }
        }
        return -1;
    }
    return -1;
}

static vfs_fs_ops_t procfs_ops = {
    .name = "procfs",
    .mount = procfs_mount,
    .unmount = procfs_unmount,
    .lookup = procfs_lookup_dispatch,
    .create = NULL,
    .mkdir = NULL,
    .unlink = NULL,
    .symlink = NULL,
    .readlink = procfs_readlink,
    .read = procfs_read,
    .write = NULL,
    .readdir = procfs_readdir,
    .stat = procfs_stat,
    .rename = NULL,
    .format = NULL
};

int procfs_register(void) {
    return vfs_register_fs(&procfs_ops);
}

FS_REGISTER("procfs", procfs_register);
