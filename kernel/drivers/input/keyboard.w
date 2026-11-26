sc.false

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn kbdmap_translate(u64 sc, u64 shift, u64 caps) -> u64;
extern fn kbd_shim_set_leds(u8 mask) -> u64;
extern fn sched_signal_current(i32 sig) -> i32;
extern fn sched_wakeup_irq_kbd() -> u64;
extern fn kbd_state_ptr() -> u64;
extern fn kbd_buf_ptr() -> u64;

fn kbd_st() -> u64 { return(kbd_state_ptr()); }
fn kbd_bf() -> u64 { return(kbd_buf_ptr()); }

fn kbd_queue(u8 c) -> u64 {
    u64 s = kbd_st();
    u32 head = mem_load_u32(s);
    u32 tail = mem_load_u32(s + 4);
    u32 next = (head + 1) % 128;
    if (next == tail) { return(0); }
    mem_store_u8(kbd_bf() + (u64)head, c);
    mem_store_u32(s, next);
    return(1);
}

export fn kbd_handle_scancode(u8 sc) -> u64 {
    u64 s = kbd_st();
    u32 e0 = mem_load_u32(s + 20);
    u32 e1 = mem_load_u32(s + 24);
    if (sc == 0xE0) { mem_store_u32(s + 20, 1); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0xE1) { mem_store_u32(s + 24, 1); mem_store_u32(s + 28, 0); sched_wakeup_irq_kbd(); return(0); }
    if (e1 != 0) {
        u32 cnt = mem_load_u32(s + 28) + 1;
        mem_store_u32(s + 28, cnt);
        if (cnt >= 2) { mem_store_u32(s + 24, 0); }
        sched_wakeup_irq_kbd();
        return(0);
    }
    if (sc == 0xAA || sc == 0xB6) { mem_store_u32(s + 8, 0); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x1D) { mem_store_u32(s + 16, 1); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x9D) { mem_store_u32(s + 16, 0); sched_wakeup_irq_kbd(); return(0); }
    if (e0 != 0) {
        mem_store_u32(s + 20, 0);
        if ((sc & 0x80) != 0) { sched_wakeup_irq_kbd(); return(0); }
        if (sc == 0x48) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'A'); }
        else if (sc == 0x50) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'B'); }
        else if (sc == 0x4D) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'C'); }
        else if (sc == 0x4B) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'D'); }
        else if (sc == 0x47) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'H'); }
        else if (sc == 0x4F) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'F'); }
        else if (sc == 0x49) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'5'); kbd_queue((u8)'~'); }
        else if (sc == 0x51) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'6'); kbd_queue((u8)'~'); }
        else if (sc == 0x52) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'2'); kbd_queue((u8)'~'); }
        else if (sc == 0x53) { kbd_queue(27); kbd_queue((u8)'['); kbd_queue((u8)'3'); kbd_queue((u8)'~'); }
        sched_wakeup_irq_kbd();
        return(0);
    }
    if ((sc & 0x80) != 0) { sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x2A || sc == 0x36) { mem_store_u32(s + 8, 1); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x3A) {
        u32 caps = mem_load_u32(s + 12);
        if (caps == 0) { caps = 1; } else { caps = 0; }
        mem_store_u32(s + 12, caps);
        if (caps != 0) { kbd_shim_set_leds(4); } else { kbd_shim_set_leds(0); }
        sched_wakeup_irq_kbd();
        return(0);
    }
    if (sc < 58) {
        u32 shift = mem_load_u32(s + 8);
        u32 caps = mem_load_u32(s + 12);
        u8 c = (u8)kbdmap_translate((u64)sc, (u64)shift, (u64)caps);
        u32 ctrl = mem_load_u32(s + 16);
        if (ctrl != 0 && c == (u8)'c') { sched_signal_current(2); sched_wakeup_irq_kbd(); return(0); }
        if (c != 0) { kbd_queue(c); }
    }
    sched_wakeup_irq_kbd();
    return(0);
}
