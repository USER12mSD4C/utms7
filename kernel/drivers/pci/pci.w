sc.false

; PCI config/scan state in Wand. Driver probing stays in C shim (function pointers).

extern fn pci_outl(u16 port, u32 val) -> u64;
extern fn pci_inl(u16 port) -> u32;
extern fn print(u64 s) -> u64;
extern fn printnum(u32 n) -> u64;
extern fn printhex(u64 v) -> u64;
extern fn mem_store_u16(u64 addr, u16 v) -> u64;
extern fn mem_store_u8(u64 addr, u8 v) -> u64;
extern fn mem_store_u32(u64 addr, u32 v) -> u64;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u32(u64 addr) -> u32;

const PCI_ADDR = 0xCF8;
const PCI_DATA = 0xCFC;
const MAX_DEVS = 32;
; dev layout: bus,slot,func,pad,vendor,device,class,subclass,progif,header,intr,pad,bar[6]=40 bytes
const DEV_SIZE = 40;

u8[1284] pci_state;
export fn pci_state_ptr() -> u64 { return((u64)pci_state); }

fn dev_ptr(u32 i) -> u64 { return(pci_state_ptr() + 4 + (u64)i * DEV_SIZE); }
fn get_count() -> u32 { return(mem_load_u32(pci_state_ptr())); }
fn set_count(u32 v) -> u64 { mem_store_u32(pci_state_ptr(), v); return(0); }

export fn pci_read_config(u8 bus, u8 slot, u8 func, u8 offset) -> u32 {
    u32 addr = 0x80000000;
    addr = addr | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | ((u32)offset & 0xFC);
    pci_outl(PCI_ADDR, addr);
    return(pci_inl(PCI_DATA));
}

export fn pci_write_config(u8 bus, u8 slot, u8 func, u8 offset, u32 value) -> u64 {
    u32 addr = 0x80000000;
    addr = addr | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | ((u32)offset & 0xFC);
    pci_outl(PCI_ADDR, addr);
    pci_outl(PCI_DATA, value);
    return(0);
}

export fn pci_scan() -> u32 {
    set_count(0);
    for (u32 bus = 0; bus < 256; bus++) {
        for (u32 slot = 0; slot < 32; slot++) {
            for (u32 func = 0; func < 8; func++) {
                u32 id = pci_read_config((u8)bus, (u8)slot, (u8)func, 0);
                if (id == 0xFFFFFFFF) {
                    if (func == 0) { break; }
                    continue;
                }
                u16 vendor = (u16)(id & 0xFFFF);
                u16 device = (u16)((id >> 16) & 0xFFFF);
                u32 class_reg = pci_read_config((u8)bus, (u8)slot, (u8)func, 8);
                u8 classc = (u8)((class_reg >> 24) & 0xFF);
                u8 subclass = (u8)((class_reg >> 16) & 0xFF);
                u8 progif = (u8)((class_reg >> 8) & 0xFF);
                u32 count = get_count();
                if (count < MAX_DEVS) {
                    u64 d = dev_ptr(count);
                    mem_store_u8(d+0, (u8)bus); mem_store_u8(d+1, (u8)slot); mem_store_u8(d+2, (u8)func); mem_store_u8(d+3, 0);
                    mem_store_u16(d+4, vendor); mem_store_u16(d+6, device);
                    mem_store_u8(d+8, classc); mem_store_u8(d+9, subclass); mem_store_u8(d+10, progif);
                    u32 hdr = pci_read_config((u8)bus, (u8)slot, (u8)func, 12);
                    mem_store_u8(d+11, (u8)((hdr >> 16) & 0xFF));
                    for (u32 i = 0; i < 6; i++) {
                        mem_store_u32(d + 16 + (u64)i*4, pci_read_config((u8)bus,(u8)slot,(u8)func,(u8)(0x10 + i*4)));
                    }
                    u32 irq_reg = pci_read_config((u8)bus,(u8)slot,(u8)func,0x3C);
                    mem_store_u8(d+12, (u8)(irq_reg & 0xFF));
                    set_count(count + 1);
                }
                if (func == 0) {
                    u32 hdr = pci_read_config((u8)bus, (u8)slot, 0, 12);
                    if (((hdr >> 16) & 0x80) == 0) { break; }
                }
            }
        }
    }
    return(get_count());
}

export fn pci_get_count() -> u32 { return(get_count()); }
export fn pci_dev_field(u32 idx, u32 field) -> u32 {
    if (idx >= get_count()) { return(0); }
    u64 d = dev_ptr(idx);
    if (field == 0) { return((u32)mem_load_u8(d+0)); }
    if (field == 1) { return((u32)mem_load_u8(d+1)); }
    if (field == 2) { return((u32)mem_load_u8(d+2)); }
    if (field == 3) { return((u32)mem_load_u16(d+4)); }
    if (field == 4) { return((u32)mem_load_u16(d+6)); }
    if (field == 5) { return((u32)mem_load_u8(d+8)); }
    if (field == 6) { return((u32)mem_load_u8(d+9)); }
    if (field == 7) { return((u32)mem_load_u8(d+10)); }
    if (field == 8) { return((u32)mem_load_u8(d+12)); }
    return(0);
}
export fn pci_dev_bar(u32 idx, u32 bar) -> u32 {
    if (idx >= get_count()) { return(0); }
    if (bar >= 6) { return(0); }
    return(mem_load_u32(dev_ptr(idx) + 16 + (u64)bar*4));
}
