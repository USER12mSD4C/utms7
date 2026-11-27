sc.false

// GPT header validation and basic entry read helpers in Wand.
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

fn gpt_is_valid(u64 sector) -> i32 {
    if (mem_load_u8(sector) != 'E') { return(0); }
    if (mem_load_u8(sector+1) != 'F') { return(0); }
    if (mem_load_u8(sector+2) != 'I') { return(0); }
    if (mem_load_u8(sector+3) != ' ') { return(0); }
    if (mem_load_u8(sector+4) != 'P') { return(0); }
    if (mem_load_u8(sector+5) != 'A') { return(0); }
    if (mem_load_u8(sector+6) != 'R') { return(0); }
    if (mem_load_u8(sector+7) != 'T') { return(0); }
    return(1);
}

fn gpt_header_num_entries(u64 sector) -> u32 { return(mem_load_u32(sector+80)); }
fn gpt_header_entry_size(u64 sector) -> u32 { return(mem_load_u32(sector+84)); }
fn gpt_header_entries_lba(u64 sector) -> u64 { return(mem_load_u64(sector+72)); }
