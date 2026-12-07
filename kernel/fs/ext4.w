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
EOS

u8[1024] sbuf;
u8[4096] mbuf;
u8[4096] dbuf;
u8[1024] ibuf;
u8[4096] dirbuf;
u64[26] ops;

fn rd_u8(u64 base, u64 off) -> u8 { return(mem_load_u8(base + off)); }
fn rd_u16(u64 base, u64 off) -> u16 { return(mem_load_u16(base + off)); }
fn rd_u32(u64 base, u64 off) -> u32 { return(mem_load_u32(base + off)); }

fn node_type(u64 n) -> u32 { return(mem_load_u32(n + VN_TYPE)); }
fn node_set_mode(u64 n, u32 v) -> u64 { return(mem_store_u32(n + VN_MODE, v)); }
fn node_set_size(u64 n, u64 v) -> u64 { return(mem_store_u64(n + VN_SIZE, v)); }
fn node_fs_data(u64 n) -> u64 { return(mem_load_u64(n + VN_FS_DATA)); }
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
    node = node; buf = buf; size = size; off = off;
    return(-1);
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
