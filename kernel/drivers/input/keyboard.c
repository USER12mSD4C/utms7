#include "keyboard.h"
#include "../../../include/io.h"
#include "../../arch/x86_64/idt.h"
#include "../../core/sched.h"

extern void sched_yield(void);
extern int sched_signal_current(int sig);

#define KEYBOARD_DATA   0x60
#define BUFFER_SIZE     128

static volatile u8 kbd_buffer[BUFFER_SIZE];
static volatile int kbd_head = 0;
static volatile int kbd_tail = 0;
static volatile int kbd_shift = 0;
static volatile int kbd_caps = 0;
static volatile int kbd_ctrl = 0;

static const u8 sc_ascii[] = {
    0, 0, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/',0,
    '*',0,' ',0
};

static const u8 sc_ascii_shift[] = {
    0, 0, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*',0,' ',0
};

static volatile int kbd_e0 = 0;

void keyboard_handler(void) {
    u8 sc = inb(KEYBOARD_DATA);

    if (sc == 0xE0) {
        kbd_e0 = 1;
        return;
    }

    if (sc == 0xAA || sc == 0xB6) {
        kbd_shift = 0;
        return;
    }

    if (sc == 0x1D) { kbd_ctrl = 1; return; }
    if (sc == 0x9D) { kbd_ctrl = 0; return; }

    if (kbd_e0) {
        kbd_e0 = 0;
        if (sc & 0x80) return;

        const char* seq = NULL;
        switch (sc) {
            case 0x48: seq = "\033[A"; break;
            case 0x50: seq = "\033[B"; break;
            case 0x4D: seq = "\033[C"; break;
            case 0x4B: seq = "\033[D"; break;
            case 0x47: seq = "\033[H"; break;
            case 0x4F: seq = "\033[F"; break;
            case 0x49: seq = "\033[5~"; break;
            case 0x51: seq = "\033[6~"; break;
            case 0x52: seq = "\033[2~"; break;
            case 0x53: seq = "\033[3~"; break;
        }

        if (seq) {
            while (*seq) {
                int next = (kbd_head + 1) % BUFFER_SIZE;
                if (next != kbd_tail) {
                    kbd_buffer[kbd_head] = *seq++;
                    kbd_head = next;
                } else break;
            }
        }
        return;
    }

    if (sc & 0x80) return;

    if (sc == 0x2A || sc == 0x36) {
        kbd_shift = 1;
        return;
    }

    if (sc == 0x3A) {
        kbd_caps = !kbd_caps;
        return;
    }

    if (sc < 58) {
        u8 c = kbd_shift ? sc_ascii_shift[sc] : sc_ascii[sc];

        if (kbd_caps && !kbd_shift && c >= 'a' && c <= 'z') {
            c -= 32;
        } else if (kbd_caps && kbd_shift && c >= 'A' && c <= 'Z') {
            c += 32;
        }

        if (kbd_ctrl && c == 'c') {
            sched_signal_current(2);
            return;
        }

        if (c) {
            int next = (kbd_head + 1) % BUFFER_SIZE;
            if (next != kbd_tail) {
                kbd_buffer[kbd_head] = c;
                kbd_head = next;
            }
        }
    }
}

int keyboard_init(void) {
    kbd_head = 0;
    kbd_tail = 0;
    kbd_shift = 0;
    kbd_caps = 0;
    kbd_ctrl = 0;

    while (inb(0x64) & 0x02) { __asm__ volatile ("pause"); }
    outb(0x60, 0xF4);

    int t = 100000;
    while (t--) {
        if (inb(0x64) & 1) {
            u8 ack = inb(0x60);
            (void)ack;
            break;
        }
    }

    idt_register_irq(1, keyboard_handler);
    return 0;
}

static int serial_present = -1;

static int serial_probe(void) {
    if (serial_present >= 0) return serial_present;
    outb(0x3FF, 0xA5);
    serial_present = (inb(0x3FF) == 0xA5) ? 1 : 0;
    return serial_present;
}

static int serial_data_ready(void) {
    if (!serial_probe()) return 0;
    u8 lsr = inb(0x3FD);
    if (!(lsr & 1)) return 0;
    if (lsr & 0x1E) { (void)inb(0x3F8); return 0; } /* drop overrun/parity/framing/break */
    return 1;
}

int keyboard_data_ready(void) {
    if (kbd_head != kbd_tail) return 1;
    return serial_data_ready();
}

u8 keyboard_getc(void) {
    while (kbd_head == kbd_tail) {
        if (serial_data_ready()) {
            u8 c = inb(0x3F8);
            if (c == '\r') c = '\n';
            return c;
        }
        sched_yield();
    }
    u8 c = kbd_buffer[kbd_tail];
    kbd_tail = (kbd_tail + 1) % BUFFER_SIZE;
    return c;
}

int keyboard_get_modifiers(void) { return kbd_shift | (kbd_caps << 1) | (kbd_ctrl << 2); }

void keyboard_inject_char(u8 c) {
    if (!c) return;
    int next = (kbd_head + 1) % BUFFER_SIZE;
    if (next != kbd_tail) {
        kbd_buffer[kbd_head] = c;
        kbd_head = next;
    }
}
