#ifndef SCHED_POLICY_H
#define SCHED_POLICY_H

#include "../../include/types.h"

/* Implemented in sched_policy.w (Wand, -fo object, SysV AMD64 ABI).
 * All buffers are owned and locked by the C scheduler. */
u64 sched_policy_key(u64 vruntime, u64 prio, u64 wait_ticks);
u64 sched_policy_sort(u64* keys, u32* slots, u32 n,
                      u64* tmp_keys, u32* tmp_slots);
u32 sched_policy_pick(u64* keys, u32* slots, u32 n);

#endif
