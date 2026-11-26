sc.false

// Drop-in pure-Wand replacement for kernel/core/zram_shim.c.
// Exports the same zram_lock / zram_unlock symbols expected by zram.w.
// Requires no GCC builtins and no libc: only wand2c atomics + `pause` asm.

sect.shared
atomic u32 zram_lock_word = 0;
EOS

fn zram_spin_hint() -> u64 {
    ::nasm::{
        pause
    }
    return(0);
}

export fn zram_lock() -> u64 {
    while (atomic_swap(shared:zram_lock_word*adr, 1) != 0) {
        while (atomic_load(shared:zram_lock_word*adr) != 0) {
            zram_spin_hint();
        }
    }
    return(0);
}

export fn zram_unlock() -> u64 {
    atomic_store(shared:zram_lock_word*adr, 0);
    return(0);
}
