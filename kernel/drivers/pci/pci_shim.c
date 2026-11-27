#include "../../../include/types.h"
#include "../../../include/io.h"
#include "../../../include/print.h"
#include "pci.h"

static u8 pci_state[4 + 32*40];
u64 pci_state_ptr(void){ return (u64)pci_state; }
extern u32 pci_read_config(u8 bus, u8 slot, u8 func, u8 offset);
extern void pci_write_config(u8 bus, u8 slot, u8 func, u8 offset, u32 value);
extern u32 pci_scan(void);
extern u32 pci_get_count(void);
extern u32 pci_dev_field(u32 idx, u32 field);
extern u32 pci_dev_bar(u32 idx, u32 bar);

static pci_dev_t pci_devices[32];
static int pci_device_count = 0;

#define MAX_DYN_PCI_DRIVERS 32
static pci_driver_t dyn_pci_drivers[MAX_DYN_PCI_DRIVERS];
static int dyn_pci_driver_count = 0;

static void pci_probe_one(pci_driver_t* drv, pci_dev_t* d) {
    if ((drv->vendor_id == PCI_ANY_ID || drv->vendor_id == d->vendor_id) &&
        (drv->device_id == PCI_ANY_ID || drv->device_id == d->device_id) &&
        (drv->class_code == PCI_ANY_CLASS || drv->class_code == d->class_code) &&
        (drv->subclass == 0xFF || drv->subclass == d->subclass)) {
        print("  Probe "); print(drv->name); print(" on "); printhex(d->vendor_id); print(":"); printhex(d->device_id); print("\n");
        drv->init(d);
    }
}

void kmod_pci_register_driver(pci_driver_t* drv) {
    if (!drv) return;
    if (dyn_pci_driver_count < MAX_DYN_PCI_DRIVERS) {
        dyn_pci_drivers[dyn_pci_driver_count++] = *drv;
    }
    for (int i = 0; i < pci_device_count; i++) pci_probe_one(drv, &pci_devices[i]);
}

int pci_init(void) {
    print("PCI: scanning...\n");
    pci_scan();
    pci_device_count = (int)pci_get_count();
    for(int i=0;i<pci_device_count && i<32;i++){
        pci_dev_t* d=&pci_devices[i];
        d->bus=pci_dev_field(i,0); d->slot=pci_dev_field(i,1); d->func=pci_dev_field(i,2);
        d->vendor_id=pci_dev_field(i,3); d->device_id=pci_dev_field(i,4);
        d->class_code=pci_dev_field(i,5); d->subclass=pci_dev_field(i,6); d->prog_if=pci_dev_field(i,7);
        d->irq=pci_dev_field(i,8); d->header_type=0;
        for(int b=0;b<6;b++) d->bar[b]=pci_dev_bar(i,b);
        print("  "); printnum(d->bus); print(":"); printnum(d->slot); print("."); printnum(d->func);
        print(" "); printhex(d->vendor_id); print(":"); printhex(d->device_id);
        print(" class="); printnum(d->class_code); print("."); printnum(d->subclass);
        if(d->class_code==0x02) print(" NET");
        if(d->class_code==0x01 && d->subclass==0x06 && d->prog_if==0x01) print(" AHCI");
        if(d->class_code==0x03) print(" VGA");
        print("\n");
    }
    print("PCI: initializing devices...\n");
    extern char __pci_drivers_start[];
    extern char __pci_drivers_end[];
    pci_driver_t* drivers_start = (pci_driver_t*)(u64)__pci_drivers_start;
    int driver_count = (int)(((u64)__pci_drivers_end - (u64)__pci_drivers_start) / sizeof(pci_driver_t));
    for (int i = 0; i < pci_device_count; i++) {
        pci_dev_t* d = &pci_devices[i];
        for (int j = 0; j < driver_count; j++) pci_probe_one(&drivers_start[j], d);
        for (int j = 0; j < dyn_pci_driver_count; j++) pci_probe_one(&dyn_pci_drivers[j], d);
    }
    return 0;
}

pci_dev_t* pci_find_device(u16 vendor, u16 device) {
    for (int i = 0; i < pci_device_count; i++) if (pci_devices[i].vendor_id == vendor && pci_devices[i].device_id == device) return &pci_devices[i];
    return NULL;
}

void pci_scan_network(void) {
    print("PCI network devices:\n");
    for (int i = 0; i < pci_device_count; i++) {
        pci_dev_t* d = &pci_devices[i];
        if (d->class_code == 0x02) {
            print("  "); printhex(d->vendor_id); print(":"); printhex(d->device_id); print(" - ");
            if (d->vendor_id == 0x10EC && d->device_id == 0x8139) print("Realtek RTL8139");
            else if (d->vendor_id == 0x8086 && d->device_id == 0x100E) print("Intel PRO/1000");
            else print("Unknown NIC");
            print("\n");
        }
    }
}
