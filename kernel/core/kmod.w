sc.false

// Kernel module loader - Wand implementation.
// Handles ELF .ko relocations/symbols and .wexp dispatch.
// Indirect module_init call goes through kmod_call_entry shim.

extern fn kmalloc(u64 size) -> u64;
extern fn kfree(u64 ptr) -> u64;
extern fn memset(u64 dst, i32 c, u64 n) -> u64;
extern fn memcpy(u64 dst, u64 src, u64 n) -> u64;
extern fn memcmp(u64 a, u64 b, u64 n) -> i32;
extern fn strcmp(u64 a, u64 b) -> i32;
extern fn strlen(u64 s) -> u32;
extern fn snprintf(u64 buf, u64 size, u64 fmt, u64 a1) -> i32;
extern fn print(u8* s) -> i32;
extern fn vfs_read_entire(u64 path, u64 data_out, u64 size_out) -> i32;
extern fn vfs_resolve_path(u64 path) -> u64;
extern fn vfs_readdir(u64 dir, u64 entries, u64 count_ptr) -> i32;
extern fn wexp_load(u8* path, u64 data, u32 size) -> i32;
extern fn kmod_call_entry(u64 entry) -> i32;

extern fn disk_read(u32 lba, u64 buffer) -> i32;
extern fn disk_write(u32 lba, u64 buffer) -> i32;
extern fn disk_set_disk(i32 n) -> i32;
extern fn disk_get_sectors(u8 drive) -> u64;
extern fn memory_used() -> u64;
extern fn memory_free() -> u64;
extern fn printnum(u64 n) -> i32;
extern fn printhex(u64 v) -> i32;
extern fn print_clear() -> i32;
extern fn print_setcolor(u8 fg, u8 bg) -> i32;
extern fn print_char(u8 c) -> i32;
extern fn vfs_write_entire(u64 path, u64 data, u32 size) -> i32;
extern fn vfs_mkdir(u64 path, u32 mode) -> i32;
extern fn vfs_exists(u64 path) -> i32;
extern fn vfs_isdir(u64 path) -> i32;
extern fn vfs_unlink(u64 path) -> i32;
extern fn vfs_rmdir(u64 path) -> i32;
extern fn strcpy(u64 dst, u64 src) -> u64;
extern fn strncpy(u64 dst, u64 src, u64 n) -> u64;
extern fn strncmp(u64 a, u64 b, u64 n) -> i32;
extern fn strchr(u64 s, i32 c) -> u64;
extern fn strrchr(u64 s, i32 c) -> u64;
extern fn strstr(u64 hay, u64 needle) -> u64;
extern fn strcat(u64 dst, u64 src) -> u64;
extern fn sprintf(u64 buf, u64 fmt, u64 a1, u64 a2, u64 a3) -> i32;

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

// loaded_module_t layout (must match include/module.h)
const MOD_NAME = 0;
const MOD_TEXT_BASE = 64;
const MOD_DATA_BASE = 72;
const MOD_RODATA_BASE = 80;
const MOD_BSS_BASE = 88;
const MOD_TEXT_SIZE = 96;
const MOD_DATA_SIZE = 100;
const MOD_RODATA_SIZE = 104;
const MOD_BSS_SIZE = 108;
const MOD_ENTRY = 112;
const MOD_SYMTAB_COUNT = 120;
const MOD_SYMTAB = 128;
const MOD_STRTAB = 136;
const MOD_NEXT = 144;
const MOD_SIZEOF = 152;

// ELF64 constants
const ELF_MAGIC = 0x464C457F;
const ET_REL = 1;
const SHT_PROGBITS = 1;
const SHT_SYMTAB = 2;
const SHT_STRTAB = 3;
const SHT_RELA = 4;
const SHT_NOBITS = 8;
const SHN_UNDEF = 0;
const R_X86_64_64 = 1;
const R_X86_64_PC32 = 2;
const R_X86_64_PLT32 = 4;

// ELF64 header offsets
const EH_IDENT = 0;
const EH_TYPE = 16;
const EH_MACHINE = 18;
const EH_SHOFF = 40;
const EH_SHENTSIZE = 58;
const EH_SHNUM = 60;
const EH_SHSTRNDX = 62;

// ELF64 section header offsets
const SH_NAME = 0;
const SH_TYPE = 4;
const SH_FLAGS = 8;
const SH_OFFSET = 24;
const SH_SIZE = 32;
const SH_LINK = 40;
const SH_ENTSIZE = 56;
const SH_SIZEOF = 64;

// ELF64 sym
const ST_NAME = 0;
const ST_INFO = 4;
const ST_SHNDX = 6;
const ST_VALUE = 8;
const ST_SIZEOF = 24;

// ELF64 rela
const RA_OFFSET = 0;
const RA_INFO = 8;
const RA_ADDEND = 16;
const RA_SIZEOF = 24;

// vfs
const VFS_DIR = 2;
const VFS_DIRENT_SIZEOF = 272;
const DE_NAME = 0;
const DE_TYPE = 256;

u64 g_module_list = 0;

fn kstreq(u64 a, u64 b) -> i32 {
    if (a == 0 || b == 0) { return(0); }
    u64 i = 0;
    while (1) {
        u8 ca = mem_load_u8(a + i);
        u8 cb = mem_load_u8(b + i);
        if (ca != cb) { return(0); }
        if (ca == 0) { return(1); }
        i = i + 1;
    }
    return(0);
}

fn ksym_addr(u64 name) -> u64 {
    // kernel symbol table - compare by string
    if (kstreq(name, "kmalloc") != 0) { return((u64)kmalloc); }
    if (kstreq(name, "kfree") != 0) { return((u64)kfree); }
    if (kstreq(name, "memory_used") != 0) { return((u64)memory_used); }
    if (kstreq(name, "memory_free") != 0) { return((u64)memory_free); }
    if (kstreq(name, "print") != 0) { return((u64)print); }
    if (kstreq(name, "printnum") != 0) { return((u64)printnum); }
    if (kstreq(name, "printhex") != 0) { return((u64)printhex); }
    if (kstreq(name, "print_clear") != 0) { return((u64)print_clear); }
    if (kstreq(name, "print_setcolor") != 0) { return((u64)print_setcolor); }
    if (kstreq(name, "print_char") != 0) { return((u64)print_char); }
    if (kstreq(name, "disk_read") != 0) { return((u64)disk_read); }
    if (kstreq(name, "disk_write") != 0) { return((u64)disk_write); }
    if (kstreq(name, "disk_set_disk") != 0) { return((u64)disk_set_disk); }
    if (kstreq(name, "disk_get_sectors") != 0) { return((u64)disk_get_sectors); }
    if (kstreq(name, "vfs_read_entire") != 0) { return((u64)vfs_read_entire); }
    if (kstreq(name, "vfs_write_entire") != 0) { return((u64)vfs_write_entire); }
    if (kstreq(name, "vfs_mkdir") != 0) { return((u64)vfs_mkdir); }
    if (kstreq(name, "vfs_exists") != 0) { return((u64)vfs_exists); }
    if (kstreq(name, "vfs_isdir") != 0) { return((u64)vfs_isdir); }
    if (kstreq(name, "vfs_readdir") != 0) { return((u64)vfs_readdir); }
    if (kstreq(name, "vfs_unlink") != 0) { return((u64)vfs_unlink); }
    if (kstreq(name, "vfs_rmdir") != 0) { return((u64)vfs_rmdir); }
    if (kstreq(name, "strcpy") != 0) { return((u64)strcpy); }
    if (kstreq(name, "strncpy") != 0) { return((u64)strncpy); }
    if (kstreq(name, "strcmp") != 0) { return((u64)strcmp); }
    if (kstreq(name, "strncmp") != 0) { return((u64)strncmp); }
    if (kstreq(name, "strlen") != 0) { return((u64)strlen); }
    if (kstreq(name, "strchr") != 0) { return((u64)strchr); }
    if (kstreq(name, "strrchr") != 0) { return((u64)strrchr); }
    if (kstreq(name, "strstr") != 0) { return((u64)strstr); }
    if (kstreq(name, "strcat") != 0) { return((u64)strcat); }
    if (kstreq(name, "memcpy") != 0) { return((u64)memcpy); }
    if (kstreq(name, "memset") != 0) { return((u64)memset); }
    if (kstreq(name, "memcmp") != 0) { return((u64)memcmp); }
    if (kstreq(name, "sprintf") != 0) { return((u64)sprintf); }
    if (kstreq(name, "snprintf") != 0) { return((u64)snprintf); }
    return(0);
}

fn resolve_symbol(u64 name) -> u64 {
    u64 addr = ksym_addr(name);
    if (addr != 0) { return(addr); }
    u64 mod = g_module_list;
    while (mod != 0) {
        u64 symtab = mem_load_u64(mod + MOD_SYMTAB);
        u64 strtab = mem_load_u64(mod + MOD_STRTAB);
        u32 count = mem_load_u32(mod + MOD_SYMTAB_COUNT);
        if (symtab != 0 && strtab != 0) {
            for (u32 i = 0; i < count; i++) {
                u64 sym = symtab + (u64)i * ST_SIZEOF;
                u16 shndx = mem_load_u16(sym + ST_SHNDX);
                if (shndx == SHN_UNDEF) { continue; }
                u32 sno = mem_load_u32(sym + ST_NAME);
                u64 sname = strtab + (u64)sno;
                if (kstreq(sname, name) != 0) {
                    u64 tbase = mem_load_u64(mod + MOD_TEXT_BASE);
                    u64 sval = mem_load_u64(sym + ST_VALUE);
                    return(tbase + sval);
                }
            }
        }
        mod = mem_load_u64(mod + MOD_NEXT);
    }
    return(0);
}

export fn kmod_resolve_symbol(u8* name) -> u64 {
    return(resolve_symbol((u64)name));
}

export fn module_list_head() -> u64 { return(g_module_list); }

export fn module_sym(u8* name, u8* modname) -> u64 {
    u64 m = g_module_list;
    while (m != 0) {
        if (modname == 0 || kstreq(m + MOD_NAME, (u64)modname) != 0) {
            u64 symtab = mem_load_u64(m + MOD_SYMTAB);
            u64 strtab = mem_load_u64(m + MOD_STRTAB);
            u32 count = mem_load_u32(m + MOD_SYMTAB_COUNT);
            if (symtab != 0 && strtab != 0) {
                for (u32 i = 0; i < count; i++) {
                    u64 sym = symtab + (u64)i * ST_SIZEOF;
                    if (mem_load_u16(sym + ST_SHNDX) == SHN_UNDEF) { continue; }
                    u32 sno = mem_load_u32(sym + ST_NAME);
                    if (kstreq(strtab + (u64)sno, (u64)name) != 0) {
                        return(mem_load_u64(m + MOD_TEXT_BASE) + mem_load_u64(sym + ST_VALUE));
                    }
                }
            }
            if (modname != 0) { return(0); }
        }
        m = mem_load_u64(m + MOD_NEXT);
    }
    return(0);
}

export fn module_unload(u8* name) -> i32 {
    if (name == 0) { return(-1); }
    return(-1);
}

export fn kmod_register_module(u64 mod) -> u64 {
    if (mod == 0) { return(0); }
    mem_store_u64(mod + MOD_NEXT, g_module_list);
    g_module_list = mod;
    return(0);
}

export fn module_load(u8* path) -> i32 {
    u64 outp = kmalloc(16);
    if (outp == 0) { return(-1); }
    mem_store_u64(outp, 0);
    mem_store_u32(outp + 8, 0);
    if (vfs_read_entire((u64)path, outp, outp + 8) != 0) { kfree(outp); return(-1); }
    u64 data = mem_load_u64(outp);
    u32 size = mem_load_u32(outp + 8);
    kfree(outp);
    if (data == 0 || size < 4) { if (data != 0) { kfree(data); } return(-1); }

    if (mem_load_u8(data) == 'P' && mem_load_u8(data+1) == '4' && mem_load_u8(data+2) == '6' && mem_load_u8(data+3) == 0) {
        i32 wr = wexp_load(path, data, size);
        kfree(data);
        return(wr);
    }

    if (mem_load_u32(data + EH_IDENT) != ELF_MAGIC) { kfree(data); return(-1); }
    u16 etype = mem_load_u16(data + EH_TYPE);
    if (etype != ET_REL) { kfree(data); return(-1); }

    u64 shoff = mem_load_u64(data + EH_SHOFF);
    u16 shentsize = mem_load_u16(data + EH_SHENTSIZE);
    u16 shnum = mem_load_u16(data + EH_SHNUM);
    u16 shstrndx = mem_load_u16(data + EH_SHSTRNDX);
    if (shoff == 0 || shnum == 0) { kfree(data); return(-1); }
    if ((u64)shstrndx >= (u64)shnum) { kfree(data); return(-1); }

    u64 shdrs = data + shoff;
    u64 shstr_sh = shdrs + (u64)shstrndx * (u64)shentsize;
    u64 shstr_off = mem_load_u64(shstr_sh + SH_OFFSET);
    u64 shstrtab = data + shstr_off;

    u64 text_base = 0; u32 text_size = 0;
    u64 data_base = 0; u32 data_size = 0;
    u64 bss_base = 0; u32 bss_size = 0;
    u64 rodata_base = 0; u32 rodata_size = 0;
    u64 pcidrv_base = 0; u32 pcidrv_size = 0;

    for (u16 i = 0; i < shnum; i++) {
        u64 sh = shdrs + (u64)i * (u64)shentsize;
        u32 sname_off = mem_load_u32(sh + SH_NAME);
        u64 sname = shstrtab + (u64)sname_off;
        u32 stype = mem_load_u32(sh + SH_TYPE);
        u64 soff = mem_load_u64(sh + SH_OFFSET);
        u64 ssz = mem_load_u64(sh + SH_SIZE);

        if (kstreq(sname, ".text") != 0) {
            text_size = (u32)ssz;
            text_base = kmalloc(ssz);
            if (text_base == 0) { kfree(data); return(-1); }
            memcpy(text_base, data + soff, ssz);
        } else if (kstreq(sname, ".data") != 0) {
            data_size = (u32)ssz;
            data_base = kmalloc(ssz);
            if (data_base == 0) { if (text_base!=0) { kfree(text_base); } kfree(data); return(-1); }
            memcpy(data_base, data + soff, ssz);
        } else if (stype == SHT_NOBITS && kstreq(sname, ".bss") != 0) {
            bss_size = (u32)ssz;
            bss_base = kmalloc(ssz);
            if (bss_base == 0) { if (data_base!=0) { kfree(data_base); } if (text_base!=0) { kfree(text_base); } kfree(data); return(-1); }
            memset(bss_base, 0, ssz);
        } else if (kstreq(sname, ".rodata") != 0) {
            rodata_size = (u32)ssz;
            rodata_base = kmalloc(ssz);
            if (rodata_base == 0) { if (bss_base!=0){kfree(bss_base);} if (data_base!=0){kfree(data_base);} if (text_base!=0){kfree(text_base);} kfree(data); return(-1); }
            memcpy(rodata_base, data + soff, ssz);
        } else if (kstreq(sname, ".pci_drivers") != 0) {
            pcidrv_size = (u32)ssz;
            pcidrv_base = kmalloc(ssz);
            if (pcidrv_base == 0) { if (rodata_base!=0){kfree(rodata_base);} if (bss_base!=0){kfree(bss_base);} if (data_base!=0){kfree(data_base);} if (text_base!=0){kfree(text_base);} kfree(data); return(-1); }
            memcpy(pcidrv_base, data + soff, ssz);
        }
    }

    if (text_base == 0) { kfree(data); return(-1); }

    u64 mod = kmalloc(MOD_SIZEOF);
    if (mod == 0) { kfree(text_base); if (data_base!=0){kfree(data_base);} if (bss_base!=0){kfree(bss_base);} kfree(data); return(-1); }
    memset(mod, 0, MOD_SIZEOF);
    for (u32 ni=0; ni<63; ni++) { u8 c=mem_load_u8((u64)path+ni); mem_store_u8(mod+MOD_NAME+ni,c); if (c==0) { break; } }
    mem_store_u64(mod + MOD_TEXT_BASE, text_base);
    mem_store_u64(mod + MOD_DATA_BASE, data_base);
    mem_store_u64(mod + MOD_BSS_BASE, bss_base);
    mem_store_u64(mod + MOD_RODATA_BASE, rodata_base);
    mem_store_u32(mod + MOD_TEXT_SIZE, text_size);
    mem_store_u32(mod + MOD_DATA_SIZE, data_size);
    mem_store_u32(mod + MOD_BSS_SIZE, bss_size);
    mem_store_u32(mod + MOD_RODATA_SIZE, rodata_size);

    u64 symtab = 0;
    u64 strtab = 0;
    u32 sym_count = 0;
    for (u16 i2 = 0; i2 < shnum; i2++) {
        u64 sh2 = shdrs + (u64)i2 * (u64)shentsize;
        u32 st2 = mem_load_u32(sh2 + SH_TYPE);
        if (st2 == SHT_SYMTAB) {
            u64 ssz2 = mem_load_u64(sh2 + SH_SIZE);
            u64 soff2 = mem_load_u64(sh2 + SH_OFFSET);
            u32 lnk = mem_load_u32(sh2 + SH_LINK);
            sym_count = (u32)(ssz2 / ST_SIZEOF);
            symtab = kmalloc(ssz2);
            if (symtab == 0) { break; }
            memcpy(symtab, data + soff2, ssz2);
            u64 lsh = shdrs + (u64)lnk * (u64)shentsize;
            u64 lsoff = mem_load_u64(lsh + SH_OFFSET);
            u64 lssz = mem_load_u64(lsh + SH_SIZE);
            strtab = kmalloc(lssz);
            if (strtab != 0) { memcpy(strtab, data + lsoff, lssz); }
            break;
        }
    }
    mem_store_u64(mod + MOD_SYMTAB, symtab);
    mem_store_u64(mod + MOD_STRTAB, strtab);
    mem_store_u32(mod + MOD_SYMTAB_COUNT, sym_count);

    mem_store_u64(mod + MOD_NEXT, g_module_list);
    g_module_list = mod;

    // relocations - also handle .data/.bss/.rodata section bases
    for (u16 i3 = 0; i3 < shnum; i3++) {
        u64 sh3 = shdrs + (u64)i3 * (u64)shentsize;
        if (mem_load_u32(sh3 + SH_TYPE) != SHT_RELA) { continue; }
        u32 target_shndx = mem_load_u32(sh3 + SH_INFO);
        u64 target_sh = shdrs + (u64)target_shndx * (u64)shentsize;
        u32 target_name_off = mem_load_u32(target_sh + SH_NAME);
        u64 target_name = shstrtab + (u64)target_name_off;
        u64 target_base = text_base;
        if (kstreq(target_name, ".data") != 0) { target_base = data_base; }
        else if (kstreq(target_name, ".bss") != 0) { target_base = bss_base; }
        else if (kstreq(target_name, ".rodata") != 0) { target_base = mem_load_u64(mod+MOD_RODATA_BASE); if (target_base==0) { target_base=text_base; } }
        else if (kstreq(target_name, ".pci_drivers") != 0) { target_base = pcidrv_base; }
        if (target_base == 0) { target_base = text_base; }
        u64 r_off = mem_load_u64(sh3 + SH_OFFSET);
        u64 r_sz = mem_load_u64(sh3 + SH_SIZE);
        u32 rcnt = (u32)(r_sz / RA_SIZEOF);
        for (u32 r = 0; r < rcnt; r++) {
            u64 re = data + r_off + (u64)r * RA_SIZEOF;
            u64 roff = mem_load_u64(re + RA_OFFSET);
            u64 rinfo = mem_load_u64(re + RA_INFO);
            i64 radd = (i64)mem_load_u64(re + RA_ADDEND);
            u32 sym_idx = (u32)(rinfo >> 32);
            u32 rtype = (u32)(rinfo & 0xFFFFFFFF);
            u64 sym_addr = 0;
            if (sym_idx != 0 && symtab != 0 && strtab != 0) {
                u64 se = symtab + (u64)sym_idx * ST_SIZEOF;
                u32 snm = mem_load_u32(se + ST_NAME);
                u16 ssh = mem_load_u16(se + ST_SHNDX);
                u64 sval = mem_load_u64(se + ST_VALUE);
                if (ssh != SHN_UNDEF) {
                    // resolve to section base
                    u64 sb = 0;
                    if (ssh < shnum) {
                        u64 sshdr = shdrs + (u64)ssh * (u64)shentsize;
                        u32 shn = mem_load_u32(sshdr+SH_NAME);
                        u64 shnm = shstrtab + (u64)shn;
                        if (kstreq(shnm,".text")!=0) { sb=text_base; }
                        else if (kstreq(shnm,".data")!=0) { sb=data_base; }
                        else if (kstreq(shnm,".bss")!=0) { sb=bss_base; }
                        else if (kstreq(shnm,".rodata")!=0) { sb=mem_load_u64(mod+MOD_RODATA_BASE); if(sb==0){sb=text_base;} }
                        else if (kstreq(shnm,".pci_drivers")!=0) { sb=pcidrv_base; }
                        else { sb=text_base; }
                    }
                    sym_addr = sb + sval;
                } else {
                    sym_addr = resolve_symbol(strtab + (u64)snm);
                }
            }
            u64 tgt = target_base + roff;
            if (rtype == R_X86_64_64) {
                mem_store_u64(tgt, sym_addr + (u64)radd);
            } else if (rtype == R_X86_64_PC32 || rtype == R_X86_64_PLT32) {
                i64 val = (i64)sym_addr + radd - (i64)tgt;
                mem_store_u32(tgt, (u32)val);
            } else if (rtype == 10 || rtype == 11) { // R_X86_64_32/32S
                mem_store_u32(tgt, (u32)(sym_addr + (u64)radd));
            }
        }
    }

    // find module_init
    if (symtab != 0 && strtab != 0) {
        for (u32 si = 0; si < sym_count; si++) {
            u64 se2 = symtab + (u64)si * ST_SIZEOF;
            u32 snm2 = mem_load_u32(se2 + ST_NAME);
            u64 sname2 = strtab + (u64)snm2;
            if (kstreq(sname2, "module_init") != 0 || kstreq(sname2, "init_module") != 0) {
                u64 sval2 = mem_load_u64(se2 + ST_VALUE);
                mem_store_u64(mod + MOD_ENTRY, text_base + sval2);
                break;
            }
        }
    }

    kfree(data);
    return(0);
}

export fn kmod_load_all() -> i32 {
    print("\nKmod: scanning /modules/\n");
    u64 dir = vfs_resolve_path("/modules");
    if (dir == 0) { print("  No /modules/ directory found\n"); return(-1); }
    if (mem_load_u32(dir + 256) != VFS_DIR) { print("  No /modules/ directory found\n"); return(-1); }

    u64 entries = kmalloc(64 * VFS_DIRENT_SIZEOF);
    if (entries == 0) { return(-1); }
    memset(entries, 0, 64 * VFS_DIRENT_SIZEOF);
    u64 countp = kmalloc(4);
    if (countp == 0) { kfree(entries); return(-1); }
    mem_store_u32(countp, 64);
    if (vfs_readdir(dir, entries, countp) != 0) {
        kfree(countp);
        kfree(entries);
        print("  Cannot read /modules/\n");
        return(-1);
    }
    u32 count = mem_load_u32(countp);
    kfree(countp);

    for (u32 i = 0; i < count; i++) {
        u64 ent = entries + (u64)i * VFS_DIRENT_SIZEOF;
        u32 dtype = mem_load_u32(ent + DE_TYPE);
        if (dtype == VFS_DIR) { continue; }
        u64 name = ent + DE_NAME;
        u32 nlen = strlen(name);
        i32 is_ko = 0;
        i32 is_wexp = 0;
        if (nlen > 3) {
            if (kstreq(name + (u64)nlen - 3, ".ko") != 0) { is_ko = 1; }
        }
        if (nlen > 5) {
            if (kstreq(name + (u64)nlen - 5, ".wexp") != 0) { is_wexp = 1; }
        }
        if (is_ko != 0 || is_wexp != 0) {
            u64 pbuf = kmalloc(256);
            if (pbuf == 0) { continue; }
            snprintf(pbuf, 256, "/modules/%s", name);
            module_load((u8*)pbuf);
            kfree(pbuf);
        }
    }
    kfree(entries);

    u64 m = g_module_list;
    while (m != 0) {
        u64 entry = mem_load_u64(m + MOD_ENTRY);
        if (entry != 0) { kmod_call_entry(entry); }
        m = mem_load_u64(m + MOD_NEXT);
    }
    return(0);
}
