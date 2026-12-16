sc.false

// Full scheduler state machine in Wand.
//
// The C side owns the u64 state block, process_t (the public ABI used by
// syscall.c / unix.c / procfs.c), the FPU, paging, IRQ registration and the
// context-switch assembly.  Every scheduling decision and every queue lives
// here.  No Wand globals: all state is in the block passed by C.

const WS_SLOTS = 64;
const WS_STRIDE = 32;
const WS_QBASE = 2048;
const WS_SBASE = 2112;
const WS_HDR = 2176;

const WS_STATE = 0;
const WS_PID = 1;
const WS_PPID = 2;
const WS_KSTACK = 3;
const WS_KSTACK_TOP = 4;
const WS_CR3 = 5;
const WS_TICKS_LEFT = 6;
const WS_SLEEP_UNTIL = 7;
const WS_VRUNTIME = 8;
const WS_WAIT_TICKS = 9;
const WS_PRIO = 10;
const WS_EXIT_CODE = 11;
const WS_WAITING_FOR = 12;
const WS_HEAP_START = 13;
const WS_HEAP_END = 14;
const WS_USER_RIP = 15;
const WS_USER_RSP = 16;
const WS_IRQ_MASK = 17;
const WS_IRQ_PENDING = 18;
const WS_PGID = 19;
const WS_TERMINAL_PGID = 20;
const WS_CLEAR_TID = 21;
const WS_FS_BASE = 22;
const WS_GS_BASE = 23;
const WS_PENDING_SIGNAL = 24;
const WS_NEXT = 25;
const WS_UID = 26;
const WS_EUID = 27;
const WS_GID = 28;
const WS_EGID = 29;

const WS_H_NEXT_PID = 0;
const WS_H_PROC_COUNT = 1;
const WS_H_CURRENT = 2;
const WS_H_TERMINAL_PGID = 3;
const WS_H_FG_PGID = 4;
const WS_H_TICKS = 5;
const WS_H_NEED_RESCHED = 6;
const WS_H_READY_COUNT = 7;
const WS_H_SLEEP_COUNT = 8;

const WS_NONE = 0xFFFFFFFF;
const WS_PROC_UNUSED = 0;
const WS_PROC_READY = 1;
const WS_PROC_RUNNING = 2;
const WS_PROC_SLEEPING = 3;
const WS_PROC_BLOCKED = 4;
const WS_PROC_ZOMBIE = 5;
const WS_SLICE = 10;

extern fn sched_policy_key(u64 vruntime, u64 prio, u64 wait_ticks) -> u64;
extern fn sched_policy_sort(u64* keys, u32* slots, u32 n,
                            u64* tmp_keys, u32* tmp_slots) -> u64;

fn ws_idx(u32 slot, u32 field) -> u64 {
    return((u64)slot * WS_STRIDE + field);
}

fn ws_get(u64* S, u32 slot, u32 field) -> u64 {
    return(S[ws_idx(slot, field)]);
}

fn ws_put(u64* S, u32 slot, u32 field, u64 value) -> u64 {
    S[ws_idx(slot, field)] = value;
    return(value);
}

fn ws_hdr_get(u64* S, u32 field) -> u64 {
    return(S[WS_HDR + field]);
}

fn ws_hdr_put(u64* S, u32 field, u64 value) -> u64 {
    S[WS_HDR + field] = value;
    return(value);
}

fn ws_init(u64* S, u32 slots) -> u64 {
    if (slots > WS_SLOTS) { slots = WS_SLOTS; }
    for (u64 i = 0; i < WS_HDR + 16; i++) {
        S[i] = 0;
    }
    ws_hdr_put(S, WS_H_NEXT_PID, 1);
    ws_hdr_put(S, WS_H_CURRENT, 0);
    ws_hdr_put(S, WS_H_TERMINAL_PGID, 1);
    ws_hdr_put(S, WS_H_FG_PGID, 1);
    return(slots);
}

fn ws_slot_alloc(u64* S) -> u32 {
    for (u32 i = 1; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) == WS_PROC_UNUSED) {
            ws_put(S, i, WS_STATE, WS_PROC_READY);
            ws_put(S, i, WS_PID, 0);
            ws_put(S, i, WS_CR3, 0);
            return(i);
        }
    }
    return(WS_NONE);
}

fn ws_pid_alloc(u64* S) -> u64 {
    u64 pid = ws_hdr_get(S, WS_H_NEXT_PID);
    if (pid == 0) { pid = 1; }
    u64 next = pid + 1;
    if (next >= 10000) { next = 1; }
    ws_hdr_put(S, WS_H_NEXT_PID, next);
    return(pid);
}

fn ws_enqueue_ready(u64* S, u32 slot) -> u32 {
    if (slot >= WS_SLOTS) { return((u32)ws_hdr_get(S, WS_H_READY_COUNT)); }
    if (ws_get(S, slot, WS_STATE) != WS_PROC_READY) {
        return((u32)ws_hdr_get(S, WS_H_READY_COUNT));
    }
    u32 n = (u32)ws_hdr_get(S, WS_H_READY_COUNT);
    if (n >= WS_SLOTS) { return(n); }
    S[WS_QBASE + n] = slot;
    n = n + 1;
    ws_hdr_put(S, WS_H_READY_COUNT, n);
    return(n);
}

fn ws_dequeue_ready(u64* S) -> u32 {
    u32 n = (u32)ws_hdr_get(S, WS_H_READY_COUNT);
    if (n == 0) { return(WS_NONE); }
    u32 slot = (u32)S[WS_QBASE];
    for (u32 i = 1; i < n; i++) {
        S[WS_QBASE + i - 1] = S[WS_QBASE + i];
    }
    n = n - 1;
    ws_hdr_put(S, WS_H_READY_COUNT, n);
    return(slot);
}

fn ws_rebuild_ready(u64* S, u64* keys, u32* slots,
                    u64* tmp_keys, u32* tmp_slots) -> u32 {
    u32 n = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) != WS_PROC_READY) { continue; }
        keys[n] = sched_policy_key(ws_get(S, i, WS_VRUNTIME),
                                   ws_get(S, i, WS_PRIO),
                                   ws_get(S, i, WS_WAIT_TICKS));
        slots[n] = i;
        n = n + 1;
    }
    sched_policy_sort(keys, slots, n, tmp_keys, tmp_slots);
    for (u32 i = 0; i < n; i++) {
        S[WS_QBASE + i] = slots[i];
    }
    ws_hdr_put(S, WS_H_READY_COUNT, n);
    return(n);
}

fn ws_sleep_insert(u64* S, u32 slot) -> u32 {
    u32 n = (u32)ws_hdr_get(S, WS_H_SLEEP_COUNT);
    if (n >= WS_SLOTS) { return(n); }
    u64 until = ws_get(S, slot, WS_SLEEP_UNTIL);
    u32 at = n;
    for (u32 i = 0; i < n; i++) {
        u32 s = (u32)S[WS_SBASE + i];
        if (ws_get(S, s, WS_SLEEP_UNTIL) > until) { at = i; break; }
    }
    for (u32 i = n; i > at; i--) {
        S[WS_SBASE + i] = S[WS_SBASE + i - 1];
    }
    S[WS_SBASE + at] = slot;
    n = n + 1;
    ws_hdr_put(S, WS_H_SLEEP_COUNT, n);
    return(n);
}

fn ws_wake_due(u64* S, u32 now) -> u32 {
    // Rebuild the sleep list from the authoritative slot state.  A
    // sleeper whose list entry was lost (or duplicated) is recovered
    // here instead of waiting forever.
    u32 kept = 0;
    u32 woke = 0;
    for (u32 slot = 0; slot < WS_SLOTS; slot++) {
        if (ws_get(S, slot, WS_STATE) != WS_PROC_SLEEPING) {
            continue;
        }
        if (ws_get(S, slot, WS_SLEEP_UNTIL) <= now) {
            ws_put(S, slot, WS_STATE, WS_PROC_READY);
            ws_put(S, slot, WS_SLEEP_UNTIL, 0);
            ws_enqueue_ready(S, slot);
            woke = woke + 1;
        } else {
            S[WS_SBASE + kept] = slot;
            kept = kept + 1;
        }
    }
    ws_hdr_put(S, WS_H_SLEEP_COUNT, kept);
    if (woke > 0) { ws_hdr_put(S, WS_H_NEED_RESCHED, 1); }
    return(woke);
}

fn ws_wake_channel(u64* S, u64 channel, u32 one) -> u32 {
    u32 woke = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) != WS_PROC_BLOCKED) { continue; }
        if (ws_get(S, i, WS_WAITING_FOR) != channel) { continue; }
        ws_put(S, i, WS_STATE, WS_PROC_READY);
        ws_put(S, i, WS_WAITING_FOR, 0);
        ws_enqueue_ready(S, i);
        woke = woke + 1;
        if (one != 0 && woke >= one) { break; }
    }
    if (woke > 0) { ws_hdr_put(S, WS_H_NEED_RESCHED, 1); }
    return(woke);
}

fn ws_wake_irq(u64* S, u32 irqnum) -> u32 {
    if (irqnum > 31) { return(0); }
    u64 bit = 1 << irqnum;
    u32 woke = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        u64 mask = ws_get(S, i, WS_IRQ_MASK);
        if ((mask & bit) == 0) { continue; }
        ws_put(S, i, WS_IRQ_PENDING, ws_get(S, i, WS_IRQ_PENDING) | bit);
        if (ws_get(S, i, WS_STATE) == WS_PROC_BLOCKED) {
            ws_put(S, i, WS_STATE, WS_PROC_READY);
            ws_put(S, i, WS_WAITING_FOR, 0);
            ws_enqueue_ready(S, i);
            woke = woke + 1;
        }
    }
    if (woke > 0) { ws_hdr_put(S, WS_H_NEED_RESCHED, 1); }
    return(woke);
}

fn ws_tick(u64* S, u32 slice) -> u32 {
    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    if (ws_get(S, cur, WS_STATE) == WS_PROC_RUNNING) {
        ws_put(S, cur, WS_VRUNTIME, ws_get(S, cur, WS_VRUNTIME) + 1);
    }
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) == WS_PROC_READY) {
            u64 age = ws_get(S, i, WS_WAIT_TICKS);
            if (age < 0xFFFFFFFF) { ws_put(S, i, WS_WAIT_TICKS, age + 1); }
        }
    }

    u32 left = (u32)ws_get(S, cur, WS_TICKS_LEFT);
    if (left > 0) { left = left - 1; }
    ws_put(S, cur, WS_TICKS_LEFT, left);
    if (left == 0 && ws_get(S, cur, WS_STATE) == WS_PROC_RUNNING) {
        ws_put(S, cur, WS_TICKS_LEFT, slice);
        ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
        return(1);
    }

    u32 now = (u32)ws_hdr_get(S, WS_H_TICKS);
    // Scan the authoritative slot state, not the sleep list: a process
    // must never be lost because its list entry went missing.
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) != WS_PROC_SLEEPING) { continue; }
        if (ws_get(S, i, WS_SLEEP_UNTIL) <= now) {
            ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
            return(1);
        }
    }
    return((u32)ws_hdr_get(S, WS_H_NEED_RESCHED));
}

// Called by the switch path.  Wakes due sleepers, requeues the outgoing
// process, reorders the ready queue with the radix policy, and returns the
// next slot (WS_NONE means "use idle").
fn ws_prepare_switch(u64* S, u32 now, u64* keys, u32* slots,
                     u64* tmp_keys, u32* tmp_slots) -> u32 {
    ws_hdr_put(S, WS_H_TICKS, now);
    ws_wake_due(S, now);

    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    if (ws_get(S, cur, WS_STATE) == WS_PROC_RUNNING && ws_get(S, cur, WS_PID) != 0) {
        ws_put(S, cur, WS_STATE, WS_PROC_READY);
        ws_enqueue_ready(S, cur);
    }

    ws_rebuild_ready(S, keys, slots, tmp_keys, tmp_slots);
    u32 next = ws_dequeue_ready(S);
    if (next == WS_NONE) { next = 0; }
    return(next);
}

fn ws_find_pid(u64* S, u32 pid, u32 zombie_only) -> u32 {
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_PID) != pid) { continue; }
        u32 st = (u32)ws_get(S, i, WS_STATE);
        if (st == WS_PROC_UNUSED) { continue; }
        if (zombie_only != 0 && st != WS_PROC_ZOMBIE) { continue; }
        return(i);
    }
    return(WS_NONE);
}

// waitpid selector matching (shared by the two finders below):
// pid > 0: that child; pid == 0: children in caller's pgid;
// pid < -1: children in pgid -pid; pid == -1: any child of caller.
fn ws_wait_sel_pgid(u64* S, i64 pid) -> u32 {
    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    if (pid < -1) { return((u32)(0 - pid)); }
    return((u32)ws_get(S, cur, WS_PGID));
}

// Find a zombie child of the current process matching a waitpid selector.
// Only the caller's own children (PPID == caller's pid) are eligible,
// as on Linux; the old exact-pid global search made waitpid(-1) --
// the any-child wait every init/supervisor uses -- never reap.
fn ws_find_child_zombie(u64* S, i64 pid) -> u32 {
    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    u32 my_pid = (u32)ws_get(S, cur, WS_PID);
    u32 want_pgid = ws_wait_sel_pgid(S, pid);
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if ((u32)ws_get(S, i, WS_STATE) != WS_PROC_ZOMBIE) { continue; }
        if ((u32)ws_get(S, i, WS_PPID) != my_pid) { continue; }
        if (pid > 0 && (u32)ws_get(S, i, WS_PID) != (u32)pid) { continue; }
        if (pid <= 0 && pid != -1 && (u32)ws_get(S, i, WS_PGID) != want_pgid) { continue; }
        return(i);
    }
    return(WS_NONE);
}

// Does any process matching the selector exist as a child of the caller
// (alive or zombie)?  Lets the C shim distinguish ECHILD (no such child,
// return -1 immediately) from WNOHANG-no-exit-yet/blocking-wait (0/wait).
fn ws_has_child(u64* S, i64 pid) -> u32 {
    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    u32 my_pid = (u32)ws_get(S, cur, WS_PID);
    u32 want_pgid = ws_wait_sel_pgid(S, pid);
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if ((u32)ws_get(S, i, WS_STATE) == WS_PROC_UNUSED) { continue; }
        if ((u32)ws_get(S, i, WS_PPID) != my_pid) { continue; }
        if (pid > 0 && (u32)ws_get(S, i, WS_PID) != (u32)pid) { continue; }
        if (pid <= 0 && pid != -1 && (u32)ws_get(S, i, WS_PGID) != want_pgid) { continue; }
        return(1);
    }
    return(0);
}

fn ws_exit(u64* S, u32 slot, u32 code) -> u64 {
    ws_put(S, slot, WS_STATE, WS_PROC_ZOMBIE);
    ws_put(S, slot, WS_EXIT_CODE, code);
    if (slot == (u32)ws_hdr_get(S, WS_H_CURRENT)) {
        ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
    }
    u64 count = ws_hdr_get(S, WS_H_PROC_COUNT);
    if (count > 0) { count = count - 1; }
    ws_hdr_put(S, WS_H_PROC_COUNT, count);
    return(count);
}

fn ws_reap(u64* S, u32 slot, u64* kstack*o, u64* cr3*o) -> u64 {
    kstack = ws_get(S, slot, WS_KSTACK);
    cr3 = ws_get(S, slot, WS_CR3);
    ws_put(S, slot, WS_KSTACK, 0);
    ws_put(S, slot, WS_KSTACK_TOP, 0);
    ws_put(S, slot, WS_CR3, 0);
    ws_put(S, slot, WS_STATE, WS_PROC_UNUSED);
    return(0);
}

fn ws_kill(u64* S, u32 pid) -> u32 {
    u32 slot = ws_find_pid(S, pid, 0);
    if (slot == WS_NONE) { return(1); }
    ws_put(S, slot, WS_STATE, WS_PROC_ZOMBIE);
    ws_put(S, slot, WS_EXIT_CODE, 0xFFFFFFFF);
    if (slot == (u32)ws_hdr_get(S, WS_H_CURRENT)) {
        ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
    }
    return(0);
}

// kill(2) target resolution + signal posting: pid>0 single, pid==0
// caller's group, pid<-1 process group, pid==-1 all but self/init.
// sig==0 is an existence probe (no posting). Posting sets the single
// pending slot and wakes blocked targets; mask/handler semantics are
// enforced at delivery time in the syscall return path. Returns the
// number of targets signalled (0 = none found).
fn ws_kill_target(u64* S, i64 pid, u64 sig) -> u64 {
    u32 cur = (u32)ws_hdr_get(S, WS_H_CURRENT);
    u64 sent = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        u32 st = (u32)ws_get(S, i, WS_STATE);
        if (st == WS_PROC_UNUSED || st == WS_PROC_ZOMBIE) { continue; }
        u32 tpid = (u32)ws_get(S, i, WS_PID);
        i64 want = pid;
        if (want == 0) { want = -((i64)ws_get(S, cur, WS_PGID)); }
        int hit = 0;
        if (want > 0) { if (tpid == (u32)want) { hit = 1; } }
        else if (want == -1) { if (i != cur && tpid > 1) { hit = 1; } }
        else { if ((u32)ws_get(S, i, WS_PGID) == (u32)(0 - want)) { hit = 1; } }
        if (hit == 0) { continue; }
        // permission: non-root callers may only signal processes whose
        // euid matches theirs or whose egid matches caller's egid.
        u32 ceuid = (u32)ws_get(S, cur, WS_EUID);
        if (ceuid != 0 && i != cur) {
            u32 teuid = (u32)ws_get(S, i, WS_EUID);
            u32 tegid = (u32)ws_get(S, i, WS_EGID);
            u32 cegid = (u32)ws_get(S, cur, WS_EGID);
            if (teuid != ceuid && tegid != cegid) { continue; }
        }
        sent = sent + 1;
        if (sig != 0) {
            ws_put(S, i, WS_PENDING_SIGNAL, sig);
            if (st == WS_PROC_BLOCKED || st == WS_PROC_SLEEPING) {
                ws_put(S, i, WS_STATE, WS_PROC_READY);
                ws_put(S, i, WS_WAITING_FOR, 0);
                ws_put(S, i, WS_SLEEP_UNTIL, 0);
                ws_enqueue_ready(S, i);
                ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
            }
        }
    }
    return(sent);
}

// OOM policy: pick the process with the largest mapped address space.
// pid 0 (idle), pid 1 (init) and the caller are never candidates.
fn ws_oom_pick(u64* S, u64* scores, u32 cur) -> u32 {
    u32 best = WS_NONE;
    u64 best_score = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (i == cur) { continue; }
        u64 st = ws_get(S, i, WS_STATE);
        if (st == WS_PROC_UNUSED) { continue; }
        if ((u32)ws_get(S, i, WS_PID) <= 1) { continue; }
        u64 sc = scores[i];
        if (sc > best_score) { best_score = sc; best = i; }
    }
    return(best);
}

// Reclaim a victim's memory now: drop its kernel stack and address space
// but keep the slot as a zombie so the parent's waitpid still completes.
fn ws_oom_reap(u64* S, u32 slot, u64* kstack*o, u64* cr3*o) -> u64 {
    u64 st = ws_get(S, slot, WS_STATE);
    kstack = ws_get(S, slot, WS_KSTACK);
    cr3 = ws_get(S, slot, WS_CR3);
    ws_put(S, slot, WS_KSTACK, 0);
    ws_put(S, slot, WS_KSTACK_TOP, 0);
    ws_put(S, slot, WS_CR3, 0);
    if (st != WS_PROC_ZOMBIE) {
        ws_put(S, slot, WS_STATE, WS_PROC_ZOMBIE);
        ws_put(S, slot, WS_EXIT_CODE, 137);
    }
    return(0);
}

fn ws_set_priority(u64* S, u32 pid, u32 prio) -> u32 {
    if (prio > 63) { prio = 63; }
    u32 slot = ws_find_pid(S, pid, 0);
    if (slot == WS_NONE) { return(1); }
    ws_put(S, slot, WS_PRIO, prio);
    if (slot == (u32)ws_hdr_get(S, WS_H_CURRENT)) {
        ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
    }
    return(0);
}

fn ws_signal_fg(u64* S, u32 pgid, u32 sig) -> u32 {
    u32 sent = 0;
    for (u32 i = 0; i < WS_SLOTS; i++) {
        if (ws_get(S, i, WS_STATE) == WS_PROC_UNUSED) { continue; }
        if ((u32)ws_get(S, i, WS_TERMINAL_PGID) != pgid) { continue; }
        ws_put(S, i, WS_PENDING_SIGNAL, sig);
        if (ws_get(S, i, WS_STATE) == WS_PROC_BLOCKED || ws_get(S, i, WS_STATE) == WS_PROC_SLEEPING) {
            ws_put(S, i, WS_STATE, WS_PROC_READY);
            ws_put(S, i, WS_WAITING_FOR, 0);
            ws_put(S, i, WS_SLEEP_UNTIL, 0);
            ws_enqueue_ready(S, i);
            ws_hdr_put(S, WS_H_NEED_RESCHED, 1);
        }
        sent = sent + 1;
    }
    return(sent);
}

fn ws_get_processes(u64* S, u32* slots, u32 max) -> u32 {
    u32 n = 0;
    for (u32 i = 0; i < WS_SLOTS && n < max; i++) {
        u32 st = (u32)ws_get(S, i, WS_STATE);
        if (st == WS_PROC_UNUSED || st == WS_PROC_ZOMBIE) { continue; }
        slots[n] = i;
        n = n + 1;
    }
    return(n);
}
