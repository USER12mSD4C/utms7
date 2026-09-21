#ifndef SCHED_H
#define SCHED_H

#include "../include/types.h"
#include "vfs.h"

#define PROC_UNUSED     0
#define PROC_READY      1
#define PROC_RUNNING    2
#define PROC_SLEEPING   3
#define PROC_BLOCKED    4
#define PROC_ZOMBIE     5

#define FD_TYPE_FILE 0
#define FD_TYPE_DRM  1
#define FD_TYPE_TCP  2
#define FD_TYPE_UNIX 3

#define TIME_SLICE_MS   10
#define MAX_PROCESSES       64
#define KERNEL_STACK_SIZE   16384

typedef struct {
    int used;
    int type;
    union {
        vfs_node_t* vnode;
        void* unix_sock;
        void* tcp_sock;
    } data;
    u64 pos;
    int flags;
} fd_entry_t;

typedef struct process {
    u32 pid;
    u32 ppid;
    char name[32];
    u8 state;
    u64 kstack;
    u64 kstack_top;
    u64 cr3;
    u32 ticks_left;
    u32 sleep_until;
    int exit_code;
    struct process* waiting_for;
    struct process* next;
    u64 heap_start;
    u64 heap_end;
    fd_entry_t fds[32];
    u64 user_rip;
    u64 user_rsp;
    u32 irq_mask;
    u32 irq_pending;
    u32 pgid;
    u8 sig_disp[32];
    int pending_signal;
    u32 terminal_pgid;
    char chroot_path[256];
    u8 fpu_context[512] __attribute__((aligned(16)));
    u64 fs_base;
    u64 gs_base;
    int* clear_child_tid;
} process_t;

struct interrupt_frame {
    u64 rax, rbx, rcx, rdx, rsi, rdi, rbp;
    u64 r8, r9, r10, r11, r12, r13, r14, r15;
    u64 error_code, vector, rip, cs, rflags, rsp, ss;
};

void sched_set_fg_pgid(u32 pgid);
u32 sched_get_fg_pgid(void);
int sched_signal_fg(int sig);
int sched_init(void);
int sched_create_kthread(const char* name, void (*entry)(void*), void* arg);
int sched_create_process(const char* name, u8* elf_data, u32 elf_size);
int spawn_userspace_init(void);
int sched_start(void);
void sched_yield(void);
void sched_sleep(u32 ms);
void sched_exit(int code);
int sched_waitpid(u32 pid, int* status);
int sched_kill(int pid);
u32 sched_get_pid(void);
u32 sched_get_ppid(void);
process_t* sched_current(void);
int sched_get_processes(process_t** buf, int max);
void sched_tick(void);
u32 get_ticks(void);
u64 get_microseconds(void);
u32 get_seconds(void);
int sched_clone(u64 user_rip, u64 user_rsp);
extern volatile int sched_need_resched;
u64 sched_do_switch(struct interrupt_frame* frame);
void sched_block_on(void* channel);
void sched_wakeup(void* channel);
int sched_fork(void* frame);
void sched_wake_irq(int irq);
int sched_clone(u64 user_rip, u64 user_rsp);
int sched_create_thread(u64 flags, u64 child_stack, u64 parent_tidptr, u64 child_tidptr, u64 tls, u64 parent_rip);
extern volatile int sched_need_resched;
u64 sched_do_switch(struct interrupt_frame* frame);
void sched_block_on(void* channel);
void sched_wakeup(void* channel);
void sched_wake_one(void* channel);
int sched_fork(void* frame);
int sched_signal_current(int sig);
void sched_set_terminal_pgid(u32 pgid);
u32 sched_get_terminal_pgid(void);
void sched_set_process_pgid(int pid, u32 pgid);
#endif
