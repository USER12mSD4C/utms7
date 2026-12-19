#include "../../../include/types.h"
#include "../../../include/config.h"
#include "../../../include/io.h"
#include "../../../include/print.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static u32 sound_pci_read(u8 bus, u8 slot, u8 func, u8 offset) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (offset & 0xFCu);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

int sound_init(void) {
#ifdef CONFIG_SOUND
    print("[sound] probe: scanning PCI audio controllers\n");
    u32 found = 0;

    for (u32 bus = 0; bus < 256; bus++) {
        for (u32 slot = 0; slot < 32; slot++) {
            for (u32 func = 0; func < 8; func++) {
                u32 id = sound_pci_read((u8)bus, (u8)slot, (u8)func, 0);
                if (id == 0xFFFFFFFFu) {
                    if (func == 0) break;
                    continue;
                }

                u16 vendor = id & 0xFFFFu;
                u16 dev = (id >> 16) & 0xFFFFu;
                u32 class_rev = sound_pci_read((u8)bus, (u8)slot, (u8)func, 0x08);
                u8 class_code = (class_rev >> 24) & 0xFFu;
                u8 subclass = (class_rev >> 16) & 0xFFu;
                u8 progif = (class_rev >> 8) & 0xFFu;

                int is_hda = (class_code == 0x04 && subclass == 0x03);
                int is_ac97 = (class_code == 0x04 && subclass == 0x01);
                if (!is_hda && !is_ac97) {
                    u32 hdr = sound_pci_read((u8)bus, (u8)slot, (u8)func, 0x0C);
                    u8 header = (hdr >> 16) & 0xFFu;
                    if (func == 0 && !(header & 0x80u)) break;
                    continue;
                }

#ifdef CONFIG_HDA
                if (is_hda) {
                    extern int hda_init_controller(u8 bus, u8 slot, u8 func);
                    print("[sound] HDA controller ");
                    printhex(vendor);
                    print(":");
                    printhex(dev);
                    print(" progIF=");
                    printhex(progif);
                    print(" bdf=");
                    printnum(bus);
                    print(":");
                    printnum(slot);
                    print(".");
                    printnum(func);
                    print("\n");
                    if (hda_init_controller((u8)bus,(u8)slot,(u8)func) != 0)
                        print("[sound] HDA init failed\n");
                    found++;
                }
#endif
#ifdef CONFIG_AC97
                if (is_ac97) {
                    print("[sound] AC97 controller ");
                    printhex(vendor);
                    print(":");
                    printhex(dev);
                    print(" progIF=");
                    printhex(progif);
                    print(" bdf=");
                    printnum(bus);
                    print(":");
                    printnum(slot);
                    print(".");
                    printnum(func);
                    print(" (detection only; MMIO/DMA/IRQ disabled)\n");
                    found++;
                }
#endif
#if !defined(CONFIG_HDA) && !defined(CONFIG_AC97)
                (void)vendor; (void)dev; (void)progif; (void)is_hda; (void)is_ac97;
#endif

                u32 hdr = sound_pci_read((u8)bus, (u8)slot, (u8)func, 0x0C);
                u8 header = (hdr >> 16) & 0xFFu;
                if (func == 0 && !(header & 0x80u)) break;
            }
        }
    }

    if (!found) {
        print("[sound] no supported audio controllers found\n");
    } else {
        print("[sound] found ");
        printnum(found);
        print(" audio controller(s)\n");
    }
#else
    (void)0;
#endif
    return 0;
}
