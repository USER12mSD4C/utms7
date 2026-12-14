sc.false

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn kbdmap_translate(u64 sc, u64 shift, u64 caps) -> u64;
extern fn kbd_shim_set_leds(u8 mask) -> u64;
extern fn sched_signal_current(i32 sig) -> i32;
extern fn print(u64 s) -> u64;
extern fn printnum(u64 n) -> u64;
extern fn vt_switch_to(u32 n) -> u64;
extern fn sched_wakeup_irq_kbd() -> u64;
extern fn kbd_state_ptr() -> u64;
extern fn evdev_push_event(u16 type, u16 code, i32 value) -> u64;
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

// Map an E0-prefixed set-1 scancode to a Linux evdev key code (0 = none).
fn e0_code(u8 sc) -> u16 {
    if (sc == 0x48) { return(103); }   // up
    if (sc == 0x50) { return(108); }   // down
    if (sc == 0x4D) { return(106); }   // right
    if (sc == 0x4B) { return(105); }   // left
    if (sc == 0x47) { return(102); }   // home
    if (sc == 0x4F) { return(107); }   // end
    if (sc == 0x49) { return(104); }   // pageup
    if (sc == 0x51) { return(109); }   // pagedown
    if (sc == 0x52) { return(110); }   // insert
    if (sc == 0x53) { return(111); }   // delete
    if (sc == 0x1D) { return(97); }    // right ctrl
    if (sc == 0x38) { return(100); }   // right alt
    if (sc == 0x5B) { return(125); }   // left super
    if (sc == 0x5C) { return(126); }   // right super
    if (sc == 0x35) { return(98); }    // keypad /
    if (sc == 0x1C) { return(96); }    // keypad enter
    return(0);
}

export fn kbd_handle_scancode(u8 sc) -> u64 {
    // 0x00/0xFF are not valid set-1 scancodes (spurious IRQ / overrun
    // markers some controllers emit): never let them reach evdev/tty.
    if (sc == 0x00 || sc == 0xFF) { sched_wakeup_irq_kbd(); return(0); }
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
    if (sc == 0xAA || sc == 0xB6) {
        mem_store_u32(s + 8, 0);
        if (sc == 0xAA) { evdev_push_event(1, 42, 0); } else { evdev_push_event(1, 54, 0); }
        sched_wakeup_irq_kbd(); return(0);
    }
    if (sc == 0x38 && e0 == 0) { mem_store_u32(s + 36, 1); evdev_push_event(1, 56, 1); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0xB8 && e0 == 0) { mem_store_u32(s + 36, 0); evdev_push_event(1, 56, 0); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x1D) { mem_store_u32(s + 16, 1); evdev_push_event(1, 29, 1); sched_wakeup_irq_kbd(); return(0); }
    if (sc == 0x9D) { mem_store_u32(s + 16, 0); evdev_push_event(1, 29, 0); sched_wakeup_irq_kbd(); return(0); }
    if (e0 != 0) {
        mem_store_u32(s + 20, 0);
        if (sc == 0x38) { mem_store_u32(s + 36, 1); evdev_push_event(1, 100, 1); sched_wakeup_irq_kbd(); return(0); }
        if (sc == 0xB8) { mem_store_u32(s + 36, 0); evdev_push_event(1, 100, 0); sched_wakeup_irq_kbd(); return(0); }
        if ((sc & 0x80) != 0) {
        u16 ec = e0_code((u8)(sc & 0x7F));
        if (ec != 0) { evdev_push_event(1, ec, 0); }
        sched_wakeup_irq_kbd(); return(0);
    }
        u16 mc = e0_code(sc);
        if (mc != 0) { evdev_push_event(1, mc, 1); }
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
    if ((sc & 0x80) != 0) {
        // key release: evdev consumers (Xorg via xinputd) need the up edge,
        // otherwise keys/modifiers stick forever
        evdev_push_event(1, (u16)(sc & 0x7F), 0);
        sched_wakeup_irq_kbd(); return(0);
    }
    if (sc == 0x2A || sc == 0x36) {
        mem_store_u32(s + 8, 1);
        if (sc == 0x2A) { evdev_push_event(1, 42, 1); } else { evdev_push_event(1, 54, 1); }
        sched_wakeup_irq_kbd(); return(0);
    }
    if (sc == 0x3A) {
        evdev_push_event(1, 58, 1);
        u32 caps = mem_load_u32(s + 12);
        if (caps == 0) { caps = 1; } else { caps = 0; }
        mem_store_u32(s + 12, caps);
        if (caps != 0) { kbd_shim_set_leds(4); } else { kbd_shim_set_leds(0); }
        sched_wakeup_irq_kbd();
        return(0);
    }
    if (sc >= 0x3B && sc <= 0x40) {
        u32 kc = mem_load_u32(s + 16);
        u32 ka = mem_load_u32(s + 36);
        if (kc != 0) { print((u64)"[kbd] Fkey ka="); printnum((u64)ka); print((u64)"\n"); }
        if (kc != 0 && ka != 0) {
            vt_switch_to((u32)sc - 0x3B);
            sched_wakeup_irq_kbd();
            return(0);
        }
    }
    evdev_push_event(1, (u16)sc, 1);
    if (sc < 58) {
        u32 shift = mem_load_u32(s + 8);
        u32 caps = mem_load_u32(s + 12);
        u8 c = (u8)kbdmap_translate((u64)sc, (u64)shift, (u64)caps);
        u32 ctrl = mem_load_u32(s + 16);
        if (ctrl != 0 && c == (u8)'c') { print((u64)"^C\n"); sched_signal_current(2); sched_wakeup_irq_kbd(); return(0); }
        if (ctrl != 0 && c == (u8)'z') { print((u64)"^Z\n"); sched_signal_current(20); sched_wakeup_irq_kbd(); return(0); }
        if (c != 0) { kbd_queue(c); }
    }
    sched_wakeup_irq_kbd();
    return(0);
}
