#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "sched_core.h"

static u64 S[WS_WORDS_C] __attribute__((aligned(16)));
static u64 keys[WS_SLOTS_C];
static u64 tmp_keys[WS_SLOTS_C];
static u32 slots[WS_SLOTS_C];
static u32 tmp_slots[WS_SLOTS_C];

static int failures;

#define CHECK(cond, ...) do {                                            \
    if (!(cond)) {                                                       \
        printf("FAIL line %d: ", __LINE__);                              \
        printf(__VA_ARGS__);                                             \
        printf("\n");                                                    \
        failures++;                                                      \
    }                                                                    \
} while (0)

static u64 fget(u32 slot, u32 field) {
    return S[slot * WS_STRIDE_C + field];
}

static void fput(u32 slot, u32 field, u64 value) {
    S[slot * WS_STRIDE_C + field] = value;
}

static u64 hget(u32 field) {
    return S[WS_HDR_C + field];
}

static void hput(u32 field, u64 value) {
    S[WS_HDR_C + field] = value;
}

static void fresh(void) {
    memset(S, 0, sizeof(S));
    ws_init(S, WS_SLOTS_C);
}

static u32 add_proc(u32 pid, u32 prio, u64 vruntime, u32 state) {
    u32 slot = ws_slot_alloc(S);
    CHECK(slot != WS_NONE_C, "slot alloc failed for pid %u", pid);
    fput(slot, WS_PID_C, pid);
    fput(slot, WS_PRIO_C, prio);
    fput(slot, WS_VRUNTIME_C, vruntime);
    fput(slot, WS_TICKS_LEFT_C, 10);
    fput(slot, WS_WAIT_TICKS_C, 0);
    fput(slot, WS_STATE_C, state);
    ws_enqueue_ready(S, slot);
    return slot;
}

static void test_order_and_tick(void) {
    fresh();

    CHECK(hget(WS_H_NEXT_PID_C) == 1, "next pid=%llu", (unsigned long long)hget(WS_H_NEXT_PID_C));
    CHECK(ws_pid_alloc(S) == 1, "first ws_pid_alloc");
    CHECK(ws_pid_alloc(S) == 2, "second ws_pid_alloc");

    u32 a = add_proc(10, 20, 100, WS_PROC_READY_C);
    u32 b = add_proc(11, 10, 50, WS_PROC_READY_C);
    u32 c = add_proc(12, 30, 200, WS_PROC_READY_C);
    CHECK(a == 1 && b == 2 && c == 3, "slots %u %u %u", a, b, c);

    hput(WS_H_CURRENT_C, a);
    fput(a, WS_STATE_C, WS_PROC_RUNNING_C);

    u32 next = ws_prepare_switch(S, 100, keys, slots, tmp_keys, tmp_slots);
    CHECK(next == b, "priority pick slot=%u want=%u", next, b);
    CHECK(fget(a, WS_STATE_C) == WS_PROC_READY_C, "outgoing not requeued");
    CHECK(hget(WS_H_READY_COUNT_C) == 2, "ready count=%llu", (unsigned long long)hget(WS_H_READY_COUNT_C));

    hput(WS_H_CURRENT_C, b);
    fput(b, WS_STATE_C, WS_PROC_RUNNING_C);
    u64 before = fget(b, WS_VRUNTIME_C);
    for (u32 i = 0; i < 9; i++) {
        CHECK(ws_tick(S, 10) == 0, "need resched too early at tick %u", i);
    }
    CHECK(ws_tick(S, 10) == 1, "slice did not expire");
    CHECK(fget(b, WS_VRUNTIME_C) == before + 10, "vruntime=%llu", (unsigned long long)fget(b, WS_VRUNTIME_C));
    CHECK(fget(b, WS_TICKS_LEFT_C) == 10, "slice not reloaded");
    CHECK(fget(a, WS_WAIT_TICKS_C) >= 9, "ready process did not age");
}

static void test_sleep_and_kill(void) {
    fresh();

    u32 a = add_proc(10, 20, 100, WS_PROC_SLEEPING_C);
    u32 b = add_proc(11, 20, 100, WS_PROC_SLEEPING_C);
    fput(a, WS_SLEEP_UNTIL_C, 20);
    fput(b, WS_SLEEP_UNTIL_C, 5);
    ws_sleep_insert(S, a);
    ws_sleep_insert(S, b);

    CHECK(ws_wake_due(S, 10) == 1, "one sleeper should wake");
    CHECK(fget(b, WS_STATE_C) == WS_PROC_READY_C, "b not ready");
    CHECK(fget(a, WS_STATE_C) == WS_PROC_SLEEPING_C, "a woke too early");
    CHECK(hget(WS_H_SLEEP_COUNT_C) == 1, "sleep count=%llu", (unsigned long long)hget(WS_H_SLEEP_COUNT_C));

    CHECK(ws_kill(S, 10) == 0, "kill failed");
    CHECK(fget(a, WS_STATE_C) == WS_PROC_ZOMBIE_C, "a not zombie");
    CHECK(ws_wake_due(S, 1000) == 0, "killed sleeper was resurrected");
    CHECK(fget(a, WS_STATE_C) == WS_PROC_ZOMBIE_C, "killed sleeper changed state");
    CHECK(hget(WS_H_SLEEP_COUNT_C) == 0, "stale sleep entry remained");
}

static void test_channel_and_irq(void) {
    fresh();

    u32 a = add_proc(10, 20, 100, WS_PROC_BLOCKED_C);
    u32 b = add_proc(11, 20, 100, WS_PROC_BLOCKED_C);
    fput(a, WS_WAITING_FOR_C, 0x1234);
    fput(b, WS_WAITING_FOR_C, 0x1234);

    CHECK(ws_wake_channel(S, 0x1234, 1) == 1, "wake one count");
    CHECK(fget(a, WS_STATE_C) == WS_PROC_READY_C, "a not woken");
    CHECK(fget(b, WS_STATE_C) == WS_PROC_BLOCKED_C, "b woken by wake_one");
    CHECK(ws_wake_channel(S, 0x1234, 0) == 1, "wake all count");
    CHECK(fget(b, WS_STATE_C) == WS_PROC_READY_C, "b not woken");
    CHECK(ws_wake_channel(S, 0x1234, 0) == 0, "duplicate wake");

    fput(b, WS_STATE_C, WS_PROC_BLOCKED_C);
    fput(b, WS_IRQ_MASK_C, 1ULL << 3);
    CHECK(ws_wake_irq(S, 3) == 1, "irq wake count");
    CHECK((fget(b, WS_IRQ_PENDING_C) & (1ULL << 3)) != 0, "irq not pending");
    CHECK(fget(b, WS_STATE_C) == WS_PROC_READY_C, "irq did not ready process");
}

static void test_priority_waitpid_reap(void) {
    fresh();

    u32 a = add_proc(10, 20, 100, WS_PROC_READY_C);
    CHECK(ws_set_priority(S, 10, 99) == 0, "set priority failed");
    CHECK(fget(a, WS_PRIO_C) == 63, "priority not clamped");
    CHECK(ws_set_priority(S, 999, 5) == 1, "set unknown priority");

    fput(a, WS_EXIT_CODE_C, 42);
    CHECK(ws_exit(S, a, 7) == 0, "exit count");
    CHECK(fget(a, WS_STATE_C) == WS_PROC_ZOMBIE_C, "not zombie");
    CHECK(fget(a, WS_EXIT_CODE_C) == 7, "exit code");
    CHECK(ws_find_pid(S, 10, 1) == a, "zombie lookup");
    CHECK(ws_find_pid(S, 10, 0) == a, "normal lookup");
    CHECK(ws_find_pid(S, 11, 0) == WS_NONE_C, "unknown lookup");

    fput(a, WS_KSTACK_C, 0xAAAA);
    fput(a, WS_KSTACK_TOP_C, 0xBBBB);
    fput(a, WS_CR3_C, 0xCCCC);
    u64 kstack = 0;
    u64 cr3 = 0;
    ws_reap(S, a, &kstack, &cr3);
    CHECK(kstack == 0xAAAA && cr3 == 0xCCCC, "reap outputs %llx %llx",
          (unsigned long long)kstack, (unsigned long long)cr3);
    CHECK(fget(a, WS_STATE_C) == WS_PROC_UNUSED_C, "not unused after reap");
    CHECK(fget(a, WS_KSTACK_C) == 0 && fget(a, WS_CR3_C) == 0, "resources not cleared");
    CHECK(ws_find_pid(S, 10, 0) == WS_NONE_C, "reaped pid still found");
}

int main(void) {
    test_order_and_tick();
    test_sleep_and_kill();
    test_channel_and_irq();
    test_priority_waitpid_reap();

    if (failures == 0) {
        printf("PASSED (0 failures)\n");
        return 0;
    }
    printf("FAILED (%d failures)\n", failures);
    return 1;
}
