#include "../../../include/io.h"
#include "../../../include/types.h"
u32 pci_read_config(u8 bus, u8 slot, u8 func, u8 offset) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (offset & 0xFC);
    outl(0xCF8, addr);
    return inl(0xCFC);
}
u64 pci_write_config(u8 bus, u8 slot, u8 func, u8 offset, u32 value) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | (offset & 0xFC);
    outl(0xCF8, addr);
    outl(0xCFC, value);
    return 0;
}
