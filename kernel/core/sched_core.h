#ifndef SCHED_CORE_H
#define SCHED_CORE_H

#include "../../include/types.h"

/* Layout of the C-owned u64 block interpreted by sched_core.w. */
#define WS_SLOTS_C      64
#define WS_STRIDE_C     32
#define WS_QBASE_C      2048
#define WS_SBASE_C      2112
#define WS_HDR_C        2176
#define WS_WORDS_C      (WS_HDR_C + 16)

#define WS_STATE_C      0
#define WS_PID_C        1
#define WS_PPID_C       2
#define WS_KSTACK_C     3
#define WS_KSTACK_TOP_C 4
#define WS_CR3_C        5
#define WS_TICKS_LEFT_C 6
#define WS_SLEEP_UNTIL_C 7
#define WS_VRUNTIME_C   8
#define WS_WAIT_TICKS_C 9
#define WS_PRIO_C       10
#define WS_EXIT_CODE_C  11
#define WS_WAITING_FOR_C 12
#define WS_HEAP_START_C 13
#define WS_HEAP_END_C   14
#define WS_USER_RIP_C   15
#define WS_USER_RSP_C   16
#define WS_IRQ_MASK_C   17
#define WS_IRQ_PENDING_C 18
#define WS_PGID_C       19
#define WS_TERMINAL_PGID_C 20
#define WS_CLEAR_TID_C  21
#define WS_FS_BASE_C    22
#define WS_GS_BASE_C    23
#define WS_PENDING_SIGNAL_C 24
#define WS_UID_C        26
#define WS_EUID_C       27
#define WS_GID_C        28
#define WS_EGID_C       29

#define WS_H_NEXT_PID_C      0
#define WS_H_PROC_COUNT_C    1
#define WS_H_CURRENT_C       2
#define WS_H_TERMINAL_PGID_C 3
#define WS_H_FG_PGID_C       4
#define WS_H_TICKS_C         5
#define WS_H_NEED_RESCHED_C  6
#define WS_H_READY_COUNT_C   7
#define WS_H_SLEEP_COUNT_C   8

#define WS_NONE_C 0xFFFFFFFFu

#define WS_PROC_UNUSED_C  0u
#define WS_PROC_READY_C   1u
#define WS_PROC_RUNNING_C 2u
#define WS_PROC_SLEEPING_C 3u
#define WS_PROC_BLOCKED_C 4u
#define WS_PROC_ZOMBIE_C  5u

/* Implemented in Wand (-fo objects, SysV AMD64 ABI). */
u64 ws_init(u64* s, u32 slots);
u32 ws_slot_alloc(u64* s);
u64 ws_pid_alloc(u64* s);
u32 ws_enqueue_ready(u64* s, u32 slot);
u32 ws_dequeue_ready(u64* s);
u32 ws_rebuild_ready(u64* s, u64* keys, u32* slots,
                     u64* tmp_keys, u32* tmp_slots);
u32 ws_sleep_insert(u64* s, u32 slot);
u32 ws_wake_due(u64* s, u32 now);
u32 ws_wake_channel(u64* s, u64 channel, u32 one);
u32 ws_wake_irq(u64* s, u32 irqnum);
u32 ws_tick(u64* s, u32 slice);
u32 ws_prepare_switch(u64* s, u32 now, u64* keys, u32* slots,
                      u64* tmp_keys, u32* tmp_slots);
u32 ws_find_pid(u64* s, u32 pid, u32 zombie_only);
u32 ws_find_child_zombie(u64* s, i64 pid);
u32 ws_has_child(u64* s, i64 pid);
u64 ws_exit(u64* s, u32 slot, u32 code);
u64 ws_reap(u64* s, u32 slot, u64* kstack, u64* cr3);
u32 ws_kill(u64* s, u32 pid);
u64 ws_kill_target(u64* s, i64 pid, u64 sig);
u32 ws_oom_pick(u64* s, u64* scores, u32 cur);
u64 ws_oom_reap(u64* s, u32 slot, u64* kstack, u64* cr3);
u32 ws_set_priority(u64* s, u32 pid, u32 prio);
u32 ws_signal_fg(u64* s, u32 pgid, u32 sig);
u32 ws_get_processes(u64* s, u32* slots, u32 max);

#endif
