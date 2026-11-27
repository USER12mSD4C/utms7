sc.false

// Wand scheduler policy.  Pure, stateless, integer-only: the C scheduler owns
// process_t (it has pointers, byte arrays and unions, which Wand cannot touch),
// the process table, all locking, and every context-switch Detail.  This module
// owns the decisions: which runnable process goes next, in what order, and how
// waiting is repaid.

const SCHED_PRIO_SHIFT = 56;
const SCHED_PRIO_MAX = 63;
const SCHED_AGE_SHIFT = 8;
const SCHED_INSERT_MAX = 12;

// Lower key runs first.
//
//   [63:56] static priority (0 = most important)
//   [55: 0] effective virtual runtime, reduced by age
//
// The high byte makes priority dominant; the low 56 bits give virtual-runtime
// fairness inside a priority level.  Aging subtracts a waiting-time bonus so a
// runnable process cannot be starved by a stream of short sleepers.
fn sched_policy_key(u64 vruntime, u64 prio, u64 wait_ticks) -> u64 {
    u64 p = prio;
    if (p > SCHED_PRIO_MAX) {
        p = SCHED_PRIO_MAX;
    }

    u64 age = wait_ticks << SCHED_AGE_SHIFT;
    u64 eff = 0;
    if (vruntime > age) {
        eff = vruntime - age;
    }

    return((p << SCHED_PRIO_SHIFT) | (eff & 0x00FFFFFFFFFFFFFF));
}

// Insertion sort for tiny run queues.  Radix has a fixed 256-bucket setup cost,
// so below SCHED_INSERT_MAX items this is measurably cheaper than 8 passes.
fn sched_policy_small_sort(u64* keys, u32* slots, u32 n) -> u64 {
    for (u32 i = 1; i < n; i++) {
        u64 k = keys[i];
        u32 s = slots[i];
        u32 j = i;
        while (j > 0 && keys[j - 1] > k) {
            keys[j] = keys[j - 1];
            slots[j] = slots[j - 1];
            j = j - 1;
        }
        keys[j] = k;
        slots[j] = s;
    }
    return(n);
}

// Stable LSD radix sort over the full 64-bit key.
//
// Additions over a plain radix/bubble sort:
//   * stable bucket scatter keeps equal-key processes in FIFO order;
//   * passes where every byte is equal are skipped (no reordering possible);
//   * a small-N insertion path avoids the bucket setup cost;
//   * only the final parity copy-back is needed, not a copy per pass.
//
// Complexity is O(8 * (n + 256)) worst case, O(n + 256) for the common case
// where high bytes are equal, versus O(n^2) for bubble/insertion sort.
fn sched_policy_radix_sort(u64* keys, u32* slots, u32 n,
                           u64* tmp_keys, u32* tmp_slots) -> u64 {
    if (n < 2) {
        return(n);
    }

    u32 counts[256];
    u64* src_keys = keys;
    u32* src_slots = slots;
    u64* dst_keys = tmp_keys;
    u32* dst_slots = tmp_slots;

    for (u32 pass = 0; pass < 8; pass++) {
        u32 shift = pass * 8;
        u32 first = (u32)((src_keys[0] >> shift) & 0xff);
        int uniform = 1;

        for (u32 b = 0; b < 256; b++) {
            counts[b] = 0;
        }
        for (u32 i = 0; i < n; i++) {
            u32 byte = (u32)((src_keys[i] >> shift) & 0xff);
            counts[byte] = counts[byte] + 1;
            if (byte != first) {
                uniform = 0;
            }
        }

        if (uniform == 0) {
            u32 sum = 0;
            for (u32 b = 0; b < 256; b++) {
                u32 c = counts[b];
                counts[b] = sum;
                sum = sum + c;
            }
            for (u32 i = 0; i < n; i++) {
                u32 byte = (u32)((src_keys[i] >> shift) & 0xff);
                u32 dst = counts[byte];
                dst_keys[dst] = src_keys[i];
                dst_slots[dst] = src_slots[i];
                counts[byte] = dst + 1;
            }

            u64* kswap = src_keys;
            u32* sswap = src_slots;
            src_keys = dst_keys;
            src_slots = dst_slots;
            dst_keys = kswap;
            dst_slots = sswap;
        }
    }

    if (src_keys != keys) {
        for (u32 i = 0; i < n; i++) {
            keys[i] = src_keys[i];
            slots[i] = src_slots[i];
        }
    }
    return(n);
}

// Public entry: sort keys ascending, carrying slot numbers along.
fn sched_policy_sort(u64* keys, u32* slots, u32 n,
                     u64* tmp_keys, u32* tmp_slots) -> u64 {
    if (n < 2) {
        return(n);
    }
    if (n <= SCHED_INSERT_MAX) {
        return(sched_policy_small_sort(keys, slots, n));
    }
    return(sched_policy_radix_sort(keys, slots, n, tmp_keys, tmp_slots));
}

// Cheapest possible decision when the caller only needs the winner.
// Returns the slot index, or 0xFFFFFFFF when n == 0.
fn sched_policy_pick(u64* keys, u32* slots, u32 n) -> u32 {
    u64 best = 0xFFFFFFFFFFFFFFFF;
    u32 slot = 0xFFFFFFFF;
    for (u32 i = 0; i < n; i++) {
        if (keys[i] < best) {
            best = keys[i];
            slot = slots[i];
        }
    }
    return(slot);
}
