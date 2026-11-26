#ifndef XHCI_H
#define XHCI_H

#include "../../../include/types.h"
#include "usb.h"

int xhci_init_controller(u8 bus, u8 slot, u8 func, u8 progif);
int xhci_poll(void);
int xhci_has_keyboard(void);
int xhci_keyboard_getc(void);

#endif
