sc.false

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;

const RSDP_SIG0 = 82;  // R
const RSDP_SIG1 = 83;  // S
const RSDP_SIG2 = 68;  // D
const RSDP_SIG3 = 32;  //
const RSDP_SIG4 = 80;  // P
const RSDP_SIG5 = 84;  // T
const RSDP_SIG6 = 82;  // R
const RSDP_SIG7 = 32;  //

sect.shared
u64 rsdp_ptr = 0;
u32 use_xsdt = 0;
u64 table_phys = 0;
EOS

fn check_sig(u64 mem, u64 sig, u32 len) -> i32 {
    u32 i = 0;
    while (i < len) {
        u8 a = mem_load_u8(mem + (u64)i);
        u8 b = mem_load_u8(sig + (u64)i);
        if (a != b) { return(0); }
        i = i + 1;
    }
    return(1);
}

fn find_rsdp() -> u64 {
    u64 mem = 0xE0000;
    while (mem < 0x100000) {
        if (mem_load_u8(mem) == RSDP_SIG0) {
            if (mem_load_u8(mem+1) == RSDP_SIG1 && mem_load_u8(mem+2) == RSDP_SIG2 &&
                mem_load_u8(mem+3) == RSDP_SIG3 && mem_load_u8(mem+4) == RSDP_SIG4 &&
                mem_load_u8(mem+5) == RSDP_SIG5 && mem_load_u8(mem+6) == RSDP_SIG6 &&
                mem_load_u8(mem+7) == RSDP_SIG7) {
                return(mem);
            }
        }
        mem = mem + 16;
    }
    u64 ebda = ((u64)mem_load_u16(0x40E)) << 4;
    mem = ebda;
    u64 ebda_end = ebda + 1024;
    while (mem < ebda_end) {
        if (mem_load_u8(mem) == RSDP_SIG0) {
            if (mem_load_u8(mem+1) == RSDP_SIG1 && mem_load_u8(mem+2) == RSDP_SIG2 &&
                mem_load_u8(mem+3) == RSDP_SIG3 && mem_load_u8(mem+4) == RSDP_SIG4 &&
                mem_load_u8(mem+5) == RSDP_SIG5 && mem_load_u8(mem+6) == RSDP_SIG6 &&
                mem_load_u8(mem+7) == RSDP_SIG7) {
                return(mem);
            }
        }
        mem = mem + 16;
    }
    return(0);
}

export fn acpi_find_table(u64 signature) -> u64 {
    u64 rsdp = shared:rsdp_ptr;
    if (rsdp == 0) { return(0); }
    u64 tp = shared:table_phys;
    u32 xsdt = shared:use_xsdt;
    u64 hhdm = 0xFFFF800000000000;
    if (xsdt != 0) {
        u64 xsdt_v = tp + hhdm;
        u32 len = mem_load_u32(xsdt_v + 4);
        u64 entries = ((u64)len - 36) / 8;
        u64 ptrs = xsdt_v + 36;
        u64 i = 0;
        while (i < entries) {
            u64 phys = mem_load_u64(ptrs + i * 8);
            u64 h = phys + hhdm;
            if (check_sig(h, signature, 4) != 0) { return(phys); }
            i = i + 1;
        }
        return(0);
    }
    u64 rsdt_v = tp + hhdm;
    u32 len2 = mem_load_u32(rsdt_v + 4);
    u64 entries2 = ((u64)len2 - 36) / 4;
    u64 p32 = rsdt_v + 36;
    u64 j = 0;
    while (j < entries2) {
        u32 phys32 = mem_load_u32(p32 + j * 4);
        u64 h2 = ((u64)phys32) + hhdm;
        if (check_sig(h2, signature, 4) != 0) { return((u64)phys32); }
        j = j + 1;
    }
    return(0);
}

export fn acpi_init() -> i32 {
    u64 r = find_rsdp();
    shared:rsdp_ptr = r;
    if (r == 0) { return(-1); }
    u8 rev = mem_load_u8(r + 15);
    if (rev >= 2) {
        u64 xsdt = mem_load_u64(r + 24);
        if (xsdt != 0) {
            shared:use_xsdt = 1;
            shared:table_phys = xsdt;
            return(0);
        }
    }
    shared:use_xsdt = 0;
    shared:table_phys = (u64)mem_load_u32(r + 16);
    return(0);
}
