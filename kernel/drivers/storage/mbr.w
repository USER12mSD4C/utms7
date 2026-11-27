sc.false

// MBR parser/manager in Wand.

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn disk_set_disk(i32 n) -> i32;
extern fn disk_read(u32 lba, u32 count, u64 buffer) -> i32;
extern fn disk_write(u32 lba, u32 count, u64 buffer) -> i32;

u8[512] mbr_sector;
// mbr_entry_t: 16 bytes in C ABI
u8[512] mbr_entries; // 32 entries * 16

i32 mbr_entry_count_state;

fn memset8(u64 dst, u8 v, u64 n) -> u64 { for(u64 i=0;i<n;i++){ mem_store_u8(dst+i,v); } return(0); }
fn memcpy8(u64 dst, u64 src, u64 n) -> u64 { for(u64 i=0;i<n;i++){ mem_store_u8(dst+i, mem_load_u8(src+i)); } return(0); }

export fn mbr_is_valid(u64 sector) -> i32 {
    if (mem_load_u8(sector+510) == 0x55) { if (mem_load_u8(sector+511) == 0xAA) { return(1); } }
    return(0);
}

export fn mbr_get_partition(u64 sector, u32 index, u64 out) -> i32 {
    if (index > 3) { return(-1); }
    if (mbr_is_valid(sector) == 0) { return(-1); }
    u64 p = sector + 446 + (u64)index * 16;
    mem_store_u8(out, mem_load_u8(p));
    mem_store_u8(out+1, mem_load_u8(p+4));
    mem_store_u32(out+4, mem_load_u32(p+8));
    mem_store_u32(out+8, mem_load_u32(p+12));
    return(0);
}

export fn mbr_get_partition_count(u64 sector) -> i32 {
    if (mbr_is_valid(sector) == 0) { return(0); }
    i32 count = 0;
    for (u32 i = 0; i < 4; i++) {
        u8 t = mem_load_u8(sector + 446 + (u64)i*16 + 4);
        if (t != 0) { count = count + 1; }
    }
    return(count);
}

fn mbr_read_sector(u8 drive, u32 lba, u64 buf) -> i32 {
    i32 dn = (i32)drive - 0x80;
    if (dn < 0) { return(-1); }
    if (dn >= 4) { return(-1); }
    disk_set_disk(dn);
    return(disk_read(lba, 1, buf));
}
fn mbr_write_sector(u8 drive, u32 lba, u64 buf) -> i32 {
    i32 dn = (i32)drive - 0x80;
    if (dn < 0) { return(-1); }
    if (dn >= 4) { return(-1); }
    disk_set_disk(dn);
    return(disk_write(lba, 1, buf));
}
fn lba_to_chs(u32 lba, u64 chs) -> u64 {
    u32 c = lba / (16 * 63);
    u32 h = (lba / 63) % 16;
    u32 s = (lba % 63) + 1;
    if (c > 1023) { c = 1023; }
    mem_store_u8(chs, (u8)h);
    mem_store_u8(chs+1, (u8)(((c>>8)&0x03) | (s&0x3F)));
    mem_store_u8(chs+2, (u8)(c&0xFF));
    return(0);
}

export fn mbr_detect(u8 drive) -> i32 {
    u64 sec = (u64)mbr_sector;
    if (mbr_read_sector(drive, 0, sec) != 0) { return(0); }
    if (mbr_is_valid(sec) == 0) { return(0); }
    for (u32 i=0; i<4; i++) { if (mem_load_u8(sec+446+(u64)i*16+4) == 0xEE) { return(0); } }
    return(1);
}

export fn mbr_create(u8 drive) -> i32 {
    u64 sec = (u64)mbr_sector;
    memset8(sec, 0, 512);
    mem_store_u8(sec+510, 0x55); mem_store_u8(sec+511, 0xAA);
    return(mbr_write_sector(drive, 0, sec));
}

fn ent_ptr(i32 i) -> u64 { return((u64)mbr_entries + (u64)i * 16); }

export fn mbr_read_partitions(u8 drive) -> i32 {
    u64 sec = (u64)mbr_sector;
    mbr_entry_count_state = 0;
    if (mbr_read_sector(drive, 0, sec) != 0) { return(-1); }
    if (mbr_is_valid(sec) == 0) { return(-1); }
    u32 ext_lba = 0;
    for (u32 i=0; i<4; i++) {
        u64 e = sec+446+(u64)i*16;
        u8 type = mem_load_u8(e+4);
        if (type == 0) { continue; }
        if (type == 0xEE) { continue; }
        u32 start = mem_load_u32(e+8);
        u32 size = mem_load_u32(e+12);
        if (type == 0x05) { ext_lba = start; continue; }
        if (type == 0x0F) { ext_lba = start; continue; }
        if (type == 0x85) { ext_lba = start; continue; }
        u64 out = ent_ptr(mbr_entry_count_state);
        mem_store_u8(out, mem_load_u8(e)); mem_store_u8(out+1, type);
        mem_store_u8(out+2,mem_load_u8(e+1)); mem_store_u8(out+3,mem_load_u8(e+2)); mem_store_u8(out+4,mem_load_u8(e+3));
        mem_store_u8(out+5,mem_load_u8(e+5)); mem_store_u8(out+6,mem_load_u8(e+6)); mem_store_u8(out+7,mem_load_u8(e+7));
        mem_store_u32(out+8, start); mem_store_u32(out+12, size);
        mbr_entry_count_state = mbr_entry_count_state + 1;
    }
    u32 cur = ext_lba;
    while (cur != 0) {
        if (mbr_entry_count_state >= 32) { break; }
        if (mbr_read_sector(drive, cur, sec) != 0) { break; }
        if (mem_load_u8(sec+510) != 0x55) { break; }
        if (mem_load_u8(sec+511) != 0xAA) { break; }
        u64 e0 = sec+446;
        u8 t0 = mem_load_u8(e0+4); u32 s0 = mem_load_u32(e0+8); u32 sz0 = mem_load_u32(e0+12);
        if (t0 != 0) { if (sz0 != 0) {
            u64 out = ent_ptr(mbr_entry_count_state);
            mem_store_u8(out,0); mem_store_u8(out+1,t0);
            mem_store_u8(out+2,0); mem_store_u8(out+3,0); mem_store_u8(out+4,0);
            mem_store_u8(out+5,0); mem_store_u8(out+6,0); mem_store_u8(out+7,0);
            mem_store_u32(out+8, cur+s0); mem_store_u32(out+12, sz0);
            mbr_entry_count_state = mbr_entry_count_state + 1;
        } }
        u64 e1 = sec+446+16;
        u8 t1 = mem_load_u8(e1+4); u32 s1 = mem_load_u32(e1+8);
        if (t1 == 0x05) { cur = ext_lba+s1; continue; }
        if (t1 == 0x0F) { cur = ext_lba+s1; continue; }
        if (t1 == 0x85) { cur = ext_lba+s1; continue; }
        break;
    }
    return(mbr_entry_count_state);
}

export fn mbr_get_entry(i32 index, u64 entry) -> i32 {
    if (index < 0) { return(-1); }
    if (index >= mbr_entry_count_state) { return(-1); }
    memcpy8(entry, ent_ptr(index), 16);
    return(0);
}

export fn mbr_add_partition(u8 drive, u64 start_lba, u64 size_lba, u8 type) -> i32 {
    u64 sec = (u64)mbr_sector;
    if (mbr_read_sector(drive, 0, sec) != 0) { return(-1); }
    i32 free = -1;
    for (i32 i=0; i<4; i++) { if (mem_load_u8(sec+446+(u64)i*16+4) == 0) { free = i; break; } }
    if (free < 0) { return(-1); }
    u64 e = sec+446+(u64)free*16;
    memset8(e, 0, 16);
    mem_store_u8(e, 0);
    lba_to_chs((u32)start_lba, e+1);
    mem_store_u8(e+4, type);
    lba_to_chs((u32)(start_lba+size_lba-1), e+5);
    mem_store_u32(e+8, (u32)start_lba);
    mem_store_u32(e+12, (u32)size_lba);
    mem_store_u8(sec+510, 0x55); mem_store_u8(sec+511, 0xAA);
    return(mbr_write_sector(drive, 0, sec));
}

export fn mbr_delete_partition(u8 drive, i32 index) -> i32 {
    u64 sec = (u64)mbr_sector;
    if (mbr_read_sector(drive, 0, sec) != 0) { return(-1); }
    if (index < 0) { return(-1); }
    if (index >= 4) { return(-1); }
    memset8(sec+446+(u64)index*16, 0, 16);
    mem_store_u8(sec+510, 0x55); mem_store_u8(sec+511, 0xAA);
    return(mbr_write_sector(drive, 0, sec));
}

export fn mbr_get_entry_count() -> i32 { return(mbr_entry_count_state); }
