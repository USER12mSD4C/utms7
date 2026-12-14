#include "keyboard.h"
#include "../../../include/io.h"
#include "../../arch/x86_64/idt.h"
#include "../../core/sched.h"
extern void print_char(char c);

extern void sched_do_switch_yield(void);
extern int sched_signal_current(int sig);
extern u64 kbdmap_init(void);
extern u64 kbdmap_translate(u64 sc, u64 shift, u64 caps);
extern void kbd_handle_scancode(u8 sc);

#define KBD_DATA 0x60
#define KBD_STATUS 0x64
#define KBD_TIMEOUT 100000
#define KBD_STAT_OUT_FULL 0x01
#define KBD_STAT_IN_FULL  0x02
#define I8042_CTR_KBDINT  0x01
#define I8042_CTR_AUXINT  0x02
#define I8042_CTR_KBDDIS  0x10
#define I8042_CTR_XLATE   0x40

typedef struct { u32 head, tail, shift, caps, ctrl, e0, e1, e1_count, wait_channel, alt; } kbd_state_t;
static u8 kbd_buffer[KEY_BUFFER_SIZE];
static kbd_state_t kbd_state;
static int keyboard_wait_channel;

u64 kbd_state_ptr(void) { return (u64)&kbd_state; }
u64 kbd_buf_ptr(void) { return (u64)kbd_buffer; }
void sched_wakeup_irq_kbd(void) { sched_wakeup_irq((void*)&keyboard_wait_channel); }

static int kbd_wait_input_empty(void) { for (int i=0;i<KBD_TIMEOUT;i++){ if(!(inb(KBD_STATUS)&KBD_STAT_IN_FULL)) return 0; io_wait(); } return -1; }
static int kbd_wait_output_full(void) { for (int i=0;i<KBD_TIMEOUT;i++){ if(inb(KBD_STATUS)&KBD_STAT_OUT_FULL) return 0; io_wait(); } return -1; }
static int kbd_flush_output(void) { for (int i=0;i<KBD_TIMEOUT;i++){ if(!(inb(KBD_STATUS)&KBD_STAT_OUT_FULL)) return 0; (void)inb(KBD_DATA); io_wait(); } return -1; }
static int kbd_read_data(u8* out) { if(!out) return -1; if(kbd_wait_output_full()!=0) return -1; *out=inb(KBD_DATA); return 0; }
static int kbd_write_command(u8 cmd) { if(kbd_wait_input_empty()!=0) return -1; outb(KBD_STATUS,cmd); io_wait(); return 0; }
static int kbd_write_data(u8 value) { if(kbd_wait_input_empty()!=0) return -1; outb(KBD_DATA,value); io_wait(); return 0; }

static int kbd_ps2_byte(u8 byte) {
    for (int attempt=0; attempt<3; attempt++) {
        if (kbd_write_data(byte) != 0) return -1;
        int nak = 0;
        for (int tries=0; tries<8; tries++) {
            u8 value=0; if (kbd_read_data(&value)!=0) return 0;
            if (value==0xFA) return 0;
            if (value==0xFE) { nak=1; break; }
        }
        if (!nak) return 0;
    }
    return -1;
}

void kbd_shim_set_leds(u8 mask) {
    (void)kbd_flush_output();
    if (kbd_ps2_byte(0xED) == 0) (void)kbd_ps2_byte((u8)(mask & 0x07));
    (void)kbd_flush_output();
}

void keyboard_wake_waiters(void) { sched_wakeup_irq((void*)&keyboard_wait_channel); }

static int serial_probe(void);
void keyboard_wait_data(void) {
    __asm__ volatile("cli");
    if (kbd_state.head == kbd_state.tail && !(serial_probe() && (inb(0x3FD) & 1))) {
        process_t* p = sched_current();
        if (p) {
            p->state = PROC_BLOCKED;
            p->waiting_for = (struct process*)&keyboard_wait_channel;
            __asm__ volatile("sti");
            /* wake on next PIT tick or interrupt; timeout-style yield */
            sched_do_switch_yield();
            return;
        }
    }
    __asm__ volatile("sti");
}

void keyboard_handler(void) {
    u8 sc = inb(KBD_DATA);
    kbd_handle_scancode(sc);
}

/* COM1 presence: scratch-register probe. A missing UART reads back
 * 0xFF on every port (LSR=0xFF forever), which previously could wedge
 * the serial paths; a noisy-but-present UART is handled by the LSR
 * error discard below. Only probe-positive ports are ever polled. */
static int serial_ok = -1;
static int serial_probe(void) {
    if (serial_ok >= 0) return serial_ok;
    outb(0x3FF, 0xA5);
    serial_ok = (inb(0x3FF) == 0xA5) ? 1 : 0;
    return serial_ok;
}

static void serial_handler(void) {
    /* Bounded: an interrupt handler must always return. */
    for (int iter = 0; iter < 64; iter++) {
        u8 lsr = inb(0x3FD);
        if (!(lsr & 1)) break;
        u8 c = inb(0x3F8);
        /* Drop bytes framed with overrun/parity/framing/break errors:
         * on real hardware a floating/noisy RX line produces exactly
         * these, and injecting them put invalid UTF-8 garbage (the
         * "symbol from nowhere") into the console tty, crashing
         * readline-based shells with Io(Kind(InvalidData)). */
        if ((lsr & 0x1E) || c == 0) continue;
        if (c == '\r') c = '\n';
        keyboard_inject_char(c);
    }
}

int keyboard_init(void) {
    u8 config = 0;
    for(int i=0;i<KEY_BUFFER_SIZE;i++) kbd_buffer[i]=0;
    kbd_state.head=0; kbd_state.tail=0; kbd_state.shift=0; kbd_state.caps=0; kbd_state.ctrl=0; kbd_state.e0=0; kbd_state.e1=0; kbd_state.e1_count=0; kbd_state.wait_channel=0;
    keyboard_wait_channel = 0;
    (void)kbdmap_init();
    if (kbd_flush_output()!=0) return -1;
    if (kbd_write_command(0xAD)!=0) return -1;
    (void)kbd_flush_output();
    if (kbd_write_command(0x20)!=0) return -1;
    if (kbd_read_data(&config)!=0) return -1;
    int translated = (config & I8042_CTR_XLATE) != 0;
    config = (u8)((config | (I8042_CTR_KBDINT | I8042_CTR_AUXINT)) & ~(u8)I8042_CTR_KBDDIS);
    if (kbd_write_command(0x60)!=0) return -1;
    if (kbd_write_data(config)!=0) return -1;
    if (kbd_write_command(0xAE)!=0) return -1;
    (void)kbd_flush_output();
    if (!translated) { if (kbd_ps2_byte(0xF0)==0) (void)kbd_ps2_byte(0x01); }
    (void)kbd_flush_output();
    idt_register_irq(1, keyboard_handler);
    irq_unmask(1);
    /* init COM1 for serial console input */
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x80);
    outb(0x3F8, 0x01);
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x03);
    outb(0x3FC, 0x0B);
    outb(0x3F9, 0x01);
    if (serial_probe()) {
        idt_register_irq(4, serial_handler);
        irq_unmask(4);
    }
    kbd_shim_set_leds(0);
    return 0;
}

static inline int serial_data_ready(void) { return serial_probe() && (inb(0x3FD) & 1); }

int keyboard_data_ready(void) { return kbd_state.head != kbd_state.tail || serial_data_ready(); }

u8 keyboard_getc(void) {
    while (kbd_state.head == kbd_state.tail) {
        if (serial_data_ready()) {
            u8 lsr = inb(0x3FD);
            u8 c = inb(0x3F8);
            /* Same LSR-error discard as serial_handler: never hand a
             * noise-framed byte to the tty readers (syscall fd0 path
             * consumes keyboard_getc directly, unfiltered). */
            if ((lsr & 0x1E) || c == 0) { keyboard_wait_data(); continue; }
            if (c == '\r') c = '\n';
            return c;
        }
        keyboard_wait_data();
    }
    u8 c = kbd_buffer[kbd_state.tail];
    kbd_state.tail = (kbd_state.tail + 1) % KEY_BUFFER_SIZE;
    return c;
}

int keyboard_get_modifiers(void) { return (int)(kbd_state.shift | (kbd_state.caps << 1) | (kbd_state.ctrl << 2)); }

void keyboard_inject_char(u8 c) {
    if (!c) return;
    int next = (kbd_state.head + 1) % KEY_BUFFER_SIZE;
    if (next != kbd_state.tail) {
        kbd_buffer[kbd_state.head] = c;
        kbd_state.head = next;
    }
    keyboard_wake_waiters();
}
