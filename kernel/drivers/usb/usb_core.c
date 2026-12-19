#include "../../../include/types.h"
#include "../../../include/config.h"
#include "../../../include/io.h"
#include "../../../include/print.h"
#include "usb.h"

#ifdef CONFIG_USB_XHCI
#include "xhci.h"
#endif
#ifdef CONFIG_USB_EHCI
extern int ehci_init_controller(unsigned char bus, unsigned char slot, unsigned char func, unsigned char progif);
#endif

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static u32 usb_pci_read(u8 bus, u8 slot, u8 func, u8 offset) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (offset & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

static void usb_idle_poll(void);
int usb_init(void) {
#ifdef CONFIG_USB
    print("[usb] probe: scanning PCI class 0x0C03\n");
    u32 found = 0;
    for (u32 bus = 0; bus < 256; bus++) {
        for (u32 slot = 0; slot < 32; slot++) {
            for (u32 func = 0; func < 8; func++) {
                u32 id = usb_pci_read((u8)bus,(u8)slot,(u8)func,0);
                if (id == 0xFFFFFFFFu) { if (func==0) break; continue; }
                u16 vendor = id & 0xFFFF;
                u16 dev = (id >> 16) & 0xFFFF;
                u32 class_rev = usb_pci_read((u8)bus,(u8)slot,(u8)func,0x08);
                u8 class_code = (class_rev >> 24) & 0xFF;
                u8 subclass = (class_rev >> 16) & 0xFF;
                u8 progif = (class_rev >> 8) & 0xFF;
                if (class_code == 0x0C && subclass == 0x03) {
                    print("[usb] controller "); printhex(vendor); print(":"); printhex(dev);
                    print(" progIF="); printhex(progif);
                    if (progif==0x00) print(" UHCI");
                    else if (progif==0x10) print(" OHCI");
                    else if (progif==0x20) print(" EHCI");
                    else if (progif==0x30) print(" xHCI");
                    else print(" unknown");
                    print(" bdf="); printnum(bus); print(":"); printnum(slot); print("."); printnum(func); print("\n");
                    found++;
#ifdef CONFIG_USB_XHCI
                    if (progif == 0x30) {
                        if (xhci_init_controller((u8)bus,(u8)slot,(u8)func,progif) != 0)
                            print("[usb] xHCI init failed\n");
                    }
#endif
#ifdef CONFIG_USB_EHCI
                    if (progif == 0x20) {
                        if (ehci_init_controller((u8)bus,(u8)slot,(u8)func,progif) != 0)
                            print("[usb] EHCI init failed\n");
                    }
#endif
                }
                u32 hdr = usb_pci_read((u8)bus,(u8)slot,(u8)func,0x0C);
                u8 header = (hdr >> 16) & 0xFF;
                if (func==0 && !(header & 0x80)) break;
            }
        }
    }
    if (!found) print("[usb] no USB controllers found\n");
    else { print("[usb] found "); printnum(found); print(" controllers\n"); }
    {
        extern void (*kernel_idle_hook)(void);
        kernel_idle_hook = usb_idle_poll;
    }
#else
    (void)0;
#endif
    return 0;
}

static void usb_idle_poll(void) {
    static int uctr = 0;
    if ((++uctr % 8) == 0) usb_poll();
}

int usb_poll(void) {
#ifdef CONFIG_USB_XHCI
    return xhci_poll();
#else
    return 0;
#endif
}
