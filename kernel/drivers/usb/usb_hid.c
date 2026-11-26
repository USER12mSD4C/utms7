#include "../../../include/types.h"
#include "../../../include/config.h"

#ifdef CONFIG_USB_HID

#include "../../../include/print.h"
#include "../../../include/string.h"
#include "../input/keyboard.h"
#include "../input/mouse.h"

/* USB HID boot keyboard report: [mod,res,k1..k6] */
static const char hid_to_ascii[128] = {
    0,0,0,0,'a','b','c','d','e','f','g','h','i','j','k','l','m','n','o','p','q','r','s','t','u','v','w','x','y','z',
    '1','2','3','4','5','6','7','8','9','0','\n',27,'\b','\t',' ','-','=','[',']','\\',0,';','\'','`',',','.','/',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};
static const char hid_to_ascii_shift[128] = {
    0,0,0,0,'A','B','C','D','E','F','G','H','I','J','K','L','M','N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
    '!','@','#','$','%','^','&','*','(',')','\n',27,'\b','\t',' ','_','+','{','}','|',0,':','"','~','<','>','?',
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};

void usb_hid_handle_kbd_report(u8 *prev, int *has_prev, const u8 *rep) {
    if (*has_prev && memcmp(rep, prev, 8) == 0) return;
    u8 mod = rep[0];
    int shift = (mod & 0x22) ? 1 : 0;
    for (int i=2;i<8;i++) {
        u8 kc = rep[i];
        if (kc < 4 || kc >= 128) continue;
        int was = 0;
        if (*has_prev) for (int j=2;j<8;j++) if (prev[j] == kc) was = 1;
        if (was) continue;
        char c = shift ? hid_to_ascii_shift[kc] : hid_to_ascii[kc];
        if (c) keyboard_inject_char((u8)c);
    }
    memcpy(prev, rep, 8);
    *has_prev = 1;
}

void usb_hid_handle_mouse_report(const u8 *rep, u32 len) {
    if (len < 3) return;
    u8 buttons = rep[0] & 0x07;
    i16 dx = (i8)rep[1];
    i16 dy = (i8)rep[2];
    mouse_inject_usb(dx, dy, buttons);
}

#else

void usb_hid_handle_kbd_report(u8 *prev, int *has_prev, const u8 *rep) { (void)prev;(void)has_prev;(void)rep; }
void usb_hid_handle_mouse_report(const u8 *rep, u32 len) { (void)rep;(void)len; }

#endif
