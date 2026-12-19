sc.false

// UTMS7 ext4 filesystem - pure Wand implementation.
//
// This file owns everything: the vfs_fs_ops table (built at runtime), the
// VFS node access (through the vfs_node_t ABI offsets) and the ext4 on-disk
// logic. No C shim.
//
// Mount state lives in a section because wand2c currently drops stores to
// plain globals when the reader is a called function (reported upstream).
//
// vfs_node_t field offsets mirror kernel/core/vfs.h (x86_64):
//   name[256] 0, type 256, mode 260, size 264, capacity 272, data 280,
//   symlink[256] 288, parent 544, children 552, next 560, fs 568,
//   private 576, fs_data 584, refcount 592, block_ops 600,
//   dir_offset 608, data_external 616. sizeof = 624 (verified against gcc).

const VFS_FILE = 1;
const VFS_DIR = 2;
const VFS_SYMLINK = 3;
const VFS_BLOCK_DEVICE = 4;

const VN_TYPE = 256;
const VN_MODE = 260;
const VN_SIZE = 264;
const VN_PARENT = 544;
const VN_FS = 568;
const VN_FS_DATA = 584;

// vfs_dirent_t: name[256], u32 type, u64 size -> sizeof 272
const VDE_TYPE = 256;
const VDE_SIZE = 264;
const VDE_SIZEOF = 272;

// vfs_fs_ops_t slots (26 u64 fields, 208 bytes)
const OPS_NAME = 0;
const OPS_MOUNT = 8;
const OPS_UNMOUNT = 16;
const OPS_LOOKUP = 24;
const OPS_READLINK = 72;
const OPS_READ = 80;
const OPS_WRITE = 88;
const OPS_READDIR = 96;
const OPS_STAT = 104;
const OPS_TRUNCATE = 120;
const OPS_CREATE = 32;
const OPS_MKDIR = 40;
const OPS_UNLINK = 48;
const OPS_RMDIR = 56;
const OPS_RENAME = 112;

const EXT4_MAGIC = 0xEF53;
const EXT4_EXT_MAGIC = 0xF30A;
const EXT4_ROOT_INO = 2;

// Superblock byte offsets relative to byte 1024.
const SB_FIRST_DATA_BLOCK = 20;
const SB_LOG_BLOCK_SIZE = 24;
const SB_BLOCKS_PER_GROUP = 32;
const SB_INODES_PER_GROUP = 40;
const SB_MAGIC = 56;
const SB_INODE_SIZE = 88;
const SB_DESC_SIZE = 254;

// Superblock fields used by the write path.
const SB_FREE_BLOCKS_LO = 12;
const SB_FREE_INODES = 16;
const SB_BLOCKS_COUNT_LO = 4;
const SB_FEATURE_INCOMPAT = 96;
const SB_FEATURE_RO_COMPAT = 100;
const SB_UUID = 104;
const SB_CHECKSUM_SEED = 624;
const SB_CHECKSUM = 1020;

const RO_METADATA_CSUM = 0x400;
const INCOMPAT_64BIT = 0x80;
const INCOMPAT_CSUM_SEED = 0x2000;

// Inode byte offsets.
const IN_MODE = 0;
const IN_SIZE_LO = 4;
const IN_BLOCKS_LO = 28;
const IN_BLOCK = 40;
const IN_SIZE_HIGH = 108;

// Extent tree.
const EXT_ENTRIES = 2;
const EXT_DEPTH = 6;
const EXT_FIRST = 12;

// Directory entry.
const DE_RECLEN = 4;
const DE_NAMELEN = 6;
const DE_TYPE = 7;
const DE_NAME = 8;

const S_IFMT = 0xF000;
const S_IFDIR = 0x4000;
const S_IFLNK = 0xA000;

const ENOENT = 2;
const EIO = 5;
const EINVAL = 22;
const EISDIR = 21;
const ENOSPC = 28;
const EEXIST = 17;
const ENOTEMPTY = 39;
const EXDEV = 18;

const EXT4_INDEX_FL = 0x1000;
const FT_REG = 1;
const FT_DIR = 2;
const FT_SYMLINK = 7;

extern fn sched_realtime_ms() -> u64;
fn now_sec() -> u32 { return((u32)(sched_realtime_ms() / 1000)); }
extern fn vfs_resolve_path(u64 path) -> u64;
extern fn vfs_read(u64 node, u64 buf, u64 size, u64 offset) -> i32;
extern fn vfs_write(u64 node, u64 buf, u64 size, u64 offset) -> i32;
extern fn vfs_create_node(u64 name, u32 type) -> u64;
extern fn vfs_register_fs(u64 ops) -> i32;
extern fn memcpy(u64 d, u64 s, u64 n) -> u64;
extern fn memset(u64 p, i32 c, u64 n) -> u64;
extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

// Scalar mount state. Kept in a section: stores to plain globals are
// currently eliminated across calls by wand2c.
sect.ext4
u64 dev = 0;
u32 bsz = 1024;
u32 ipg = 0;
u32 bpg = 0;
u32 isz = 128;
u32 dsz = 32;
u32 fdb = 0;
u32 mounted = 0;
u32 feat_in = 0;
u32 feat_ro = 0;
u32 csum_seed = 0;
u32 crc_ready = 0;
u32 groups = 0;
u32 total_blocks = 0;
EOS

u8[1024] sbuf;
u8[4096] mbuf;
u8[4096] dbuf;
u8[1024] ibuf;
u8[4096] dirbuf;
u8[4096] gdbuf;
u8[4096] bbuf;
u32[256] crctab;
u64[26] ops;

fn rd_u8(u64 base, u64 off) -> u8 { return(mem_load_u8(base + off)); }
fn rd_u16(u64 base, u64 off) -> u16 { return(mem_load_u16(base + off)); }
fn rd_u32(u64 base, u64 off) -> u32 { return(mem_load_u32(base + off)); }

fn node_type(u64 n) -> u32 { return(mem_load_u32(n + VN_TYPE)); }
fn node_set_mode(u64 n, u32 v) -> u64 { return(mem_store_u32(n + VN_MODE, v)); }
fn node_set_size(u64 n, u64 v) -> u64 { return(mem_store_u64(n + VN_SIZE, v)); }
fn node_fs_data(u64 n) -> u64 { return(mem_load_u64(n + VN_FS_DATA)); }
fn node_fs(u64 n) -> u64 { return(mem_load_u64(n + VN_FS)); }
fn node_set_fs_data(u64 n, u64 v) -> u64 { return(mem_store_u64(n + VN_FS_DATA, v)); }
fn node_set_fs(u64 n, u64 fs) -> u64 { return(mem_store_u64(n + VN_FS, fs)); }
fn node_set_parent(u64 n, u64 p) -> u64 { return(mem_store_u64(n + VN_PARENT, p)); }

fn inode_file_size(u64 in_ptr) -> u64 {
    u64 lo = (u64)rd_u32(in_ptr, IN_SIZE_LO);
    u64 hi = (u64)rd_u32(in_ptr, IN_SIZE_HIGH);
    return(lo | (hi << 32));
}

fn read_block(u64 block, u64 buf) -> i32 {
    i32 r = vfs_read(ext4:dev, buf, (u64)ext4:bsz, block * (u64)ext4:bsz);
    if (r != (i32)ext4:bsz) { return(-EIO); }
    return(0);
}

fn read_inode(u32 ino, u64 ib) -> i32 {
    if (ino == 0 || ext4:mounted == 0) { return(-EINVAL); }
    u32 group = (ino - 1) / ext4:ipg;
    u32 index = (ino - 1) % ext4:ipg;
    u32 gd_block = ext4:fdb + 1 + (group * ext4:dsz) / ext4:bsz;
    u32 gd_off = (group * ext4:dsz) % ext4:bsz;
    if (read_block((u64)gd_block, (u64)mbuf) != 0) { return(-EIO); }
    u64 itable = (u64)rd_u32((u64)mbuf, (u64)gd_off + 8);
    if (ext4:dsz > 32) {
        u64 hi = (u64)rd_u32((u64)mbuf, (u64)gd_off + 0x28);
        itable = itable | (hi << 32);
    }
    if (itable == 0) { return(-EIO); }
    u32 byte_off = index * ext4:isz;
    u64 blk = itable + (u64)(byte_off / ext4:bsz);
    u32 off = byte_off % ext4:bsz;
    if (read_block(blk, (u64)mbuf) != 0) { return(-EIO); }
    memcpy(ib, (u64)mbuf + (u64)off, (u64)ext4:isz);
    return(0);
}

// Map a logical file block through the inode's extent tree.
// Returns the physical block or 0 for a hole/unwritten extent.
fn extent_map(u64 in_ptr, u32 iblock) -> u64 {
    u64 hdr = in_ptr + (u64)IN_BLOCK;
    u32 level = 0;
    while (level < 6) {
        if (rd_u16(hdr, 0) != (u16)EXT4_EXT_MAGIC) { return(0); }
        u16 entries = rd_u16(hdr, EXT_ENTRIES);
        u16 depth = rd_u16(hdr, EXT_DEPTH);
        u64 first = hdr + (u64)EXT_FIRST;
        if (depth == 0) {
            u16 i = 0;
            while (i < entries) {
                u64 e = first + (u64)i * 12;
                u32 eb = rd_u32(e, 0);
                u16 elen = rd_u16(e, 4);
                u16 hi = rd_u16(e, 6);
                u32 lo = rd_u32(e, 8);
                u32 real_len = (u32)elen & 0x7FFF;
                if ((u32)iblock >= eb && (u32)iblock < eb + real_len) {
                    if ((u32)elen > 0x8000) { return(0); }
                    return((((u64)hi << 32) | (u64)lo) + (u64)(iblock - eb));
                }
                i = i + 1;
            }
            return(0);
        }
        u64 child = 0;
        u16 i = 0;
        while (i < entries) {
            u64 e = first + (u64)i * 12;
            u32 eb = rd_u32(e, 0);
            u32 next = 0xFFFFFFFF;
            if ((u32)i + 1 < (u32)entries) { next = rd_u32(e + 12, 0); }
            if ((u32)iblock >= eb && (u32)iblock < next) {
                child = (u64)rd_u32(e, 4) | ((u64)rd_u16(e, 8) << 32);
                break;
            }
            i = i + 1;
        }
        if (child == 0) { return(0); }
        if (read_block(child, (u64)mbuf) != 0) { return(0); }
        hdr = (u64)mbuf;
        level = level + 1;
    }
    return(0);
}

fn name_eq(u64 ent_name, u64 name, u32 nlen) -> i32 {
    u32 i = 0;
    while (i < nlen) {
        if (rd_u8(ent_name, (u64)i) != rd_u8(name, (u64)i)) { return(1); }
        i = i + 1;
    }
    if (rd_u8(name, (u64)nlen) != 0) { return(1); }
    return(0);
}

fn dir_find(u32 dir_ino, u64 name, u32* out_ino*o) -> i32 {
    if (read_inode(dir_ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    u64 blocks = (fsize + (u64)ext4:bsz - 1) / (u64)ext4:bsz;
    u64 b = 0;
    while (b < blocks) {
        u64 phys = extent_map((u64)ibuf, (u32)b);
        if (phys != 0) {
            if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
            u32 off = 0;
            while (off + 8 <= ext4:bsz) {
                u32 ino = rd_u32((u64)dirbuf, (u64)off);
                u16 rec = rd_u16((u64)dirbuf, (u64)off + DE_RECLEN);
                u8 nlen = rd_u8((u64)dirbuf, (u64)off + DE_NAMELEN);
                if (rec < 8 || off + (u32)rec > ext4:bsz) { break; }
                if (ino != 0 && nlen > 0 && (u32)nlen + 8 <= (u32)rec) {
                    if (name_eq((u64)dirbuf + (u64)off + DE_NAME, name, (u32)nlen) == 0) {
                        out_ino[0] = ino;
                        return(0);
                    }
                }
                off = off + (u32)rec;
            }
        }
        b = b + 1;
    }
    return(-ENOENT);
}

fn ino_type(u16 mode) -> u32 {
    u32 m = (u32)mode & (u32)S_IFMT;
    if (m == (u32)S_IFDIR) { return(VFS_DIR); }
    if (m == (u32)S_IFLNK) { return(VFS_SYMLINK); }
    return(VFS_FILE);
}

fn make_node(u64 parent, u64 name, u32 ino) -> u64 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(0); }
    u16 mode = rd_u16((u64)ibuf, IN_MODE);
    u32 typ = ino_type(mode);
    u64 node = vfs_create_node(name, typ);
    if (node == 0) { return(0); }
    node_set_mode(node, (u32)mode);
    node_set_size(node, inode_file_size((u64)ibuf));
    node_set_fs_data(node, (u64)ino);
    node_set_fs(node, (u64)ops);
    if (parent != 0) { node_set_parent(node, parent); }
    return(node);
}

fn file_read(u32 ino, u64 buf, u64 size, u64 off) -> i32 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    if (off >= fsize) { return(0); }
    if (off + size > fsize) { size = fsize - off; }
    u64 done = 0;
    while (done < size) {
        u64 pos = off + done;
        u32 iblock = (u32)(pos / (u64)ext4:bsz);
        u32 boff = (u32)(pos % (u64)ext4:bsz);
        u32 chunk = ext4:bsz - boff;
        if ((u64)chunk > size - done) { chunk = (u32)(size - done); }
        u64 phys = extent_map((u64)ibuf, iblock);
        if (phys == 0) {
            memset(buf + done, 0, (u64)chunk);
        } else {
            if (read_block(phys, (u64)dbuf) != 0) { return(-EIO); }
            memcpy(buf + done, (u64)dbuf + (u64)boff, (u64)chunk);
        }
        done = done + (u64)chunk;
    }
    return((i32)done);
}

fn link_read(u32 ino, u64 buf, u32 size) -> i32 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    u32 n = (u32)fsize;
    if (n >= size) { n = size - 1; }
    u32 blocks = rd_u32((u64)ibuf, IN_BLOCKS_LO);
    if (fsize < 60 && blocks == 0) {
        u32 i = 0;
        while (i < n) {
            mem_store_u8(buf + (u64)i, rd_u8((u64)ibuf, (u64)IN_BLOCK + (u64)i));
            i = i + 1;
        }
    } else {
        i32 r = file_read(ino, buf, (u64)n, 0);
        if (r < 0) { return(r); }
    }
    mem_store_u8(buf + (u64)n, 0);
    return((i32)n);
}

// -- write support ---------------------------------------------------------

fn has_csum() -> i32 {
    if ((ext4:feat_ro & (u32)RO_METADATA_CSUM) != 0) { return(1); }
    return(0);
}

fn crc_init() -> u64 {
    if (ext4:crc_ready != 0) { return(0); }
    u32 i = 0;
    while (i < 256) {
        u32 c = i;
        u32 k = 0;
        while (k < 8) {
            if ((c & 1) != 0) { c = (c >> 1) ^ 0x82F63B78; }
            else { c = c >> 1; }
            k = k + 1;
        }
        mem_store_u32((u64)crctab + (u64)i * 4, c);
        i = i + 1;
    }
    ext4:crc_ready = 1;
    return(0);
}

// Raw reflected CRC32C (no final inversion), matching ext4_chksum().
fn crc32c(u32 seed, u64 ptr, u64 len) -> u32 {
    crc_init();
    u32 c = seed;
    u64 i = 0;
    while (i < len) {
        u8 b = mem_load_u8(ptr + i);
        u32 idx = (c ^ (u32)b) & 0xFF;
        c = mem_load_u32((u64)crctab + (u64)idx * 4) ^ (c >> 8);
        i = i + 1;
    }
    return(c);
}

fn inode_csum(u32 ino, u64 raw) -> u32 {
    u32 seed = ext4:csum_seed;
    seed = crc32c(seed, ino*adr, 4);
    u32 gen = rd_u32(raw, 100);
    seed = crc32c(seed, gen*adr, 4);
    u16 zero = 0;
    u32 c = crc32c(seed, raw, 124);
    c = crc32c(c, zero*adr, 2);
    c = crc32c(c, raw + 126, 2);
    if (ext4:isz > 128) {
        u16 extra = rd_u16(raw, 128);
        c = crc32c(c, raw + 128, 2);
        u32 off = 130;
        if (extra >= 4) {
            c = crc32c(c, zero*adr, 2);
            off = 132;
        }
        c = crc32c(c, raw + (u64)off, (u64)ext4:isz - (u64)off);
    }
    return(c);
}

fn write_block(u64 block, u64 buf) -> i32 {
    i32 r = vfs_write(ext4:dev, buf, (u64)ext4:bsz, block * (u64)ext4:bsz);
    if (r != (i32)ext4:bsz) { return(-EIO); }
    return(0);
}

fn write_sb() -> i32 {
    if (has_csum() != 0) {
        mem_store_u32((u64)sbuf + (u64)SB_CHECKSUM, crc32c(0xFFFFFFFF, (u64)sbuf, (u64)SB_CHECKSUM));
    }
    i32 r = vfs_write(ext4:dev, (u64)sbuf, 1024, 1024);
    if (r != 1024) { return(-EIO); }
    return(0);
}

// bg_checksum is at descriptor offset 30; the checksum covers the first 30
// bytes, a zeroed checksum field, then the rest of the descriptor.
fn gd_csum(u32 group, u64 gd) -> u16 {
    u32 le_group = group;
    u16 zero = 0;
    u32 c = crc32c(ext4:csum_seed, le_group*adr, 4);
    c = crc32c(c, gd, 30);
    c = crc32c(c, zero*adr, 2);
    if (ext4:dsz > 32) { c = crc32c(c, gd + 32, (u64)ext4:dsz - 32); }
    return((u16)(c & 0xFFFF));
}

fn write_gd_block(u64 gd_blk, u32 gd_off, u32 group) -> i32 {
    if (has_csum() != 0) {
        mem_store_u16((u64)gdbuf + (u64)gd_off + 30, gd_csum(group, (u64)gdbuf + (u64)gd_off));
    }
    return(write_block(gd_blk, (u64)gdbuf));
}

fn write_inode(u32 ino, u64 raw) -> i32 {
    if (has_csum() != 0) {
        u32 c = inode_csum(ino, raw);
        mem_store_u16(raw + 124, (u16)(c & 0xFFFF));
        if (ext4:isz > 128) {
            u16 extra = rd_u16(raw, 128);
            if (extra >= 4) { mem_store_u16(raw + 130, (u16)(c >> 16)); }
        }
    }
    u32 group = (ino - 1) / ext4:ipg;
    u32 index = (ino - 1) % ext4:ipg;
    u32 gd_block = ext4:fdb + 1 + (group * ext4:dsz) / ext4:bsz;
    u32 gd_off = (group * ext4:dsz) % ext4:bsz;
    if (read_block((u64)gd_block, (u64)mbuf) != 0) { return(-EIO); }
    u64 itable = (u64)rd_u32((u64)mbuf, (u64)gd_off + 8);
    if (ext4:dsz > 32) { itable = itable | ((u64)rd_u32((u64)mbuf, (u64)gd_off + 0x28) << 32); }
    if (itable == 0) { return(-EIO); }
    u32 byte_off = index * ext4:isz;
    u64 blk = itable + (u64)(byte_off / ext4:bsz);
    u32 off = byte_off % ext4:bsz;
    if (read_block(blk, (u64)mbuf) != 0) { return(-EIO); }
    memcpy((u64)mbuf + (u64)off, raw, (u64)ext4:isz);
    return(write_block(blk, (u64)mbuf));
}

// Update one block-bitmap bit and all dependent counters/checksums.
fn bitmap_update(u32 g, u32 bit, u32 set) -> i32 {
    u64 gd_blk = (u64)ext4:fdb + 1 + ((u64)g * (u64)ext4:dsz) / (u64)ext4:bsz;
    u32 gd_off = (u32)(((u64)g * (u64)ext4:dsz) % (u64)ext4:bsz);
    if (read_block(gd_blk, (u64)gdbuf) != 0) { return(-EIO); }
    u64 bmap = (u64)rd_u32((u64)gdbuf, (u64)gd_off);
    if (ext4:dsz >= 64) { bmap = bmap | ((u64)rd_u32((u64)gdbuf, (u64)gd_off + 0x20) << 32); }
    if (read_block(bmap, (u64)bbuf) != 0) { return(-EIO); }
    u64 byp = (u64)bbuf + (u64)(bit >> 3);
    u8 byte = mem_load_u8(byp);
    u8 mask = (u8)(1 << (bit & 7));
    if (set != 0) { byte = byte | mask; } else { byte = byte & (u8)(~mask); }
    mem_store_u8(byp, byte);
    if (has_csum() != 0) {
        u32 bc = crc32c(ext4:csum_seed, (u64)bbuf, (u64)ext4:bpg / 8);
        mem_store_u16((u64)gdbuf + (u64)gd_off + 24, (u16)(bc & 0xFFFF));
        if (ext4:dsz >= 58) { mem_store_u16((u64)gdbuf + (u64)gd_off + 56, (u16)(bc >> 16)); }
    }
    u16 fc = rd_u16((u64)gdbuf, (u64)gd_off + 12);
    if (set != 0) { mem_store_u16((u64)gdbuf + (u64)gd_off + 12, (u16)(fc - 1)); }
    else { mem_store_u16((u64)gdbuf + (u64)gd_off + 12, (u16)(fc + 1)); }
    if (write_block(bmap, (u64)bbuf) != 0) { return(-EIO); }
    if (write_gd_block(gd_blk, gd_off, g) != 0) { return(-EIO); }
    u32 sfree = rd_u32((u64)sbuf, (u64)SB_FREE_BLOCKS_LO);
    if (set != 0) { mem_store_u32((u64)sbuf + (u64)SB_FREE_BLOCKS_LO, sfree - 1); }
    else { mem_store_u32((u64)sbuf + (u64)SB_FREE_BLOCKS_LO, sfree + 1); }
    return(write_sb());
}

fn alloc_block() -> u64 {
    u32 g = 0;
    while (g < ext4:groups) {
        u64 gd_blk = (u64)ext4:fdb + 1 + ((u64)g * (u64)ext4:dsz) / (u64)ext4:bsz;
        u32 gd_off = (u32)(((u64)g * (u64)ext4:dsz) % (u64)ext4:bsz);
        if (read_block(gd_blk, (u64)gdbuf) != 0) { return(0); }
        u16 flags = rd_u16((u64)gdbuf, (u64)gd_off + 18);
        u16 fc = rd_u16((u64)gdbuf, (u64)gd_off + 12);
        if ((flags & 2) == 0 && fc != 0) {
            u64 bmap = (u64)rd_u32((u64)gdbuf, (u64)gd_off);
            if (ext4:dsz >= 64) { bmap = bmap | ((u64)rd_u32((u64)gdbuf, (u64)gd_off + 0x20) << 32); }
            if (read_block(bmap, (u64)bbuf) == 0) {
                u32 bit = 0;
                while (bit < ext4:bpg) {
                    u64 blk = (u64)ext4:fdb + (u64)g * (u64)ext4:bpg + (u64)bit;
                    if (blk >= (u64)ext4:total_blocks) { break; }
                    u8 byte = mem_load_u8((u64)bbuf + (u64)(bit >> 3));
                    if ((byte & (u8)(1 << (bit & 7))) == 0) {
                        if (bitmap_update(g, bit, 1) != 0) { return(0); }
                        return(blk);
                    }
                    bit = bit + 1;
                }
            }
        }
        g = g + 1;
    }
    return(0);
}

fn free_block(u64 blk) -> i32 {
    if (blk < (u64)ext4:fdb) { return(-EINVAL); }
    u32 g = (u32)((blk - (u64)ext4:fdb) / (u64)ext4:bpg);
    u32 bit = (u32)((blk - (u64)ext4:fdb) % (u64)ext4:bpg);
    return(bitmap_update(g, bit, 0));
}

// Merge-or-add one extent in a depth-0 extent array at `arr` (an inode
// root at IN_BLOCK, or a leaf block staged in a scratch buffer). The
// caller owns persisting `arr` (write_inode for the root, write_block
// for a leaf). Returns 0 added/merged, -1 array full, -EIO bad magic.
// Appends assume sequential iblock order (file_write EOF growth), as
// the original depth-0-only implementation did.
fn extent_add_entry(u64 arr, u32 iblock, u64 pblock) -> i32 {
    if (rd_u16(arr, 0) != (u16)EXT4_EXT_MAGIC) { return(-EIO); }
    u16 entries = rd_u16(arr, 2);
    u16 max = rd_u16(arr, 4);
    if (entries == 0) {
        u64 e0 = arr + 12;
        mem_store_u32(e0, iblock);
        mem_store_u16(e0 + 4, 1);
        mem_store_u16(e0 + 6, (u16)(pblock >> 32));
        mem_store_u32(e0 + 8, (u32)pblock);
        mem_store_u16(arr + 2, 1);
        return(0);
    }
    u64 last = arr + 12 + (u64)(entries - 1) * 12;
    u32 lb = rd_u32(last, 0);
    u16 len = rd_u16(last, 4);
    u32 rlen = (u32)len & 0x7FFF;
    u64 pb = (((u64)rd_u16(last, 6)) << 32) | (u64)rd_u32(last, 8);
    if ((u32)iblock == lb + rlen && (u32)len < 0x8000 && pblock == pb + (u64)rlen) {
        mem_store_u16(last + 4, (u16)(rlen + 1));
        return(0);
    }
    if (entries >= max) { return(-1); }
    u64 e = arr + 12 + (u64)entries * 12;
    mem_store_u32(e, iblock);
    mem_store_u16(e + 4, 1);
    mem_store_u16(e + 6, (u16)(pblock >> 32));
    mem_store_u32(e + 8, (u32)pblock);
    mem_store_u16(arr + 2, entries + 1);
    return(0);
}

// Add a data block at the file's append point, growing the extent
// tree when the inode root fills: depth 0 -> 1 moves the inline
// extents into a fresh leaf block and rewrites the root as a single
// index entry; at depth 1 appends go to the rightmost leaf, with a
// new leaf (and root index entry) when it fills. extent_map already
// walks depth >= 1. Root-index-full (depth 2) still returns -EIO.
fn extent_append(u64 in_ptr, u32 iblock, u64 pblock) -> i32 {
    u64 hdr = in_ptr + (u64)IN_BLOCK;
    if (rd_u16(hdr, 0) != (u16)EXT4_EXT_MAGIC) { return(-EIO); }
    u16 entries = rd_u16(hdr, 2);
    u16 max = rd_u16(hdr, 4);
    u16 depth = rd_u16(hdr, 6);
    if (depth == 0) {
        i32 r = extent_add_entry(hdr, iblock, pblock);
        if (r == 0) { return(0); }
        if (r != -1) { return(-EIO); }
        // Root full: grow to depth 1. Stage the leaf in dirbuf
        // (alloc_block clobbers gdbuf/bbuf only; ibuf root intact).
        u64 leaf = alloc_block();
        if (leaf == 0) { return(-EIO); }
        u16 lmax = (u16)(((u64)ext4:bsz - 12) / 12);
        memset((u64)dirbuf, 0, (u64)ext4:bsz);
        mem_store_u16((u64)dirbuf + 0, (u16)EXT4_EXT_MAGIC);
        mem_store_u16((u64)dirbuf + 2, entries);
        mem_store_u16((u64)dirbuf + 4, lmax);
        mem_store_u16((u64)dirbuf + 6, 0);
        memcpy((u64)dirbuf + 12, hdr + 12, (u64)entries * 12);
        if (write_block(leaf, (u64)dirbuf) != 0) { free_block(leaf); return(-EIO); }
        u32 first_block = rd_u32(hdr + 12, 0);
        memset(hdr + 12, 0, (u64)max * 12);
        mem_store_u32(hdr + 12, first_block);
        mem_store_u32(hdr + 12 + 4, (u32)leaf);
        mem_store_u16(hdr + 12 + 8, (u16)(leaf >> 32));
        mem_store_u16(hdr + 2, 1);
        mem_store_u16(hdr + 6, 1);
        entries = 1;
        depth = 1;
    }
    if (depth != 1) { return(-EIO); }
    // Append into the rightmost leaf (block staged in mbuf).
    u64 idx = hdr + 12 + (u64)(entries - 1) * 12;
    u64 leaf_blk = (u64)rd_u32(idx, 4) | (((u64)rd_u16(idx, 8)) << 32);
    if (read_block(leaf_blk, (u64)mbuf) != 0) { return(-EIO); }
    i32 r = extent_add_entry((u64)mbuf, iblock, pblock);
    if (r == 0) {
        if (write_block(leaf_blk, (u64)mbuf) != 0) { return(-EIO); }
        return(0);
    }
    if (r != -1) { return(-EIO); }
    // Leaf full: allocate a new rightmost leaf + root index entry.
    if (entries >= max) { return(-EIO); }
    u64 nleaf = alloc_block();
    if (nleaf == 0) { return(-EIO); }
    memset((u64)dirbuf, 0, (u64)ext4:bsz);
    mem_store_u16((u64)dirbuf + 0, (u16)EXT4_EXT_MAGIC);
    mem_store_u16((u64)dirbuf + 4, (u16)(((u64)ext4:bsz - 12) / 12));
    mem_store_u16((u64)dirbuf + 6, 0);
    if (extent_add_entry((u64)dirbuf, iblock, pblock) != 0) { free_block(nleaf); return(-EIO); }
    if (write_block(nleaf, (u64)dirbuf) != 0) { free_block(nleaf); return(-EIO); }
    u64 ne = hdr + 12 + (u64)entries * 12;
    mem_store_u32(ne, iblock);
    mem_store_u32(ne + 4, (u32)nleaf);
    mem_store_u16(ne + 8, (u16)(nleaf >> 32));
    mem_store_u16(hdr + 2, entries + 1);
    return(0);
}

fn file_write(u64 node, u32 ino, u64 buf, u64 size, u64 off) -> i32 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    u64 done = 0;
    u32 alloced = 0;
    while (done < size) {
        u64 pos = off + done;
        u32 iblock = (u32)(pos / (u64)ext4:bsz);
        u32 boff = (u32)(pos % (u64)ext4:bsz);
        u32 chunk = ext4:bsz - boff;
        if ((u64)chunk > size - done) { chunk = (u32)(size - done); }
        u64 phys = extent_map((u64)ibuf, iblock);
        u32 fresh = 0;
        if (phys == 0) {
            phys = alloc_block();
            if (phys == 0) { break; }
            if (extent_append((u64)ibuf, iblock, phys) != 0) { free_block(phys); break; }
            alloced = alloced + 1;
            fresh = 1;
        }
        if (boff == 0 && (u64)chunk == (u64)ext4:bsz) {
            if (write_block(phys, buf + done) != 0) { break; }
        } else {
            if (fresh != 0) { memset((u64)dbuf, 0, (u64)ext4:bsz); }
            else { if (read_block(phys, (u64)dbuf) != 0) { break; } }
            memcpy((u64)dbuf + (u64)boff, buf + done, (u64)chunk);
            if (write_block(phys, (u64)dbuf) != 0) { break; }
        }
        done = done + (u64)chunk;
    }
    u64 newsize = fsize;
    if (off + done > newsize) { newsize = off + done; }
    if (done > 0 && (newsize != fsize || alloced > 0)) {
        mem_store_u32((u64)ibuf + (u64)IN_SIZE_LO, (u32)newsize);
        mem_store_u32((u64)ibuf + (u64)IN_SIZE_HIGH, (u32)(newsize >> 32));
        u32 nb = rd_u32((u64)ibuf, IN_BLOCKS_LO);
        mem_store_u32((u64)ibuf + (u64)IN_BLOCKS_LO, nb + alloced * (ext4:bsz / 512));
        mem_store_u32((u64)ibuf + 12, now_sec()); mem_store_u32((u64)ibuf + 16, now_sec());
        if (write_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
        mem_store_u64(node + (u64)VN_SIZE, newsize);
    }
    return((i32)done);
}

// -- namespace support (create/mkdir/unlink) --------------------------------

fn cstrlen(u64 s) -> u32 {
    u32 n = 0;
    while (mem_load_u8(s + (u64)n) != 0) { n = n + 1; }
    return(n);
}

fn inode_seed(u32 ino, u32 gen) -> u32 {
    u32 s = crc32c(ext4:csum_seed, ino*adr, 4);
    return(crc32c(s, gen*adr, 4));
}

fn dir_tail_set(u32 ino, u32 gen, u64 blk) -> u64 {
    if (has_csum() != 0) {
        u64 tail = blk + (u64)ext4:bsz - 12;
        mem_store_u32(tail + 8, crc32c(inode_seed(ino, gen), blk, (u64)ext4:bsz - 12));
    }
    return(0);
}

fn put_dirent(u64 base, u32 off, u32 ino, u64 name, u8 ftype, u16 rec) -> u64 {
    mem_store_u32(base + (u64)off, ino);
    mem_store_u16(base + (u64)off + 4, rec);
    u32 nlen = cstrlen(name);
    mem_store_u8(base + (u64)off + 6, (u8)nlen);
    mem_store_u8(base + (u64)off + 7, ftype);
    u32 i = 0;
    while (i < nlen) {
        mem_store_u8(base + (u64)off + 8 + (u64)i, mem_load_u8(name + (u64)i));
        i = i + 1;
    }
    return(0);
}

fn init_dir_block(u32 self_ino, u32 parent_ino, u32 gen, u64 phys) -> i32 {
    memset((u64)dirbuf, 0, (u64)ext4:bsz);
    put_dirent((u64)dirbuf, 0, self_ino, (u64)".", (u8)FT_DIR, 12);
    u32 rest = ext4:bsz - 12;
    if (has_csum() != 0) { rest = rest - 12; }
    put_dirent((u64)dirbuf, 12, parent_ino, (u64)"..", (u8)FT_DIR, (u16)rest);
    if (has_csum() != 0) {
        u64 tail = (u64)dirbuf + (u64)ext4:bsz - 12;
        mem_store_u32(tail, 0);
        mem_store_u16(tail + 4, 12);
        mem_store_u8(tail + 6, 0);
        mem_store_u8(tail + 7, 0xDE);
        dir_tail_set(self_ino, gen, (u64)dirbuf);
    }
    return(write_block(phys, (u64)dirbuf));
}

fn inode_bitmap_update(u32 g, u32 bit, u32 set, u32 is_dir) -> i32 {
    u64 gd_blk = (u64)ext4:fdb + 1 + ((u64)g * (u64)ext4:dsz) / (u64)ext4:bsz;
    u32 gd_off = (u32)(((u64)g * (u64)ext4:dsz) % (u64)ext4:bsz);
    if (read_block(gd_blk, (u64)gdbuf) != 0) { return(-EIO); }
    u64 ibmap = (u64)rd_u32((u64)gdbuf, (u64)gd_off + 4);
    if (ext4:dsz >= 64) { ibmap = ibmap | ((u64)rd_u32((u64)gdbuf, (u64)gd_off + 0x24) << 32); }
    if (read_block(ibmap, (u64)bbuf) != 0) { return(-EIO); }
    u64 byp = (u64)bbuf + (u64)(bit >> 3);
    u8 byte = mem_load_u8(byp);
    u8 mask = (u8)(1 << (bit & 7));
    if (set != 0) { byte = byte | mask; } else { byte = byte & (u8)(~mask); }
    mem_store_u8(byp, byte);
    if (has_csum() != 0) {
        u32 bc = crc32c(ext4:csum_seed, (u64)bbuf, (u64)ext4:ipg / 8);
        mem_store_u16((u64)gdbuf + (u64)gd_off + 26, (u16)(bc & 0xFFFF));
        if (ext4:dsz >= 60) { mem_store_u16((u64)gdbuf + (u64)gd_off + 58, (u16)(bc >> 16)); }
    }
    u16 fi = rd_u16((u64)gdbuf, (u64)gd_off + 14);
    if (set != 0) { mem_store_u16((u64)gdbuf + (u64)gd_off + 14, (u16)(fi - 1)); }
    else { mem_store_u16((u64)gdbuf + (u64)gd_off + 14, (u16)(fi + 1)); }
    // A newly allocated inode is no longer part of the "unused" tail of the
    // inode table; keep bg_itable_unused conservative (e2fsck rejects a
    // count that claims allocated inodes are unused).
    if (set != 0) {
        mem_store_u16((u64)gdbuf + (u64)gd_off + 28, 0);
        if (ext4:dsz >= 64) { mem_store_u16((u64)gdbuf + (u64)gd_off + 50, 0); }
    }
    if (is_dir != 0) {
        u16 ud = rd_u16((u64)gdbuf, (u64)gd_off + 16);
        if (set != 0) { mem_store_u16((u64)gdbuf + (u64)gd_off + 16, (u16)(ud + 1)); }
        else { mem_store_u16((u64)gdbuf + (u64)gd_off + 16, (u16)(ud - 1)); }
    }
    if (write_block(ibmap, (u64)bbuf) != 0) { return(-EIO); }
    if (write_gd_block(gd_blk, gd_off, g) != 0) { return(-EIO); }
    u32 sfi = rd_u32((u64)sbuf, (u64)SB_FREE_INODES);
    if (set != 0) { mem_store_u32((u64)sbuf + (u64)SB_FREE_INODES, sfi - 1); }
    else { mem_store_u32((u64)sbuf + (u64)SB_FREE_INODES, sfi + 1); }
    return(write_sb());
}

fn alloc_inode(u32 is_dir) -> u32 {
    u32 g = 0;
    while (g < ext4:groups) {
        u64 gd_blk = (u64)ext4:fdb + 1 + ((u64)g * (u64)ext4:dsz) / (u64)ext4:bsz;
        u32 gd_off = (u32)(((u64)g * (u64)ext4:dsz) % (u64)ext4:bsz);
        if (read_block(gd_blk, (u64)gdbuf) != 0) { return(0); }
        u16 flags = rd_u16((u64)gdbuf, (u64)gd_off + 18);
        u16 fi = rd_u16((u64)gdbuf, (u64)gd_off + 14);
        if ((flags & 1) == 0 && fi != 0) {
            u64 ibmap = (u64)rd_u32((u64)gdbuf, (u64)gd_off + 4);
            if (ext4:dsz >= 64) { ibmap = ibmap | ((u64)rd_u32((u64)gdbuf, (u64)gd_off + 0x24) << 32); }
            if (read_block(ibmap, (u64)bbuf) == 0) {
                u32 bit = 0;
                while (bit < ext4:ipg) {
                    u8 byte = mem_load_u8((u64)bbuf + (u64)(bit >> 3));
                    if ((byte & (u8)(1 << (bit & 7))) == 0) {
                        if (inode_bitmap_update(g, bit, 1, is_dir) != 0) { return(0); }
                        return(g * ext4:ipg + bit + 1);
                    }
                    bit = bit + 1;
                }
            }
        }
        g = g + 1;
    }
    return(0);
}

fn free_inode(u32 ino, u32 is_dir) -> i32 {
    u32 g = (ino - 1) / ext4:ipg;
    u32 bit = (ino - 1) % ext4:ipg;
    return(inode_bitmap_update(g, bit, 0, is_dir));
}

// Free every data block referenced by a depth-0 extent tree and reset the
// inode's size/block counters.
fn inode_free_blocks(u64 in_ptr) -> i32 {
    u64 hdr = in_ptr + (u64)IN_BLOCK;
    if (rd_u16(hdr, 0) == (u16)EXT4_EXT_MAGIC && rd_u16(hdr, 6) == 0) {
        u16 entries = rd_u16(hdr, 2);
        u16 i = 0;
        while (i < entries) {
            u64 e = hdr + 12 + (u64)i * 12;
            u16 len = rd_u16(e, 4);
            u64 pb = (((u64)rd_u16(e, 6)) << 32) | (u64)rd_u32(e, 8);
            u32 rl = (u32)len & 0x7FFF;
            u32 j = 0;
            while (j < rl) { free_block(pb + (u64)j); j = j + 1; }
            i = i + 1;
        }
        mem_store_u16(hdr + 2, 0);
    }
    mem_store_u32(in_ptr + (u64)IN_SIZE_LO, 0);
    mem_store_u32(in_ptr + (u64)IN_SIZE_HIGH, 0);
    mem_store_u32(in_ptr + (u64)IN_BLOCKS_LO, 0);
    return(0);
}

fn init_inode(u32 ino, u32 mode, u32 is_dir, u32 parent_ino) -> i32 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    memset((u64)ibuf, 0, (u64)ext4:isz);
    u32 now = now_sec();
    mem_store_u32((u64)ibuf + 8, now); mem_store_u32((u64)ibuf + 12, now); mem_store_u32((u64)ibuf + 16, now);
    mem_store_u16((u64)ibuf, (u16)mode);
    mem_store_u32((u64)ibuf + 32, 0x80000); // EXT4_EXTENTS_FL
    u16 links = 1;
    if (is_dir != 0) { links = 2; }
    mem_store_u16((u64)ibuf + 26, links);
    if (ext4:isz > 128) {
        u16 extra = (u16)(ext4:isz - 128);
        if (extra > 32) { extra = 32; }
        mem_store_u16((u64)ibuf + 128, extra);
    }
    u64 hdr = (u64)ibuf + (u64)IN_BLOCK;
    mem_store_u16(hdr, (u16)EXT4_EXT_MAGIC);
    mem_store_u16(hdr + 2, 0);
    mem_store_u16(hdr + 4, 4);
    mem_store_u16(hdr + 6, 0);
    if (is_dir != 0) {
        u64 nb = alloc_block();
        if (nb == 0) { return(-ENOSPC); }
        mem_store_u32(hdr + 12, 0);
        mem_store_u16(hdr + 16, 1);
        mem_store_u16(hdr + 18, (u16)(nb >> 32));
        mem_store_u32(hdr + 20, (u32)nb);
        mem_store_u16(hdr + 2, 1);
        mem_store_u32((u64)ibuf + (u64)IN_SIZE_LO, ext4:bsz);
        mem_store_u32((u64)ibuf + (u64)IN_BLOCKS_LO, ext4:bsz / 512);
        if (init_dir_block(ino, parent_ino, 0, nb) != 0) { free_block(nb); return(-EIO); }
    }
    return(write_inode(ino, (u64)ibuf));
}

// htree directories keep their index in block 0 inside a fake dirent:
// '.' at 0, '..' at 12, then dx_root at 24 with a dirent whose rec_len
// covers the rest of the block. For single-level indexes we can drop the
// index (clear INDEX_FL) and treat the directory linearly: all other
// blocks are ordinary leaf dirent blocks and the fake entry becomes free
// space. Multi-level indexes are refused because their index nodes are
// not valid dirent blocks.
fn unindex_dir(u64 in_ptr, u32 ino) -> i32 {
    u32 flags = rd_u32(in_ptr, 32);
    if ((flags & (u32)EXT4_INDEX_FL) == 0) { return(0); }
    u64 phys = extent_map(in_ptr, 0);
    if (phys == 0) { return(-EIO); }
    if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
    u8 indirect = rd_u8((u64)dirbuf, 24 + 6);
    if (indirect != 0) { return(-EIO); }
    // Turn the dx root into a linear dirent block: '..' shrinks to its real
    // size, the dx area becomes one free entry, and a dirent tail is added.
    mem_store_u16((u64)dirbuf + 12 + 4, 12);
    mem_store_u16((u64)dirbuf + 24 + 4, (u16)(ext4:bsz - 24 - 12));
    u64 tail = (u64)dirbuf + (u64)ext4:bsz - 12;
    mem_store_u32(tail, 0);
    mem_store_u16(tail + 4, 12);
    mem_store_u8(tail + 6, 0);
    mem_store_u8(tail + 7, 0xDE);
    u32 gen = rd_u32(in_ptr, 100);
    dir_tail_set(ino, gen, (u64)dirbuf);
    if (write_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
    mem_store_u32(in_ptr + 32, flags & ~(u32)EXT4_INDEX_FL);
    return(write_inode(ino, in_ptr));
}

fn dir_insert(u32 dir_ino, u64 name, u32 child_ino, u8 ftype) -> i32 {
    if (read_inode(dir_ino, (u64)ibuf) != 0) { return(-EIO); }
    if (unindex_dir((u64)ibuf, dir_ino) != 0) { return(-EIO); }
    u32 gen = rd_u32((u64)ibuf, 100);
    u32 need = (8 + cstrlen(name) + 3) & 0xFFFFFFFC;
    u64 fsize = inode_file_size((u64)ibuf);
    u64 nblocks = (fsize + (u64)ext4:bsz - 1) / (u64)ext4:bsz;
    u64 b = 0;
    while (b < nblocks) {
        u64 phys = extent_map((u64)ibuf, (u32)b);
        if (phys != 0) {
            if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
            u32 limit = ext4:bsz;
            if (has_csum() != 0) { limit = limit - 12; }
            u32 off = 0;
            while (off + 8 <= limit) {
                u32 ino = rd_u32((u64)dirbuf, (u64)off);
                u16 rec = rd_u16((u64)dirbuf, (u64)off + 4);
                u8 nl = rd_u8((u64)dirbuf, (u64)off + 6);
                if (rec < 8 || off + (u32)rec > ext4:bsz) { break; }
                if (ino == 0) {
                    if ((u32)rec >= need) {
                        put_dirent((u64)dirbuf, off, child_ino, name, ftype, rec);
                        dir_tail_set(dir_ino, gen, (u64)dirbuf);
                        return(write_block(phys, (u64)dirbuf));
                    }
                } else {
                    u32 actual = (8 + (u32)nl + 3) & 0xFFFFFFFC;
                    if ((u32)rec >= actual + need) {
                        mem_store_u16((u64)dirbuf + (u64)off + 4, (u16)actual);
                        put_dirent((u64)dirbuf, off + actual, child_ino, name, ftype, (u16)((u32)rec - actual));
                        dir_tail_set(dir_ino, gen, (u64)dirbuf);
                        return(write_block(phys, (u64)dirbuf));
                    }
                }
                off = off + (u32)rec;
            }
        }
        b = b + 1;
    }
    u64 nb = alloc_block();
    if (nb == 0) { return(-ENOSPC); }
    if (extent_append((u64)ibuf, (u32)nblocks, nb) != 0) { free_block(nb); return(-ENOSPC); }
    memset((u64)dirbuf, 0, (u64)ext4:bsz);
    u32 limit2 = ext4:bsz;
    if (has_csum() != 0) { limit2 = limit2 - 12; }
    put_dirent((u64)dirbuf, 0, child_ino, name, ftype, (u16)limit2);
    if (has_csum() != 0) {
        u64 tail = (u64)dirbuf + (u64)ext4:bsz - 12;
        mem_store_u32(tail, 0);
        mem_store_u16(tail + 4, 12);
        mem_store_u8(tail + 6, 0);
        mem_store_u8(tail + 7, 0xDE);
        dir_tail_set(dir_ino, gen, (u64)dirbuf);
    }
    if (write_block(nb, (u64)dirbuf) != 0) { return(-EIO); }
    u64 nsz = fsize + (u64)ext4:bsz;
    mem_store_u32((u64)ibuf + (u64)IN_SIZE_LO, (u32)nsz);
    mem_store_u32((u64)ibuf + (u64)IN_SIZE_HIGH, (u32)(nsz >> 32));
    u32 nbk = rd_u32((u64)ibuf, IN_BLOCKS_LO);
    mem_store_u32((u64)ibuf + (u64)IN_BLOCKS_LO, nbk + ext4:bsz / 512);
    return(write_inode(dir_ino, (u64)ibuf));
}

fn dir_remove(u32 dir_ino, u64 name, u32* out_ino*o) -> i32 {
    if (read_inode(dir_ino, (u64)ibuf) != 0) { return(-EIO); }
    u32 gen = rd_u32((u64)ibuf, 100);
    u64 fsize = inode_file_size((u64)ibuf);
    u64 nblocks = (fsize + (u64)ext4:bsz - 1) / (u64)ext4:bsz;
    u64 b = 0;
    while (b < nblocks) {
        u64 phys = extent_map((u64)ibuf, (u32)b);
        if (phys != 0) {
            if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
            u32 limit = ext4:bsz;
            if (has_csum() != 0) { limit = limit - 12; }
            u32 off = 0;
            u32 prev = 0xFFFFFFFF;
            while (off + 8 <= limit) {
                u32 ino = rd_u32((u64)dirbuf, (u64)off);
                u16 rec = rd_u16((u64)dirbuf, (u64)off + 4);
                u8 nl = rd_u8((u64)dirbuf, (u64)off + 6);
                if (rec < 8 || off + (u32)rec > ext4:bsz) { break; }
                if (ino != 0 && nl > 0 && name_eq((u64)dirbuf + (u64)off + 8, name, (u32)nl) == 0) {
                    if (prev == 0xFFFFFFFF) {
                        mem_store_u32((u64)dirbuf + (u64)off, 0);
                    } else {
                        u16 pr = rd_u16((u64)dirbuf, (u64)prev + 4);
                        mem_store_u16((u64)dirbuf + (u64)prev + 4, (u16)((u32)pr + (u32)rec));
                    }
                    dir_tail_set(dir_ino, gen, (u64)dirbuf);
                    i32 wr = write_block(phys, (u64)dirbuf);
                    if (wr != 0) { return(wr); }
                    out_ino[0] = ino;
                    return(0);
                }
                prev = off;
                off = off + (u32)rec;
            }
        }
        b = b + 1;
    }
    return(-ENOENT);
}

export fn ext4_w_mount(u64 root_out, u64 devpath) -> i32 {
    u64 dev_node = vfs_resolve_path(devpath);
    if (dev_node == 0) { return(-1); }
    if (node_type(dev_node) != (u32)VFS_BLOCK_DEVICE) { return(-1); }
    ext4:dev = dev_node;
    ext4:mounted = 0;
    i32 r = vfs_read(ext4:dev, (u64)sbuf, 1024, 1024);
    if (r != 1024) { return(-1); }
    if (rd_u16((u64)sbuf, SB_MAGIC) != (u16)EXT4_MAGIC) { return(-1); }
    u32 logbs = rd_u32((u64)sbuf, SB_LOG_BLOCK_SIZE);
    if (logbs > 2) { return(-1); }
    ext4:bsz = 1024 << logbs;
    ext4:fdb = rd_u32((u64)sbuf, SB_FIRST_DATA_BLOCK);
    ext4:ipg = rd_u32((u64)sbuf, SB_INODES_PER_GROUP);
    ext4:bpg = rd_u32((u64)sbuf, SB_BLOCKS_PER_GROUP);
    ext4:isz = (u32)rd_u16((u64)sbuf, SB_INODE_SIZE);
    if (ext4:isz < 128 || ext4:isz > 1024) { ext4:isz = 128; }
    ext4:dsz = 32;
    u16 ds = rd_u16((u64)sbuf, SB_DESC_SIZE);
    if ((u32)ds >= 32) { ext4:dsz = (u32)ds; }
    ext4:feat_in = rd_u32((u64)sbuf, SB_FEATURE_INCOMPAT);
    ext4:feat_ro = rd_u32((u64)sbuf, SB_FEATURE_RO_COMPAT);
    ext4:total_blocks = rd_u32((u64)sbuf, SB_BLOCKS_COUNT_LO);
    ext4:groups = (ext4:total_blocks - ext4:fdb + ext4:bpg - 1) / ext4:bpg;
    if ((ext4:feat_in & (u32)INCOMPAT_CSUM_SEED) != 0) {
        ext4:csum_seed = rd_u32((u64)sbuf, SB_CHECKSUM_SEED);
    } else {
        ext4:csum_seed = crc32c(0xFFFFFFFF, (u64)sbuf + (u64)SB_UUID, 16);
    }
    if (ext4:ipg == 0) { return(-1); }
    ext4:mounted = 1;
    u64 root = make_node(0, (u64)"", (u32)EXT4_ROOT_INO);
    if (root == 0) { ext4:mounted = 0; return(-1); }
    mem_store_u64(root_out, root);
    return(0);
}

export fn ext4_w_unmount(u64 root) -> i32 {
    root = root;
    ext4:mounted = 0;
    ext4:dev = 0;
    return(0);
}

export fn ext4_w_lookup(u64 dir, u64 name, u64 out_ptr) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 dir_ino = (u32)node_fs_data(dir);
    u32 ino = 0;
    i32 r = dir_find(dir_ino, name, ino*adr);
    if (r != 0) { return(r); }
    u64 node = make_node(dir, name, ino);
    if (node == 0) { return(-EIO); }
    mem_store_u64(out_ptr, node);
    return(0);
}

export fn ext4_w_read(u64 node, u64 buf, u64 size, u64 off) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    if (node_type(node) == (u32)VFS_DIR) { return(-EISDIR); }
    return(file_read((u32)node_fs_data(node), buf, size, off));
}

export fn ext4_w_write(u64 node, u64 buf, u64 size, u64 off) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    if (node_type(node) == (u32)VFS_DIR) { return(-EISDIR); }
    return(file_write(node, (u32)node_fs_data(node), buf, size, off));
}

export fn ext4_w_truncate(u64 node, u64 size) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 ino = (u32)node_fs_data(node);
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 old = inode_file_size((u64)ibuf);
    if (size == old) { return(0); }
    u64 keep = (size + 4095) / 4096;
    u64 have = (old + 4095) / 4096;
    u64 freed = 0;
    // Shrink or clip the inline extent list (depth 0).
    u64 hdr = (u64)ibuf + (u64)IN_BLOCK;
    if (rd_u16(hdr, 0) == (u16)EXT4_EXT_MAGIC) {
        if (rd_u16(hdr, 6) != 0) { return(-EIO); }
        u16 entries = rd_u16(hdr, 2);
        u16 i = 0;
        u16 out = 0;
        while (i < entries) {
            u64 eo = hdr + 12 + (u64)i * 12;
            u32 eb = rd_u32(eo, 0);
            u16 len = rd_u16(eo, 4);
            u16 hi = rd_u16(eo, 6);
            u32 lo = rd_u32(eo, 8);
            u32 rl = (u32)len & 0x7FFF;
            u64 pb = ((u64)hi << 32) | (u64)lo;
            u32 nrl = rl;
            if ((u64)eb >= keep) { nrl = 0; }
            else if ((u64)eb + (u64)rl > keep) { nrl = (u32)(keep - (u64)eb); }
            if (nrl < rl) {
                u32 j = nrl;
                while (j < rl) { free_block(pb + (u64)j); freed = freed + 1; j = j + 1; }
            }
            if (nrl > 0) {
                u64 e2 = hdr + 12 + (u64)out * 12;
                mem_store_u32(e2, eb);
                mem_store_u16(e2 + 4, (u16)nrl);
                mem_store_u16(e2 + 6, hi);
                mem_store_u32(e2 + 8, lo);
                out = out + 1;
            }
            i = i + 1;
        }
        mem_store_u16(hdr + 2, out);
    }
    // Grow: allocate and zero new blocks.
    if (size > old) {
        u64 ib = have;
        while (ib < keep) {
            u64 pb = alloc_block();
            if (pb == 0) { return(-ENOSPC); }
            if (extent_append((u64)ibuf, (u32)ib, pb) != 0) { free_block(pb); return(-ENOSPC); }
            u64 z = 0;
            while (z < 4096) { mem_store_u8((u64)dbuf + z, 0); z = z + 1; }
            write_block(pb, (u64)dbuf);
            ib = ib + 1;
        }
    }
    // Zero the tail of the last kept block when shrinking mid-block.
    if (size < old && (size % 4096) != 0) {
        u64 pb = extent_map((u64)ibuf, (u32)(size / 4096));
        if (pb != 0) {
            if (read_block(pb, (u64)dbuf) == 0) {
                u64 off = size % 4096;
                while (off < 4096) { mem_store_u8((u64)dbuf + off, 0); off = off + 1; }
                write_block(pb, (u64)dbuf);
            }
        }
    }
    mem_store_u32((u64)ibuf + (u64)IN_SIZE_LO, (u32)size);
    mem_store_u32((u64)ibuf + (u64)IN_SIZE_HIGH, (u32)(size >> 32));
    u32 secs = rd_u32((u64)ibuf, (u64)IN_BLOCKS_LO);
    if (size > old) { secs = secs + (u32)((keep - have) * 8); }
    else { secs = secs - (u32)(freed * 8); }
    mem_store_u32((u64)ibuf + (u64)IN_BLOCKS_LO, secs);
    if (write_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    mem_store_u64(node + (u64)VN_SIZE, size);
    return(0);
}

export fn ext4_w_create(u64 dir, u64 name, u32 mode) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 dir_ino = (u32)node_fs_data(dir);
    u32 tmp = 0;
    if (dir_find(dir_ino, name, tmp*adr) == 0) { return(-EEXIST); }
    u32 ino = alloc_inode(0);
    if (ino == 0) { return(-ENOSPC); }
    if (init_inode(ino, mode | 0x8000, 0, 0) != 0) { free_inode(ino, 0); return(-EIO); }
    if (dir_insert(dir_ino, name, ino, (u8)FT_REG) != 0) {
        if (read_inode(ino, (u64)ibuf) == 0) {
            inode_free_blocks((u64)ibuf);
            write_inode(ino, (u64)ibuf);
        }
        free_inode(ino, 0);
        return(-EIO);
    }
    return(0);
}

export fn ext4_w_mkdir(u64 dir, u64 name, u32 mode) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 dir_ino = (u32)node_fs_data(dir);
    u32 tmp = 0;
    if (dir_find(dir_ino, name, tmp*adr) == 0) { return(-EEXIST); }
    u32 ino = alloc_inode(1);
    if (ino == 0) { return(-ENOSPC); }
    if (init_inode(ino, mode | 0x4000, 1, dir_ino) != 0) { free_inode(ino, 1); return(-EIO); }
    if (dir_insert(dir_ino, name, ino, (u8)FT_DIR) != 0) {
        if (read_inode(ino, (u64)ibuf) == 0) {
            inode_free_blocks((u64)ibuf);
            write_inode(ino, (u64)ibuf);
        }
        free_inode(ino, 1);
        return(-EIO);
    }
    // The new directory's ".." entry adds a link to the parent.
    if (read_inode(dir_ino, (u64)ibuf) == 0) {
        u16 pl = rd_u16((u64)ibuf, 26);
        mem_store_u16((u64)ibuf + 26, (u16)(pl + 1));
        write_inode(dir_ino, (u64)ibuf);
    }
    return(0);
}

export fn ext4_w_unlink(u64 dir, u64 name) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 dir_ino = (u32)node_fs_data(dir);
    u32 ino = 0;
    i32 r = dir_remove(dir_ino, name, ino*adr);
    if (r != 0) { return(r); }
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u16 links = rd_u16((u64)ibuf, 26);
    if (links > 1) {
        mem_store_u16((u64)ibuf + 26, (u16)(links - 1));
        return(write_inode(ino, (u64)ibuf));
    }
    u32 is_dir = 0;
    if ((rd_u16((u64)ibuf, 0) & (u16)S_IFMT) == (u16)S_IFDIR) { is_dir = 1; }
    inode_free_blocks((u64)ibuf);
    mem_store_u16((u64)ibuf + 26, 0);
    mem_store_u32((u64)ibuf + 20, 1);
    write_inode(ino, (u64)ibuf);
    return(free_inode(ino, is_dir));
}

fn dir_is_empty(u32 ino) -> i32 {
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    u64 nblocks = (fsize + (u64)ext4:bsz - 1) / (u64)ext4:bsz;
    u64 b = 0;
    while (b < nblocks) {
        u64 phys = extent_map((u64)ibuf, (u32)b);
        if (phys != 0) {
            if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
            u32 limit = ext4:bsz;
            if (has_csum() != 0) { limit = limit - 12; }
            u32 off = 0;
            while (off + 8 <= limit) {
                u32 ino2 = rd_u32((u64)dirbuf, (u64)off);
                u16 rec = rd_u16((u64)dirbuf, (u64)off + 4);
                u8 nl = rd_u8((u64)dirbuf, (u64)off + 6);
                if (rec < 8 || off + (u32)rec > ext4:bsz) { break; }
                if (ino2 != 0 && nl > 0) {
                    u64 nm = (u64)dirbuf + (u64)off + 8;
                    u8 c0 = mem_load_u8(nm);
                    u8 c1 = mem_load_u8(nm + 1);
                    i32 dot = 0;
                    if (nl == 1 && c0 == '.') { dot = 1; }
                    if (nl == 2 && c0 == '.' && c1 == '.') { dot = 1; }
                    if (dot == 0) { return(1); }
                }
                off = off + (u32)rec;
            }
        }
        b = b + 1;
    }
    return(0);
}

export fn ext4_w_rmdir(u64 dir, u64 name) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 dir_ino = (u32)node_fs_data(dir);
    u32 ino = 0;
    if (dir_find(dir_ino, name, ino*adr) != 0) { return(-ENOENT); }
    if (dir_is_empty(ino) != 0) { return(-ENOTEMPTY); }
    u32 removed = 0;
    if (dir_remove(dir_ino, name, removed*adr) != 0) { return(-EIO); }
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    inode_free_blocks((u64)ibuf);
    mem_store_u16((u64)ibuf + 26, 0);
    mem_store_u32((u64)ibuf + 20, 1);
    write_inode(ino, (u64)ibuf);
    free_inode(ino, 1);
    if (read_inode(dir_ino, (u64)ibuf) == 0) {
        u16 pl = rd_u16((u64)ibuf, 26);
        if (pl > 0) {
            mem_store_u16((u64)ibuf + 26, (u16)(pl - 1));
            write_inode(dir_ino, (u64)ibuf);
        }
    }
    return(0);
}

// Rename within the ext4 filesystem: move the directory entry, replacing an
// existing destination file/empty directory when present.  Without this the
// ops table had no rename slot, so every rename on ext4 returned EPERM.
export fn ext4_w_rename(u64 old_dir, u64 old_name, u64 new_dir, u64 new_name) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 o_ino = 0;
    u32 n_ino = 0;
    u32 o_dir = (u32)node_fs_data(old_dir);
    u32 n_dir = (u32)node_fs_data(new_dir);
    if (node_fs(old_dir) != node_fs(new_dir)) { return(-EXDEV); }
    if (dir_find(o_dir, old_name, o_ino*adr) != 0) { return(-ENOENT); }
    i32 dest_exists = 0;
    if (dir_find(n_dir, new_name, n_ino*adr) == 0) { dest_exists = 1; }
    if (dest_exists != 0) {
        if (o_dir == n_dir && o_ino == n_ino) { return(0); }
        if (read_inode(n_ino, (u64)ibuf) != 0) { return(-EIO); }
        u32 dmode = (u32)rd_u16((u64)ibuf, 0);
        i32 ddir = 0;
        if ((dmode & (u32)S_IFMT) == (u32)S_IFDIR) { ddir = 1; }
        if (ddir != 0) {
            if (dir_is_empty(n_ino) != 0) { return(-ENOTEMPTY); }
        }
        if (dir_remove(n_dir, new_name, n_ino*adr) != 0) { return(-EIO); }
        if (read_inode(n_ino, (u64)ibuf) != 0) { return(-EIO); }
        if (ddir != 0) {
            inode_free_blocks((u64)ibuf);
            mem_store_u16((u64)ibuf + 26, 0);
            mem_store_u32((u64)ibuf + 20, 1);
            if (write_inode(n_ino, (u64)ibuf) != 0) { return(-EIO); }
            if (free_inode(n_ino, 1) != 0) { return(-EIO); }
        } else {
            u16 links = rd_u16((u64)ibuf, 26);
            if (links > 1) {
                mem_store_u16((u64)ibuf + 26, (u16)(links - 1));
                if (write_inode(n_ino, (u64)ibuf) != 0) { return(-EIO); }
            } else {
                inode_free_blocks((u64)ibuf);
                mem_store_u16((u64)ibuf + 26, 0);
                mem_store_u32((u64)ibuf + 20, 1);
                if (write_inode(n_ino, (u64)ibuf) != 0) { return(-EIO); }
                if (free_inode(n_ino, 0) != 0) { return(-EIO); }
            }
        }
    }
    if (read_inode(o_ino, (u64)ibuf) != 0) { return(-EIO); }
    u32 mode = (u32)rd_u16((u64)ibuf, 0);
    u8 typ = FT_REG;
    if ((mode & (u32)S_IFMT) == (u32)S_IFDIR) { typ = FT_DIR; }
    else if ((mode & (u32)S_IFMT) == (u32)S_IFLNK) { typ = FT_SYMLINK; }
    if (dir_remove(o_dir, old_name, o_ino*adr) != 0) { return(-EIO); }
    if (dir_insert(n_dir, new_name, o_ino, typ) != 0) {
        dir_insert(o_dir, old_name, o_ino, typ);
        return(-EIO);
    }
    return(0);
}

export fn ext4_w_readdir(u64 dir, u64 entries, u64 count_ptr) -> i32 {
    if (ext4:mounted == 0) { return(-EINVAL); }
    u32 max = mem_load_u32(count_ptr);
    u32 n = 0;
    u32 dir_ino = (u32)node_fs_data(dir);
    if (read_inode(dir_ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 fsize = inode_file_size((u64)ibuf);
    u64 blocks = (fsize + (u64)ext4:bsz - 1) / (u64)ext4:bsz;
    u64 b = 0;
    while (b < blocks && n < max) {
        u64 phys = extent_map((u64)ibuf, (u32)b);
        if (phys != 0) {
            if (read_block(phys, (u64)dirbuf) != 0) { return(-EIO); }
            u32 off = 0;
            while (off + 8 <= ext4:bsz && n < max) {
                u32 ino = rd_u32((u64)dirbuf, (u64)off);
                u16 rec = rd_u16((u64)dirbuf, (u64)off + DE_RECLEN);
                u8 nlen = rd_u8((u64)dirbuf, (u64)off + DE_NAMELEN);
                u8 ftype = rd_u8((u64)dirbuf, (u64)off + DE_TYPE);
                if (rec < 8 || off + (u32)rec > ext4:bsz) { break; }
                if (ino != 0 && nlen > 0 && (u32)nlen + 8 <= (u32)rec) {
                    u64 nm = (u64)dirbuf + (u64)off + DE_NAME;
                    u8 c0 = rd_u8(nm, 0);
                    u8 c1 = rd_u8(nm, 1);
                    i32 skip = 0;
                    if (nlen == 1 && c0 == '.') { skip = 1; }
                    if (nlen == 2 && c0 == '.' && c1 == '.') { skip = 1; }
                    if (skip == 0) {
                        u32 typ = VFS_FILE;
                        if (ftype == 2) { typ = VFS_DIR; }
                        else { if (ftype == 7) { typ = VFS_SYMLINK; } }
                        u64 ent = entries + (u64)n * (u64)VDE_SIZEOF;
                        mem_store_u32(ent + VDE_TYPE, typ);
                        mem_store_u64(ent + VDE_SIZE, 0);
                        u32 ni = 0;
                        while (ni < (u32)nlen && ni < 255) {
                            mem_store_u8(ent + (u64)ni, rd_u8(nm, (u64)ni));
                            ni = ni + 1;
                        }
                        mem_store_u8(ent + (u64)ni, 0);
                        n = n + 1;
                    }
                }
                off = off + (u32)rec;
            }
        }
        b = b + 1;
    }
    mem_store_u32(count_ptr, n);
    return(0);
}

export fn ext4_w_stat(u64 node, u64 size_out, u64 mode_out, u64 isdir_out) -> i32 {
    u32 ino = (u32)node_fs_data(node);
    if (read_inode(ino, (u64)ibuf) != 0) { return(-EIO); }
    u64 sz = inode_file_size((u64)ibuf);
    u32 mode = (u32)rd_u16((u64)ibuf, IN_MODE);
    if (size_out != 0) { mem_store_u64(size_out, sz); }
    if (mode_out != 0) { mem_store_u32(mode_out, mode); }
    if (isdir_out != 0) {
        u8 d = 0;
        if ((mode & (u32)S_IFMT) == (u32)S_IFDIR) { d = 1; }
        mem_store_u8(isdir_out, d);
    }
    return(0);
}

export fn ext4_w_readlink(u64 node, u64 buf, u32 size) -> i32 {
    if (size == 0) { return(-EINVAL); }
    return(link_read((u32)node_fs_data(node), buf, size));
}

export fn ext4_register() -> i32 {
    u64 o = (u64)ops;
    u64 i = 0;
    while (i < 26) { mem_store_u64(o + i * 8, 0); i = i + 1; }
    mem_store_u64(o + OPS_NAME, (u64)"ext4");
    mem_store_u64(o + OPS_MOUNT, (u64)ext4_w_mount);
    mem_store_u64(o + OPS_UNMOUNT, (u64)ext4_w_unmount);
    mem_store_u64(o + OPS_LOOKUP, (u64)ext4_w_lookup);
    mem_store_u64(o + OPS_READLINK, (u64)ext4_w_readlink);
    mem_store_u64(o + OPS_READ, (u64)ext4_w_read);
    mem_store_u64(o + OPS_WRITE, (u64)ext4_w_write);
    mem_store_u64(o + OPS_READDIR, (u64)ext4_w_readdir);
    mem_store_u64(o + OPS_STAT, (u64)ext4_w_stat);
    mem_store_u64(o + OPS_TRUNCATE, (u64)ext4_w_truncate);
    mem_store_u64(o + OPS_CREATE, (u64)ext4_w_create);
    mem_store_u64(o + OPS_MKDIR, (u64)ext4_w_mkdir);
    mem_store_u64(o + OPS_UNLINK, (u64)ext4_w_unlink);
    mem_store_u64(o + OPS_RMDIR, (u64)ext4_w_rmdir);
    mem_store_u64(o + OPS_RENAME, (u64)ext4_w_rename);
    return(vfs_register_fs(o));
}

// Auto-registration entry consumed by vfs_auto_register(). The kernel linker
// script collects .w.fs_init into the .fs_init output section next to the C
// FS_REGISTER entries. name is u8* so the initializer emits its relocation.
struct FsInitEntry version 1 {
    u8* name version 1;
    u64 init version 1;
}

sect.fs_init
FsInitEntry ext4_fs_init_entry = { "ext4", (u64)ext4_register };
EOS
