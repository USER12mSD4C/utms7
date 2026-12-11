#include "pci.h"
#include "../../../include/io.h"
#include "../../../include/print.h"
#include "../../../include/string.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

u32 pci_read_config(u8 bus, u8 slot, u8 func, u8 offset) {
    u32 addr = 0x80000000 | (bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

void pci_write_config(u8 bus, u8 slot, u8 func, u8 offset, u32 value) {
    u32 addr = 0x80000000 | (bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC);
    outl(PCI_CONFIG_ADDR, addr);
    outl(PCI_CONFIG_DATA, value);
}

/* 128 functions: real desktops/servers (bridges, GPU + audio, NVMe, USB,
 * NICs) easily exceed 32 PCI functions, and a truncated table would silently
 * drop a GPU probed late in scan order. */
static pci_dev_t pci_devices[128];
static int pci_device_count = 0;

int pci_init(void) {
    print("PCI: scanning...\n");
    pci_device_count = 0;

    for (int bus = 0; bus < 256; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            for (int func = 0; func < 8; func++) {
                u32 id = pci_read_config(bus, slot, func, 0);
                if (id == 0xFFFFFFFF) {
                    if (func == 0) break;
                    continue;
                }

                u16 vendor = id & 0xFFFF;
                u16 device = (id >> 16) & 0xFFFF;

                u32 class_reg = pci_read_config(bus, slot, func, 8);
                u8 class = (class_reg >> 24) & 0xFF;
                u8 subclass = (class_reg >> 16) & 0xFF;
                u8 progif = (class_reg >> 8) & 0xFF;

                print("  ");
                printnum(bus);
                print(":");
                printnum(slot);
                print(".");
                printnum(func);
                print(" ");
                printhex(vendor);
                print(":");
                printhex(device);
                print(" class=");
                printnum(class);
                print(".");
                printnum(subclass);

                if (class == 0x02) print(" NET");
                if (class == 0x01 && subclass == 0x06 && progif == 0x01) print(" AHCI");
                if (class == 0x03) print(" VGA");
                print("\n");

                if (pci_device_count < (int)(sizeof(pci_devices) / sizeof(pci_devices[0]))) {
                    pci_dev_t* d = &pci_devices[pci_device_count];
                    d->vendor_id = vendor;
                    d->device_id = device;
                    d->bus = bus;
                    d->slot = slot;
                    d->func = func;
                    d->class_code = class;
                    d->subclass = subclass;
                    d->prog_if = progif;
                    u32 header = pci_read_config(bus, slot, func, 12);
                    d->header_type = (header >> 16) & 0xFF;
                    for (int i = 0; i < 6; i++) {
                        d->bar[i] = pci_read_config(bus, slot, func, 0x10 + i * 4);
                    }
                    u32 irq_reg = pci_read_config(bus, slot, func, 0x3C);
                    d->irq = irq_reg & 0xFF;
                    pci_device_count++;
                }

                if (func == 0) {
                    u32 hdr = pci_read_config(bus, slot, 0, 12);
                    if (!((hdr >> 16) & 0x80)) break;
                }
            }
        }
    }

    print("PCI: initializing devices...\n");

    extern char __pci_drivers_start[];
    extern char __pci_drivers_end[];

    pci_driver_t* drivers_start = (pci_driver_t*)(u64)__pci_drivers_start;
    int driver_count = (int)(((u64)__pci_drivers_end - (u64)__pci_drivers_start) / sizeof(pci_driver_t));

    for (int i = 0; i < pci_device_count; i++) {
        pci_dev_t* d = &pci_devices[i];

        for (int j = 0; j < driver_count; j++) {
            pci_driver_t* drv = &drivers_start[j];

            if ((drv->vendor_id == PCI_ANY_ID || drv->vendor_id == d->vendor_id) &&
                (drv->device_id == PCI_ANY_ID || drv->device_id == d->device_id) &&
                (drv->class_code == PCI_ANY_CLASS || drv->class_code == d->class_code) &&
                (drv->subclass == 0xFF || drv->subclass == d->subclass)) {
                print("  Probe ");
                print(drv->name);
                print(" on ");
                printhex(d->vendor_id);
                print(":");
                printhex(d->device_id);
                print("\n");
                drv->init(d);
            }
        }
    }

    return 0;
}

pci_dev_t* pci_find_device(u16 vendor, u16 device) {
    for (int i = 0; i < pci_device_count; i++) {
        if (pci_devices[i].vendor_id == vendor && pci_devices[i].device_id == device) {
            return &pci_devices[i];
        }
    }
    return NULL;
}

void pci_scan_network(void) {
    print("PCI network devices:\n");
    for (int i = 0; i < pci_device_count; i++) {
        pci_dev_t* d = &pci_devices[i];
        if (d->class_code == 0x02) {
            print("  ");
            printhex(d->vendor_id);
            print(":");
            printhex(d->device_id);
            print(" - ");
            if (d->vendor_id == 0x10EC && d->device_id == 0x8139) {
                print("Realtek RTL8139");
            } else if (d->vendor_id == 0x8086 && d->device_id == 0x100E) {
                print("Intel PRO/1000");
            } else {
                print("Unknown NIC");
            }
            print("\n");
        }
    }
}
