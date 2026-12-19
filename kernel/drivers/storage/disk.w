sc.false

// Disk driver state/dispatch in Wand. AHCI and USB storage backends.

const DISK_MAX = 8;
const DISK_REC = 64; // present(4)+port(4)+sectors(8)+model[40]+type(1)+usb_idx(1)+pad
u8[516] disk_state;
export fn disk_state_ptr() -> u64 { return((u64)disk_state); }
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn ahci_read(u64 port, u32 lba, u32 count, u64 buf) -> i32;
extern fn ahci_write(u64 port, u32 lba, u32 count, u64 buf) -> i32;
extern fn ahci_init() -> i32;
extern fn usb_storage_read(u32 idx, u32 lba, u32 count, u64 buf) -> i32;
extern fn usb_storage_write(u32 idx, u32 lba, u32 count, u64 buf) -> i32;
extern fn ehci_storage_read(u32 idx, u32 lba, u32 count, u64 buf) -> i32;
extern fn ehci_storage_write(u32 idx, u32 lba, u32 count, u64 buf) -> i32;
extern fn print(u64 s) -> u64;
extern fn print_char(u64 c) -> u64;
extern fn printnum(u32 n) -> u64;

fn rec(u64 i) -> u64 { return(disk_state_ptr() + i * DISK_REC); }
fn present(u64 i) -> u32 { return(mem_load_u32(rec(i))); }
fn set_present(u64 i, u32 v) -> u64 { mem_store_u32(rec(i), v); return(0); }
fn port(u64 i) -> u32 { return(mem_load_u32(rec(i)+4)); }
fn set_port(u64 i, u32 v) -> u64 { mem_store_u32(rec(i)+4, v); return(0); }
fn sectors(u64 i) -> u64 { return(mem_load_u64(rec(i)+8)); }
fn set_sectors(u64 i, u64 v) -> u64 { mem_store_u64(rec(i)+8, v); return(0); }
fn model_ptr(u64 i) -> u64 { return(rec(i)+16); }
fn dtype(u64 i) -> u32 { return((u32)mem_load_u8(rec(i)+56)); }
fn set_dtype(u64 i, u32 v) -> u64 { mem_store_u8(rec(i)+56, (u8)v); return(0); }
fn usb_idx(u64 i) -> u32 { return((u32)mem_load_u8(rec(i)+57)); }
fn set_usb_idx(u64 i, u32 v) -> u64 { mem_store_u8(rec(i)+57, (u8)v); return(0); }

fn store_str40(u64 dst, u64 src) -> u64 {
    for (u64 i = 0; i < 40; i++) {
        u8 c = mem_load_u8(src + i);
        mem_store_u8(dst + i, c);
        if (c == 0) { return(0); }
    }
    mem_store_u8(dst + 40, 0);
    return(0);
}

fn disk_get_current() -> u64 { return((u64)mem_load_u32(disk_state_ptr() + DISK_MAX*DISK_REC)); }
fn disk_set_current(u64 v) -> u64 { mem_store_u32(disk_state_ptr() + DISK_MAX*DISK_REC, (u32)v); return(0); }

export fn ahci_register_disk(i32 port, u64 sec, u64 model) -> u64 {
    if (port < 0) { return(0); }
    if (port >= DISK_MAX) { return(0); }
    u64 i = (u64)port;
    set_present(i, 1);
    set_port(i, (u32)port);
    set_sectors(i, sec);
    set_dtype(i, 1);
    set_usb_idx(i, 0);
    store_str40(model_ptr(i), model);
    return(0);
}

export fn usb_storage_register_disk(u64 idx, u64 sec, u64 model) -> i32 {
    for (u64 i = 0; i < DISK_MAX; i++) {
        if (present(i) == 0) {
            set_present(i, 1);
            set_port(i, 0);
            set_sectors(i, sec);
            set_dtype(i, 2);
            set_usb_idx(i, (u32)idx);
            store_str40(model_ptr(i), model);
            return((i32)i);
        }
    }
    return(-1);
}

// EHCI mass-storage backend: dtype 3 (usb_idx selects EHCI device).
export fn ehci_register_disk(u64 idx, u64 sec, u64 model) -> i32 {
    for (u64 i = 0; i < DISK_MAX; i++) {
        if (present(i) == 0) {
            set_present(i, 1);
            set_port(i, 0);
            set_sectors(i, sec);
            set_dtype(i, 3);
            set_usb_idx(i, (u32)idx);
            store_str40(model_ptr(i), model);
            return((i32)i);
        }
    }
    return(-1);
}

export fn disk_get_sectors(u8 drive) -> u64 {
    i32 i = (i32)drive - 0x80;
    if (i < 0) { return(0); }
    if (i >= DISK_MAX) { return(0); }
    if (present((u64)i) == 0) { return(0); }
    return(sectors((u64)i));
}

export fn disk_get_sectors_by_index(i32 i) -> u64 {
    if (i < 0) { return(0); }
    if (i >= DISK_MAX) { return(0); }
    if (present((u64)i) == 0) { return(0); }
    return(sectors((u64)i));
}

export fn disk_init() -> i32 {
    for (u64 i = 0; i < DISK_MAX; i++) {
        set_present(i, 0); set_port(i, 0); set_sectors(i, 0); mem_store_u8(model_ptr(i), 0);
    }
    disk_set_current(0);
    ahci_init();
    return(0);
}

export fn disk_set_disk(i32 n) -> i32 {
    if (n < 0) { return(-1); }
    if (n >= DISK_MAX) { return(-1); }
    if (present((u64)n) == 0) { return(-1); }
    disk_set_current((u64)n);
    return(0);
}

export fn disk_set_drive(u8 drive) -> i32 { return(disk_set_disk((i32)drive - 0x80)); }

export fn disk_read(u32 lba, u32 count, u64 buffer) -> i32 {
    u64 cur = disk_get_current();
    if (present(cur) == 0) { return(-1); }
    if (dtype(cur) == 2) { return(usb_storage_read(usb_idx(cur), lba, count, buffer)); }
    if (dtype(cur) == 3) { return(ehci_storage_read(usb_idx(cur), lba, count, buffer)); }
    return(ahci_read((u64)port(cur), lba, count, buffer));
}

export fn disk_write(u32 lba, u32 count, u64 buffer) -> i32 {
    u64 cur = disk_get_current();
    if (present(cur) == 0) { return(-1); }
    if (dtype(cur) == 2) { return(usb_storage_write(usb_idx(cur), lba, count, buffer)); }
    if (dtype(cur) == 3) { return(ehci_storage_write(usb_idx(cur), lba, count, buffer)); }
    return(ahci_write((u64)port(cur), lba, count, buffer));
}

export fn disk_get_disk_count() -> i32 {
    i32 c = 0;
    for (u64 i = 0; i < DISK_MAX; i++) { if (present(i) != 0) { c = c + 1; } }
    return(c);
}

export fn disk_get_boot_device() -> i32 {
    for (u64 i = 0; i < DISK_MAX; i++) { if (present(i) != 0) { return((i32)i); } }
    return(-1);
}

export fn disk_get_model(u8 drive, u64 out) -> u64 {
    i32 i = (i32)drive - 0x80;
    if (i < 0) { mem_store_u8(out, 'U'); mem_store_u8(out+1,0); return(0); }
    if (i >= DISK_MAX) { mem_store_u8(out, 'U'); mem_store_u8(out+1,0); return(0); }
    store_str40(out, model_ptr((u64)i));
    return(0);
}
