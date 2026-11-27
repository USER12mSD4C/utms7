#ifndef PCI_H
#define PCI_H

#include "../include/types.h"

typedef struct {
    u16 vendor_id;
    u16 device_id;
    u8 class_code;
    u8 subclass;
    u8 prog_if;
    u8 header_type;
    u32 bar[6];
    u8 irq;
    u8 bus;
    u8 slot;
    u8 func;
} pci_dev_t;

typedef int (*pci_driver_init_t)(pci_dev_t* dev);

typedef struct {
    const char* name;
    pci_driver_init_t init;
    u16 vendor_id;
    u16 device_id;
    u8 class_code;
    u8 subclass;
    u8 reserved[10];
} pci_driver_t;

#define PCI_ANY_ID 0xFFFF
#define PCI_ANY_CLASS 0xFF

#define PCI_DRIVER(_name, _vendor, _device, _class, _init) \
    static pci_driver_t __pci_driver_##_name \
        __attribute__((used, section(".pci_drivers"), aligned(32))) = { \
        .name = #_name, \
        .init = _init, \
        .vendor_id = _vendor, \
        .device_id = _device, \
        .class_code = _class, \
        .subclass = 0xFF, \
        .reserved = {0} \
    }

int pci_init(void);
void kmod_pci_register_driver(pci_driver_t* drv);
pci_dev_t* pci_find_device(u16 vendor, u16 device);
void pci_scan_network(void);
u32 pci_read_config(u8 bus, u8 slot, u8 func, u8 offset);
void pci_write_config(u8 bus, u8 slot, u8 func, u8 offset, u32 value);

#endif
