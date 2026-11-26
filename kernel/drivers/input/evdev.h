#ifndef EVDEV_H
#define EVDEV_H

#include "../../../include/types.h"

#define EV_SYN 0x00
#define EV_KEY 0x01
#define EV_REL 0x02
#define EV_ABS 0x03

#define SYN_REPORT 0
#define REL_X 0x00
#define REL_Y 0x01
#define BTN_LEFT 0x110
#define BTN_RIGHT 0x111
#define BTN_MIDDLE 0x112

struct input_event {
    u64 tv_sec;
    u64 tv_usec;
    u16 type;
    u16 code;
    i32 value;
};

#define EVIOCGBIT(ev,len)  (0x80004520u | ((u32)(ev) << 8) | ((u32)(len) & 0xff))
#define EVIOCGNAME(len)    (0x80004506u | ((u32)(len) & 0xff))
#define EVIOCGID           0x80084502u

int evdev_init(void);
void evdev_push_event(u16 type, u16 code, i32 value);

#endif
