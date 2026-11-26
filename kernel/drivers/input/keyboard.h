#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "../include/types.h"

#define KEY_BUFFER_SIZE 128

/* PS/2 Set LEDs (0xED) bitmask, per Linux atkbd.c:
 *   bit 0 = Scroll Lock, bit 1 = Num Lock, bit 2 = Caps Lock.
 * The T420 only has a Caps Lock LED, so use KBD_LED_CAPS. */
#define KBD_LED_SCROLL  0x01
#define KBD_LED_NUM     0x02
#define KBD_LED_CAPS    0x04

#define KEY_UP      0xE0
#define KEY_DOWN    0xE1
#define KEY_LEFT    0xE2
#define KEY_RIGHT   0xE3
#define KEY_HOME    0xE4
#define KEY_END     0xE5
#define KEY_PGUP    0xE6
#define KEY_PGDN    0xE7
#define KEY_INSERT  0xE8
#define KEY_DELETE  0xE9
#define KEY_F1      0xEA
#define KEY_F2      0xEB
#define KEY_F3      0xEC
#define KEY_F4      0xED
#define KEY_F5      0xEE
#define KEY_F6      0xEF
#define KEY_F7      0xF0
#define KEY_F8      0xF1
#define KEY_F9      0xF2
#define KEY_F10     0xF3
#define KEY_F11     0xF4
#define KEY_F12     0xF5

#define KEY_MOD_SHIFT   1
#define KEY_MOD_CTRL    2
#define KEY_MOD_ALT     4

int keyboard_init(void);
u8 keyboard_getc(void);
int keyboard_data_ready(void);
int keyboard_get_modifiers(void);
void keyboard_wake_waiters(void);
void keyboard_wait_data(void);
void keyboard_inject_char(u8 c);

#endif
