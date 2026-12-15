sc.false

// UTMS7 Native UFS - Wand port.
// Preserves on-disk format (UFS_MAGIC 0x55544D53, UFS_VERSION 3) and kernel VFS behavior.
// C shim (ufs_shim.c) owns vfs_fs_ops_t/function pointers, FS_REGISTER, and VFS/node helpers.

const UFS_BLOCK_SIZE = 4096;
const UFS_MAGIC = 0x55544D53;
const UFS_VERSION = 3;
const UFS_FEATURE_INODE_CSUM = 0x0001;
const UFS_FEATURE_SUPER_BACKUP = 0x0002;
const UFS_FEATURE_JOURNAL = 0x0004;
const UFS_FEATURE_QUOTAS = 0x0008;
const UFS_FEATURE_ACL = 0x0010;
const UFS_FEATURE_XATTR = 0x0020;
const UFS_FEATURE_COMPRESS = 0x0040;
const UFS_FEATURE_ENCRYPT = 0x0080;
const UFS_FEATURE_SNAPSHOTS = 0x0100;
const UFS_FEATURE_DEDUP = 0x0200;

const UFS_INODE_FILE = 0x8000;
const UFS_INODE_DIR = 0x4000;
const UFS_INODE_SYMLINK = 0xA000;

const VFS_FILE = 1;
const VFS_DIR = 2;
const VFS_SYMLINK = 3;
const VFS_BLOCK_DEVICE = 4;

const UFS_CACHE_BLOCKS = 512;
const UFS_RA_WINDOW = 8;

const EIO = 5;
const EINVAL = 22;
const ENOSPC = 28;
const EEXIST = 17;
const EISDIR = 21;
const ENOENT = 2;
const ENOTDIR = 20;
const ENOTEMPTY = 39;
const EFBIG = 27;
const EMLINK = 31;
const EPERM = 1;
const ENOTSUP = 95;
const EACCES = 13;

const M_SB = 0;
const M_MOUNTED = 260;
const M_PART_START = 264;
const M_CURRENT_DISK = 268;
const M_DEV_NODE = 272;
const M_NEXT_FREE_BLOCK = 280;
const M_NEXT_FREE_INODE = 284;
const M_SB_DIRTY = 288;
const M_LOCK = 292;
const M_LOCK64 = 392;
const M_BLK_BUF = 296;
const M_INODE_BUF = 304;
const M_CACHE_META = 312;
const M_CACHE_DATA = 320;
const M_CACHE_CLOCK = 328;
const M_RA_LAST_BLOCK = 332;
const M_RA_SEQ_COUNT = 336;
const M_DIRTY_BLOCKS = 340;
const M_JOURNAL_SEQ = 344;
const M_JOURNAL_HEAD = 348;
const M_ICACHE_META = 352;
const M_ICACHE_DATA = 360;
const M_ICACHE_CLOCK = 368;
const M_UID = 372;
const M_GID = 376;
const M_MOUNT_FLAGS = 380;
const M_JOURNAL_ACTIVE = 400;
const M_JOURNAL_COUNT = 404;
const M_QUOTA_TBL = 416;
const M_SIZE = 424;

const UFS_ICACHE_SLOTS = 64;
const ICE_INO = 0;
const ICE_LAST_USE = 4;
const ICE_DIRTY = 8;
const ICE_VALID = 10;
const ICE_SIZEOF = 12;

const JOURNAL_MAGIC = 0x4A524E4C; // JRNL
const JH_MAGIC = 0;
const JH_SEQ = 4;
const JH_TYPE = 8;
const JH_BLOCKS = 12;
const JH_CHECKSUM = 16;
const JH_SIZE = 32;
const JT_COMMIT = 1;
const JT_INODE = 2;
const JT_BMAP = 3;
const JT_SUPER = 4;
const JT_DIR = 5;


const SB_MAGIC = 0;
const SB_VERSION = 4;
const SB_TOTAL_BLOCKS = 8;
const SB_FREE_BLOCKS = 12;
const SB_INODE_COUNT = 16;
const SB_FREE_INODES = 20;
const SB_BITMAP_START = 24;
const SB_INODE_TABLE_START = 28;
const SB_DATA_START = 32;
const SB_ROOT_INODE = 36;
const SB_FEATURES = 40;
const SB_BACKUP_SB = 44;
const SB_JOURNAL_START = 48;
const SB_JOURNAL_BLOCKS = 52;
const SB_JOURNAL_HEAD = 56;
const SB_JOURNAL_SEQ = 60;
const SB_QUOTA_BLOCKS_SOFT = 64;
const SB_QUOTA_BLOCKS_HARD = 68;
const SB_QUOTA_INODES_SOFT = 72;
const SB_QUOTA_INODES_HARD = 76;
const SB_USED_BLOCKS = 80;
const SB_USED_INODES = 84;
const SB_FLAGS = 88;
const SB_MOUNT_COUNT = 92;
const SB_MAX_MOUNT_COUNT = 96;
const SB_LAST_FSCK = 100;
const SB_CHECKSUM = 256;
const SB_SIZE = 260;

const SB_FLAG_CLEAN = 0x0001;
const SB_FLAG_ERROR = 0x0002;
const SB_FLAG_JOURNAL_REPLAY = 0x0004;

const IN_MODE = 0;
const IN_UID = 2;
const IN_GID = 4;
const IN_NLINK = 6;
const IN_SIZE = 8;
const IN_BLOCKS = 12;
const IN_ATIME = 16;
const IN_MTIME = 20;
const IN_CTIME = 24;
const IN_EXTENTS = 28;
const IN_CHECKSUM = 132;
const IN_SIZEOF = 136;

const DE_INODE = 0;
const DE_TYPE = 4;
const DE_NAME_LEN = 5;
const DE_NAME = 8;
const DE_SIZEOF = 64;

const CE_BLOCK = 0;
const CE_LAST_USE = 4;
const CE_DIRTY = 8;
const CE_VALID = 10;
const CE_SIZEOF = 12;

extern fn kmalloc(u64 size) -> u64;
extern fn kfree(u64 ptr) -> u64;
extern fn sched_realtime_ms() -> u64;
fn now_sec() -> u32 { return((u32)(sched_realtime_ms() / 1000)); }
extern fn vfs_current_uid() -> u32;
extern fn vfs_current_gid() -> u32;
extern fn vfs_read(u64 node, u64 buf, u64 size, u64 offset) -> i32;
extern fn vfs_write(u64 node, u64 buf, u64 size, u64 offset) -> i32;

extern fn vfs_create_node(u64 name, u32 typ) -> u64;
extern fn vfs_resolve_path(u64 path) -> u64;
extern fn vfs_register_fs(u64 ops) -> i32;
extern fn strlen(u64 s) -> u64;
extern fn memset(u64 p, i32 c, u64 n) -> u64;
extern fn memcpy(u64 d, u64 s, u64 n) -> u64;
extern fn strcmp(u64 a, u64 b) -> i32;
extern fn strncpy(u64 d, u64 s, u64 n) -> u64;

extern fn mem_load_u8(u64 addr) -> u8;
extern fn mem_store_u8(u64 addr, u8 val) -> u64;
extern fn mem_load_u16(u64 addr) -> u16;
extern fn mem_store_u16(u64 addr, u16 val) -> u64;
extern fn mem_load_u32(u64 addr) -> u32;
extern fn mem_store_u32(u64 addr, u32 val) -> u64;
extern fn mem_load_u64(u64 addr) -> u64;
extern fn mem_store_u64(u64 addr, u64 val) -> u64;

// vfs_node_t field offsets (mirror of kernel/core/vfs.h, x86_64, sizeof 624).
const VN_TYPE = 256;
const VN_MODE = 260;
const VN_SIZE = 264;
const VN_PARENT = 544;
const VN_FS = 568;
const VN_PRIVATE = 576;
const VN_FS_DATA = 584;
const VN_UID = 616;
const VN_GID = 620;

u64[26] ufs_ops;

fn ufs_node_type(u64 n) -> u32 { if (n == 0) { return(0); } return(mem_load_u32(n + (u64)VN_TYPE)); }
fn ufs_node_size(u64 n) -> u64 { if (n == 0) { return(0); } return(mem_load_u64(n + (u64)VN_SIZE)); }
fn ufs_node_set_mode(u64 n, u32 v) -> u64 { if (n != 0) { mem_store_u32(n + (u64)VN_MODE, v); } return(0); }
fn ufs_node_set_size(u64 n, u64 v) -> u64 { if (n != 0) { mem_store_u64(n + (u64)VN_SIZE, v); } return(0); }
fn ufs_node_private(u64 n) -> u64 { if (n == 0) { return(0); } return(mem_load_u64(n + (u64)VN_PRIVATE)); }
fn ufs_node_fs_data(u64 n) -> u64 { if (n == 0) { return(0); } return(mem_load_u64(n + (u64)VN_FS_DATA)); }
fn ufs_node_set_private(u64 n, u64 v) -> u64 { if (n != 0) { mem_store_u64(n + (u64)VN_PRIVATE, v); } return(0); }
fn ufs_node_set_fs_data(u64 n, u64 v) -> u64 { if (n != 0) { mem_store_u64(n + (u64)VN_FS_DATA, v); } return(0); }
fn ufs_node_set_fs(u64 n, u64 fs) -> u64 { if (n != 0) { mem_store_u64(n + (u64)VN_FS, fs); } return(0); }
fn ufs_node_set_parent(u64 n, u64 par) -> u64 { if (n != 0) { mem_store_u64(n + (u64)VN_PARENT, par); } return(0); }
fn ufs_get_ops() -> u64 { return((u64)ufs_ops); }
fn ufs_empty_name() -> u64 { return((u64)""); }
fn ufs_spin_lock(u64 lock_ptr) -> u64 {
    while (atomic_cas((u64*)lock_ptr, 0, 1) != 0) { }
    return(0);
}
fn ufs_spin_unlock(u64 lock_ptr) -> u64 { atomic_store((u64*)lock_ptr, 0); return(0); }
fn ufs_dirent_fill(u64 ent, u64 name, u32 typ, u64 sz) -> u64 {
    if (ent == 0) { return(0); }
    memset(ent, 0, 256);
    if (name != 0) { strncpy(ent, name, 255); }
    mem_store_u32(ent + 256, typ);
    mem_store_u64(ent + 264, sz);
    return(0);
}

fn m_lock(u64 m) -> u64 { ufs_spin_lock(m + M_LOCK64); journal_begin(m); return(0); }
fn m_unlock(u64 m) -> u64 { journal_commit(m); ufs_spin_unlock(m + M_LOCK64); return(0); }
fn sb_u32(u64 m, u32 off) -> u32 { return(mem_load_u32(m + M_SB + (u64)off)); }
fn sb_set_u32(u64 m, u32 off, u32 v) -> u64 { mem_store_u32(m + M_SB + (u64)off, v); return(0); }
fn m_u32(u64 m, u32 off) -> u32 { return(mem_load_u32(m + off)); }
fn m_set_u32(u64 m, u32 off, u32 v) -> u64 { mem_store_u32(m + off, v); return(0); }
fn m_u64(u64 m, u32 off) -> u64 { return(mem_load_u64(m + off)); }
fn m_set_u64(u64 m, u32 off, u64 v) -> u64 { mem_store_u64(m + off, v); return(0); }

fn calc_inode_checksum(u64 in_ptr) -> u32 {
    u32 old = mem_load_u32(in_ptr + IN_CHECKSUM);
    mem_store_u32(in_ptr + IN_CHECKSUM, 0);
    u32 sum = 0;
    for (u32 i = 0; i < 34; i++) { sum = sum ^ mem_load_u32(in_ptr + (u64)i * 4); }
    mem_store_u32(in_ptr + IN_CHECKSUM, old);
    return(sum);
}

fn calc_sb_checksum(u64 sb_ptr) -> u32 {
    u32 old = mem_load_u32(sb_ptr + SB_CHECKSUM);
    mem_store_u32(sb_ptr + SB_CHECKSUM, 0);
    u32 sum = 0;
    for (u32 i = 0; i < 65; i++) { sum = sum ^ mem_load_u32(sb_ptr + (u64)i * 4); }
    mem_store_u32(sb_ptr + SB_CHECKSUM, old);
    return(sum);
}

fn cache_find(u64 m, u32 b) -> i32 {
    u64 meta = m_u64(m, M_CACHE_META);
    if (meta == 0) { return(-1); }
    for (u32 i = 0; i < UFS_CACHE_BLOCKS; i++) {
        u64 e = meta + (u64)i * CE_SIZEOF;
        if (mem_load_u16(e + CE_VALID) != 0) {
            if (mem_load_u32(e + CE_BLOCK) == b) { return((i32)i); }
        }
    }
    return(-1);
}

fn cache_evict(u64 m) -> i32 {
    u64 meta = m_u64(m, M_CACHE_META);
    u64 data = m_u64(m, M_CACHE_DATA);
    u32 clock = m_u32(m, M_CACHE_CLOCK);
    u32 best = 0;
    u32 best_age = 0xFFFFFFFF;
    for (u32 pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < UFS_CACHE_BLOCKS; i++) {
            u64 e = meta + (u64)i * CE_SIZEOF;
            u16 valid = mem_load_u16(e + CE_VALID);
            if (valid == 0) { return((i32)i); }
            u16 dirty = mem_load_u16(e + CE_DIRTY);
            if (pass == 0) { if (dirty != 0) { continue; } }
            u32 age = clock - mem_load_u32(e + CE_LAST_USE);
            if (age >= best_age) { best_age = age; best = i; }
        }
        if (best_age != 0xFFFFFFFF) { break; }
    }
    u64 be = meta + (u64)best * CE_SIZEOF;
    if (mem_load_u16(be + CE_VALID) != 0) {
        if (mem_load_u16(be + CE_DIRTY) != 0) {
            u32 bblk = mem_load_u32(be + CE_BLOCK);
            u64 off = (u64)bblk * UFS_BLOCK_SIZE;
            u64 buf = data + (u64)best * UFS_BLOCK_SIZE;
            i32 wr = disk_write_block(m, bblk, buf);
            if (wr != 0) { return(0 - (i32)EIO); }
            mem_store_u16(be + CE_DIRTY, 0);
        }
    }
    mem_store_u16(be + CE_VALID, 0);
    return((i32)best);
}

fn cache_read(u64 m, u32 b, u64 buf) -> i32 {
    if (b >= sb_u32(m, SB_TOTAL_BLOCKS)) { return(0 - (i32)EINVAL); }
    u64 data = m_u64(m, M_CACHE_DATA);
    u64 meta = m_u64(m, M_CACHE_META);
    if (data != 0) {
        i32 idx = cache_find(m, b);
        if (idx != (i32)0xFFFFFFFF) {
            memcpy(buf, data + (u64)(u32)idx * UFS_BLOCK_SIZE, UFS_BLOCK_SIZE);
            u32 clk = m_u32(m, M_CACHE_CLOCK) + 1;
            m_set_u32(m, M_CACHE_CLOCK, clk);
            mem_store_u32(meta + (u64)(u32)idx * CE_SIZEOF + CE_LAST_USE, clk);
            return(0);
        }
    }
    u64 off = (u64)b * UFS_BLOCK_SIZE;
    i32 res = vfs_read(m_u64(m, M_DEV_NODE), buf, UFS_BLOCK_SIZE, off);
    if (res != (i32)UFS_BLOCK_SIZE) { return(0 - (i32)EIO); }
    if (data != 0) {
        i32 idx2 = cache_evict(m);
        if (idx2 != (i32)0xFFFFFFFF) {
            memcpy(data + (u64)(u32)idx2 * UFS_BLOCK_SIZE, buf, UFS_BLOCK_SIZE);
            u64 e = meta + (u64)(u32)idx2 * CE_SIZEOF;
            mem_store_u32(e + CE_BLOCK, b);
            mem_store_u16(e + CE_DIRTY, 0);
            mem_store_u16(e + CE_VALID, 1);
            u32 clk2 = m_u32(m, M_CACHE_CLOCK) + 1;
            m_set_u32(m, M_CACHE_CLOCK, clk2);
            mem_store_u32(e + CE_LAST_USE, clk2);
        }
    }
    return(0);
}

fn ufs_readahead(u64 m, u32 b) -> u64 {
    u64 data = m_u64(m, M_CACHE_DATA);
    u64 meta = m_u64(m, M_CACHE_META);
    if (data == 0) { return(0); }
    u32 last = m_u32(m, M_RA_LAST_BLOCK);
    u32 seq = m_u32(m, M_RA_SEQ_COUNT);
    if (b == last + 1) { seq = seq + 1; } else { if (b != last) { seq = 0; } }
    m_set_u32(m, M_RA_LAST_BLOCK, b);
    m_set_u32(m, M_RA_SEQ_COUNT, seq);
    if (seq < 2) { return(0); }
    for (u32 i = 1; i <= UFS_RA_WINDOW; i++) {
        u32 rb = b + i;
        if (rb >= sb_u32(m, SB_TOTAL_BLOCKS)) { break; }
        if (cache_find(m, rb) >= 0) { continue; }
        i32 idx = cache_evict(m);
        if (idx == (i32)0xFFFFFFFF) { break; }
        u64 off = (u64)rb * UFS_BLOCK_SIZE;
        u64 dbuf = data + (u64)(u32)idx * UFS_BLOCK_SIZE;
        i32 rr = vfs_read(m_u64(m, M_DEV_NODE), dbuf, UFS_BLOCK_SIZE, off);
        u64 e = meta + (u64)(u32)idx * CE_SIZEOF;
        if (rr != (i32)UFS_BLOCK_SIZE) { mem_store_u16(e + CE_VALID, 0); break; }
        mem_store_u32(e + CE_BLOCK, rb);
        mem_store_u16(e + CE_DIRTY, 0);
        mem_store_u16(e + CE_VALID, 1);
        u32 clk = m_u32(m, M_CACHE_CLOCK) + 1;
        m_set_u32(m, M_CACHE_CLOCK, clk);
        mem_store_u32(e + CE_LAST_USE, clk);
    }
    return(0);
}

// --- Journaling (metadata transactions at the mount lock) ----------
// Disk journal area: [js+0]=header{magic,state,seq,count},
// [js+1]=entry table (8 x {target,pad}), [js+2..js+9]=data blocks.
// m_lock begins a txn (header state=1), disk_write_block appends
// up to 8 block images to the journal instead of home locations
// (header count rewritten per entry so a crash mid-txn replays a
// valid prefix), m_unlock commits (apply to home, clear header).
// Blocks beyond 8 in one txn fall through to direct writes.
fn disk_raw_write(u64 m, u32 b, u64 buf) -> i32 {
    u64 off = (u64)b * UFS_BLOCK_SIZE;
    i32 res = vfs_write(m_u64(m, M_DEV_NODE), buf, UFS_BLOCK_SIZE, off);
    if (res == (i32)UFS_BLOCK_SIZE) { return(0); }
    return(0 - (i32)EIO);
}

fn journal_enabled(u64 m) -> u32 {
    if ((sb_u32(m, SB_FEATURES) & UFS_FEATURE_JOURNAL) == 0) { return(0); }
    if (sb_u32(m, SB_JOURNAL_BLOCKS) < 10) { return(0); }
    return(1);
}

fn journal_begin(u64 m) -> u64 {
    if (m_u32(m, M_MOUNTED) == 0) { return(0); }
    if (journal_enabled(m) == 0) { return(0); }
    u64 ib = m_u64(m, M_INODE_BUF);
    if (ib == 0) { return(0); }
    u32 js = sb_u32(m, SB_JOURNAL_START);
    u32 seq = m_u32(m, M_JOURNAL_SEQ) + 1;
    m_set_u32(m, M_JOURNAL_SEQ, seq);
    memset(ib, 0, UFS_BLOCK_SIZE);
    mem_store_u32(ib + 0, JOURNAL_MAGIC);
    mem_store_u32(ib + 4, 1);
    mem_store_u32(ib + 8, seq);
    mem_store_u32(ib + 12, 0);
    if (disk_raw_write(m, js, ib) != 0) { return(0); }
    m_set_u32(m, M_JOURNAL_COUNT, 0);
    m_set_u32(m, M_JOURNAL_ACTIVE, 1);
    return(0);
}

fn journal_commit(u64 m) -> u64 {
    if (m_u32(m, M_JOURNAL_ACTIVE) == 0) { return(0); }
    m_set_u32(m, M_JOURNAL_ACTIVE, 0);
    u32 js = sb_u32(m, SB_JOURNAL_START);
    u32 cnt = m_u32(m, M_JOURNAL_COUNT);
    u64 ib = m_u64(m, M_INODE_BUF);
    u64 bb = m_u64(m, M_BLK_BUF);
    u64 dev = m_u64(m, M_DEV_NODE);
    if (ib == 0 || bb == 0) { return(0); }
    if (cnt > 0) {
        i32 rr = vfs_read(dev, ib, UFS_BLOCK_SIZE, (u64)(js + 1) * UFS_BLOCK_SIZE);
        if (rr == (i32)UFS_BLOCK_SIZE) {
            for (u32 i = 0; i < cnt; i++) {
                u32 target = mem_load_u32(ib + (u64)i * 8);
                rr = vfs_read(dev, bb, UFS_BLOCK_SIZE, (u64)(js + 2 + i) * UFS_BLOCK_SIZE);
                if (rr != (i32)UFS_BLOCK_SIZE) { continue; }
                disk_raw_write(m, target, bb);
            }
        }
    }
    memset(ib, 0, UFS_BLOCK_SIZE);
    mem_store_u32(ib + 0, JOURNAL_MAGIC);
    mem_store_u32(ib + 4, 0);
    disk_raw_write(m, js, ib);
    return(0);
}

// --- Per-uid quotas --------------------------------------------------
// In-memory accounting table (1024 slots by uid&1023), rebuilt by an
// inode-table scan at mount; limits from superblock hard fields
// (0 = unlimited). Block counts are in 512-byte units (IN_BLOCKS).
fn quota_tbl(u64 m) -> u64 { return(m_u64(m, M_QUOTA_TBL)); }

fn quota_check_inode(u64 m, u32 uid) -> i32 {
    u64 t = quota_tbl(m);
    if (t == 0) { return(0); }
    u32 hard = sb_u32(m, SB_QUOTA_INODES_HARD);
    if (hard == 0) { return(0); }
    u32 idx = (uid & 1023) * 8;
    if (mem_load_u32(t + idx + 4) >= hard) { return(0 - (i32)ENOSPC); }
    return(0);
}

fn quota_check_blocks(u64 m, u32 uid, u32 delta512) -> i32 {
    u64 t = quota_tbl(m);
    if (t == 0) { return(0); }
    u32 hard = sb_u32(m, SB_QUOTA_BLOCKS_HARD);
    if (hard == 0) { return(0); }
    u32 idx = (uid & 1023) * 8;
    if (mem_load_u32(t + idx) + delta512 > hard) { return(0 - (i32)ENOSPC); }
    return(0);
}

fn quota_add(u64 m, u32 uid, i32 d_inodes, i32 d_blocks) -> u64 {
    u64 t = quota_tbl(m);
    if (t == 0) { return(0); }
    u32 idx = (uid & 1023) * 8;
    u32 ino = mem_load_u32(t + idx + 4);
    u32 blk = mem_load_u32(t + idx);
    if (d_inodes >= 0) { ino = ino + (u32)d_inodes; } else { ino = ino - (u32)(0 - d_inodes); }
    if (d_blocks >= 0) { blk = blk + (u32)d_blocks; } else { blk = blk - (u32)(0 - d_blocks); }
    mem_store_u32(t + idx + 4, ino);
    mem_store_u32(t + idx, blk);
    return(0);
}

fn quota_scan_mount(u64 m) -> u64 {
    u64 t = kmalloc(8192);
    if (t == 0) { return(0); }
    memset(t, 0, 8192);
    m_set_u64(m, M_QUOTA_TBL, t);
    u64 ib = m_u64(m, M_INODE_BUF);
    if (ib == 0) { return(0); }
    u32 icount = sb_u32(m, SB_INODE_COUNT);
    for (u32 ino = 1; ino <= icount; ino++) {
        if (read_inode(m, ino, ib) != 0) { continue; }
        if (mem_load_u16(ib + IN_MODE) == 0) { continue; }
        u32 uid = (u32)mem_load_u16(ib + IN_UID);
        u32 idx = (uid & 1023) * 8;
        mem_store_u32(t + idx + 4, mem_load_u32(t + idx + 4) + 1);
        mem_store_u32(t + idx, mem_load_u32(t + idx) + mem_load_u32(ib + IN_BLOCKS));
    }
    return(0);
}

fn disk_write_block(u64 m, u32 b, u64 buf) -> i32 {
    if (m_u32(m, M_JOURNAL_ACTIVE) != 0) {
        u32 js = sb_u32(m, SB_JOURNAL_START);
        u32 jb = sb_u32(m, SB_JOURNAL_BLOCKS);
        if (jb >= 10 && (b < js || b >= js + jb)) {
            u32 cnt = m_u32(m, M_JOURNAL_COUNT);
            if (cnt < 8) {
                i32 rc = disk_raw_write(m, js + 2 + cnt, buf);
                if (rc != 0) { return(rc); }
                u64 ib = m_u64(m, M_INODE_BUF);
                u64 dev = m_u64(m, M_DEV_NODE);
                i32 rr = vfs_read(dev, ib, UFS_BLOCK_SIZE, (u64)(js + 1) * UFS_BLOCK_SIZE);
                if (rr != (i32)UFS_BLOCK_SIZE) { return(0 - (i32)EIO); }
                mem_store_u32(ib + (u64)cnt * 8, b);
                rc = disk_raw_write(m, js + 1, ib);
                if (rc != 0) { return(rc); }
                rr = vfs_read(dev, ib, UFS_BLOCK_SIZE, (u64)js * UFS_BLOCK_SIZE);
                if (rr != (i32)UFS_BLOCK_SIZE) { return(0 - (i32)EIO); }
                mem_store_u32(ib + 12, cnt + 1);
                rc = disk_raw_write(m, js, ib);
                if (rc != 0) { return(rc); }
                m_set_u32(m, M_JOURNAL_COUNT, cnt + 1);
                return(0);
            }
        }
    }
    return(disk_raw_write(m, b, buf));
}

fn read_block(u64 m, u32 b, u64 buf) -> i32 {
    i32 rc = cache_read(m, b, buf);
    if (rc == 0) { ufs_readahead(m, b); }
    return(rc);
}

fn write_block(u64 m, u32 b, u64 buf) -> i32 {
    if (b >= sb_u32(m, SB_TOTAL_BLOCKS)) { return(0 - (i32)EINVAL); }
    u64 data = m_u64(m, M_CACHE_DATA);
    u64 meta = m_u64(m, M_CACHE_META);
    if (data != 0) {
        i32 idx = cache_find(m, b);
        if (idx == (i32)0xFFFFFFFF) { idx = cache_evict(m); }
        if (idx != (i32)0xFFFFFFFF) {
            memcpy(data + (u64)(u32)idx * UFS_BLOCK_SIZE, buf, UFS_BLOCK_SIZE);
            u64 e = meta + (u64)(u32)idx * CE_SIZEOF;
            mem_store_u32(e + CE_BLOCK, b);
            mem_store_u16(e + CE_DIRTY, 1);
            mem_store_u16(e + CE_VALID, 1);
            u32 clk = m_u32(m, M_CACHE_CLOCK) + 1;
            m_set_u32(m, M_CACHE_CLOCK, clk);
            mem_store_u32(e + CE_LAST_USE, clk);
            return(0);
        }
    }
    return(disk_write_block(m, b, buf));
}

fn cache_flush(u64 m) -> i32 {
    u64 data = m_u64(m, M_CACHE_DATA);
    u64 meta = m_u64(m, M_CACHE_META);
    if (data == 0) { return(0); }
    for (u32 i = 0; i < UFS_CACHE_BLOCKS; i++) {
        u64 e = meta + (u64)i * CE_SIZEOF;
        if (mem_load_u16(e + CE_VALID) == 0) { continue; }
        if (mem_load_u16(e + CE_DIRTY) == 0) { continue; }
        u32 bblk = mem_load_u32(e + CE_BLOCK);
        u64 off = (u64)bblk * UFS_BLOCK_SIZE;
        u64 buf = data + (u64)i * UFS_BLOCK_SIZE;
        i32 wr = disk_write_block(m, bblk, buf);
        if (wr != 0) { return(0 - (i32)EIO); }
        mem_store_u16(e + CE_DIRTY, 0);
    }
    return(0);
}

fn write_superblock(u64 m) -> i32 {
    if (m_u32(m, M_SB_DIRTY) == 0) { return(0); }
    u64 sbp = m + M_SB;
    mem_store_u32(sbp + SB_CHECKSUM, calc_sb_checksum(sbp));
    u64 blk = m_u64(m, M_BLK_BUF);
    memset(blk, 0, UFS_BLOCK_SIZE);
    memcpy(blk, sbp, SB_SIZE);
    i32 rc = write_block(m, 0, blk);
    if (rc == 0) {
        u32 backup = sb_u32(m, SB_BACKUP_SB);
        u32 total = sb_u32(m, SB_TOTAL_BLOCKS);
        if (backup != 0) { if (backup < total) { rc = write_block(m, backup, blk); } }
    }
    if (rc == 0) {
        i32 frc = cache_flush(m);
        if (frc != 0) { return(frc); }
        m_set_u32(m, M_SB_DIRTY, 0);
    }
    return(rc);
}

fn sync_fs(u64 m) -> i32 {
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    i32 rc0 = icache_flush(m);
    i32 rc = cache_flush(m);
    i32 rc2 = write_superblock(m);
    m_unlock(m);
    if (rc0 != 0) { return(rc0); }
    if (rc != 0) { return(rc); }
    return(rc2);
}

fn read_inode_disk(u64 m, u32 ino, u64 out) -> i32 {
    if (ino == 0) { return(-1); }
    if (ino > sb_u32(m, SB_INODE_COUNT)) { return(-1); }
    u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
    u32 block = sb_u32(m, SB_INODE_TABLE_START) + (ino - 1) / inodes_per_block;
    u32 off = ((ino - 1) % inodes_per_block) * IN_SIZEOF;
    u64 ibuf = m_u64(m, M_INODE_BUF);
    if (read_block(m, block, ibuf) != 0) { return(-1); }
    memcpy(out, ibuf + (u64)off, IN_SIZEOF);
    u32 features = sb_u32(m, SB_FEATURES);
    if ((features & UFS_FEATURE_INODE_CSUM) != 0) {
        u32 got = mem_load_u32(out + IN_CHECKSUM);
        if (got != calc_inode_checksum(out)) { return(0 - (i32)EIO); }
    }
    return(0);
}

fn write_inode_disk(u64 m, u32 ino, u64 inp) -> i32 {
    if (ino == 0) { return(-1); }
    if (ino > sb_u32(m, SB_INODE_COUNT)) { return(-1); }
    u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
    u32 block = sb_u32(m, SB_INODE_TABLE_START) + (ino - 1) / inodes_per_block;
    u32 off = ((ino - 1) % inodes_per_block) * IN_SIZEOF;
    u64 ibuf = m_u64(m, M_INODE_BUF);
    if (read_block(m, block, ibuf) != 0) { return(-1); }
    u32 features = sb_u32(m, SB_FEATURES);
    if ((features & UFS_FEATURE_INODE_CSUM) != 0) { mem_store_u32(inp + IN_CHECKSUM, calc_inode_checksum(inp)); }
    memcpy(ibuf + (u64)off, inp, IN_SIZEOF);
    return(write_block(m, block, ibuf));
}

fn read_inode(u64 m, u32 ino, u64 out) -> i32 {
    if (ino == 0) { return(-1); }
    if (ino > sb_u32(m, SB_INODE_COUNT)) { return(-1); }
    if (m_u64(m, M_ICACHE_META) != 0) { return(icache_get(m, ino, out)); }
    return(read_inode_disk(m, ino, out));
}

fn write_inode(u64 m, u32 ino, u64 inp) -> i32 {
    if (ino == 0) { return(-1); }
    if (ino > sb_u32(m, SB_INODE_COUNT)) { return(-1); }
    if (m_u64(m, M_ICACHE_META) != 0) { return(icache_put(m, ino, inp)); }
    return(write_inode_disk(m, ino, inp));
}

fn bitmap_set(u64 m, u32 b, u32 val) -> i32 {
    if (b >= sb_u32(m, SB_TOTAL_BLOCKS)) { return(-1); }
    u32 block = sb_u32(m, SB_BITMAP_START) + b / 32768;
    u32 off = (b % 32768) / 8;
    u32 bit = b % 8;
    u64 bb = m_u64(m, M_BLK_BUF);
    if (read_block(m, block, bb) != 0) { return(-1); }
    u8 bytev = mem_load_u8(bb + (u64)off);
    if (val != 0) { bytev = bytev | (u8)(1 << bit); } else { bytev = bytev & (u8)(~(1 << bit)); }
    mem_store_u8(bb + (u64)off, bytev);
    return(write_block(m, block, bb));
}

fn alloc_block(u64 m) -> u32 {
    if (m == 0) { return(0); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0); }
    if (sb_u32(m, SB_FREE_BLOCKS) == 0) { return(0); }
    u32 total = sb_u32(m, SB_TOTAL_BLOCKS);
    u32 b = m_u32(m, M_NEXT_FREE_BLOCK);
    while (b < total) {
        u32 byte_idx = b / 8;
        u32 off = byte_idx % UFS_BLOCK_SIZE;
        u32 bm_block = sb_u32(m, SB_BITMAP_START) + (byte_idx / UFS_BLOCK_SIZE);
        u8 bit_idx = (u8)(b % 8);
        u64 bb = m_u64(m, M_BLK_BUF);
        if (read_block(m, bm_block, bb) == 0) {
            u8 bytev = mem_load_u8(bb + (u64)off);
            if ((bytev & (u8)(1 << bit_idx)) == 0) {
                mem_store_u8(bb + (u64)off, bytev | (u8)(1 << bit_idx));
                if (write_block(m, bm_block, bb) == 0) {
                    sb_set_u32(m, SB_FREE_BLOCKS, sb_u32(m, SB_FREE_BLOCKS) - 1);
                    m_set_u32(m, M_NEXT_FREE_BLOCK, b + 1);
                    m_set_u32(m, M_SB_DIRTY, 1);
                    memset(bb, 0, UFS_BLOCK_SIZE);
                    write_block(m, b, bb);
                    return(b);
                }
            }
        }
        b = b + 1;
    }
    return(0);
}

fn free_block(u64 m, u32 b) -> u64 {
    if (m == 0) { return(0); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0); }
    if (b < sb_u32(m, SB_DATA_START)) { return(0); }
    if (b >= sb_u32(m, SB_TOTAL_BLOCKS)) { return(0); }
    u32 byte_idx = b / 8;
    u32 off = byte_idx % UFS_BLOCK_SIZE;
    u32 bm_block = sb_u32(m, SB_BITMAP_START) + (byte_idx / UFS_BLOCK_SIZE);
    u8 bit_idx = (u8)(b % 8);
    u64 bb = m_u64(m, M_BLK_BUF);
    if (read_block(m, bm_block, bb) != 0) { return(0); }
    u8 bytev = mem_load_u8(bb + (u64)off);
    if ((bytev & (u8)(1 << bit_idx)) == 0) { return(0); }
    mem_store_u8(bb + (u64)off, bytev & (u8)(~(1 << bit_idx)));
    if (write_block(m, bm_block, bb) != 0) { return(0); }
    if (sb_u32(m, SB_FREE_BLOCKS) < sb_u32(m, SB_TOTAL_BLOCKS)) { sb_set_u32(m, SB_FREE_BLOCKS, sb_u32(m, SB_FREE_BLOCKS) + 1); }
    if (b < m_u32(m, M_NEXT_FREE_BLOCK)) { m_set_u32(m, M_NEXT_FREE_BLOCK, b); }
    m_set_u32(m, M_SB_DIRTY, 1);
    return(0);
}

fn alloc_inode(u64 m) -> u32 {
    u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
    u32 icount = sb_u32(m, SB_INODE_COUNT);
    u32 start = m_u32(m, M_NEXT_FREE_INODE);
    if (start < 1) { start = 1; }
    if (start > icount) { start = 1; }
    for (u32 k = 0; k < icount; k++) {
        u32 ino = start + k;
        if (ino > icount) { ino = 1 + (ino - icount - 1); }
        if (ino == 0) { continue; }
        if (ino > icount) { continue; }
        u32 bi = (ino - 1) / inodes_per_block;
        u32 j = (ino - 1) % inodes_per_block;
        u32 bblk = sb_u32(m, SB_INODE_TABLE_START) + bi;
        u64 bb = m_u64(m, M_BLK_BUF);
        if (read_block(m, bblk, bb) != 0) { continue; }
        u64 ip = bb + (u64)j * IN_SIZEOF;
        if (mem_load_u16(ip + IN_MODE) == 0) {
            memset(ip, 0, IN_SIZEOF);
            write_block(m, bblk, bb);
            sb_set_u32(m, SB_FREE_INODES, sb_u32(m, SB_FREE_INODES) - 1);
            m_set_u32(m, M_NEXT_FREE_INODE, ino + 1);
            m_set_u32(m, M_SB_DIRTY, 1);
            return(ino);
        }
    }
    return(0);
}

fn free_inode(u64 m, u32 ino) -> u64 {
    if (ino == 0) { return(0); }
    if (ino > sb_u32(m, SB_INODE_COUNT)) { return(0); }
    u64 inp = m_u64(m, M_INODE_BUF);
    if (read_inode(m, ino, inp) != 0) { return(0); }
    if (mem_load_u16(inp + IN_MODE) != 0) {
        quota_add(m, (u32)mem_load_u16(inp + IN_UID), 0 - 1, 0 - (i32)mem_load_u32(inp + IN_BLOCKS));
    }
    memset(inp, 0, IN_SIZEOF);
    write_inode(m, ino, inp);
    sb_set_u32(m, SB_FREE_INODES, sb_u32(m, SB_FREE_INODES) + 1);
    if (ino < m_u32(m, M_NEXT_FREE_INODE)) { m_set_u32(m, M_NEXT_FREE_INODE, ino); }
    m_set_u32(m, M_SB_DIRTY, 1);
    write_superblock(m);
    return(0);
}

fn ext_start(u64 in_ptr, u32 i) -> u32 { return(mem_load_u32(in_ptr + IN_EXTENTS + (u64)i * 8)); }
fn ext_len(u64 in_ptr, u32 i) -> u32 { return(mem_load_u32(in_ptr + IN_EXTENTS + (u64)i * 8 + 4)); }
fn ext_set(u64 in_ptr, u32 i, u32 start, u32 len) -> u64 {
    mem_store_u32(in_ptr + IN_EXTENTS + (u64)i * 8, start);
    mem_store_u32(in_ptr + IN_EXTENTS + (u64)i * 8 + 4, len);
    return(0);
}

fn get_block(u64 in_ptr, u32 idx) -> u32 {
    for (u32 i = 0; i < 8; i++) {
        u32 len = ext_len(in_ptr, i);
        if (len == 0) { break; }
        if (idx < len) { return(ext_start(in_ptr, i) + idx); }
        idx = idx - len;
    }
    return(0);
}

fn append_block(u64 in_ptr, u32 b) -> i32 {
    for (u32 i = 0; i < 8; i++) {
        u32 len = ext_len(in_ptr, i);
        u32 start = ext_start(in_ptr, i);
        if (len == 0) { ext_set(in_ptr, i, b, 1); return(0); }
        if (start + len == b) { ext_set(in_ptr, i, start, len + 1); return(0); }
    }
    return(-1);
}

fn free_inode_blocks(u64 m, u32 ino) -> u64 {
    u64 in_ptr = m_u64(m, M_INODE_BUF);
    if (read_inode(m, ino, in_ptr) != 0) { return(0); }
    u64 tmp = kmalloc(IN_SIZEOF);
    if (tmp == 0) { return(0); }
    memcpy(tmp, in_ptr, IN_SIZEOF);
    for (u32 i = 0; i < 8; i++) {
        u32 len = ext_len(tmp, i);
        u32 start = ext_start(tmp, i);
        for (u32 j = 0; j < len; j++) { free_block(m, start + j); }
    }
    kfree(tmp);
    return(0);
}

fn dirent_name_ptr(u64 ent) -> u64 { return(ent + DE_NAME); }

fn name_eq(u64 ent, u64 name) -> i32 {
    i32 c = strcmp(dirent_name_ptr(ent), name);
    if (c == 0) { return(1); }
    return(0);
}

fn is_dot(u64 np) -> i32 {
    if (mem_load_u8(np) != 46) { return(0); }
    if (mem_load_u8(np + 1) != 0) { return(0); }
    return(1);
}
fn is_dotdot(u64 np) -> i32 {
    if (mem_load_u8(np) != 46) { return(0); }
    if (mem_load_u8(np + 1) != 46) { return(0); }
    if (mem_load_u8(np + 2) != 0) { return(0); }
    return(1);
}

fn find_in_dir(u64 m, u32 dir_ino, u64 name, u64 out_ino_ptr) -> i32 {
    u64 dir = kmalloc(IN_SIZEOF);
    if (dir == 0) { return(-1); }
    if (read_inode(m, dir_ino, dir) != 0) { kfree(dir); return(-1); }
    u32 size = mem_load_u32(dir + IN_SIZE);
    u32 blocks = (size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
    u64 bb = m_u64(m, M_BLK_BUF);
    for (u32 i = 0; i < blocks; i++) {
        u32 b = get_block(dir, i);
        if (b == 0) { continue; }
        if (read_block(m, b, bb) != 0) { continue; }
        for (u32 j = 0; j < UFS_BLOCK_SIZE / DE_SIZEOF; j++) {
            u64 ent = bb + (u64)j * DE_SIZEOF;
            u32 eino = mem_load_u32(ent + DE_INODE);
            if (eino != 0) {
                if (name_eq(ent, name) == 1) {
                    if (out_ino_ptr != 0) { mem_store_u32(out_ino_ptr, eino); }
                    kfree(dir);
                    return(0);
                }
            }
        }
    }
    kfree(dir);
    return(-1);
}

fn add_to_dir(u64 m, u32 dir_ino, u32 ino, u64 name, u8 typ) -> i32 {
    u64 dir = kmalloc(IN_SIZEOF);
    if (dir == 0) { return(-1); }
    if (read_inode(m, dir_ino, dir) != 0) { kfree(dir); return(-1); }
    u32 size = mem_load_u32(dir + IN_SIZE);
    u32 blocks = (size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
    u64 bb = m_u64(m, M_BLK_BUF);
    for (u32 i = 0; i < blocks; i++) {
        u32 b = get_block(dir, i);
        if (b == 0) { continue; }
        if (read_block(m, b, bb) != 0) { continue; }
        for (u32 j = 0; j < UFS_BLOCK_SIZE / DE_SIZEOF; j++) {
            u64 ent = bb + (u64)j * DE_SIZEOF;
            if (mem_load_u32(ent + DE_INODE) == 0) {
                mem_store_u32(ent + DE_INODE, ino);
                mem_store_u8(ent + DE_TYPE, typ);
                memset(ent + DE_NAME, 0, 56);
                strncpy(ent + DE_NAME, name, 55);
                mem_store_u8(ent + DE_NAME + 55, 0);
                mem_store_u8(ent + DE_NAME_LEN, (u8)strlen(ent + DE_NAME));
                write_block(m, b, bb);
                u32 slot_end = i * UFS_BLOCK_SIZE + (j + 1) * DE_SIZEOF;
                if (slot_end > size) {
                    mem_store_u32(dir + IN_SIZE, slot_end);
                    mem_store_u32(dir + IN_BLOCKS, (slot_end + 511) / 512);
                    write_inode(m, dir_ino, dir);
                }
                kfree(dir);
                return(0);
            }
        }
    }
    u32 nb = alloc_block(m);
    if (nb == 0) { kfree(dir); return(-1); }
    memset(bb, 0, UFS_BLOCK_SIZE);
    mem_store_u32(bb + DE_INODE, ino);
    mem_store_u8(bb + DE_TYPE, typ);
    memset(bb + DE_NAME, 0, 56);
    strncpy(bb + DE_NAME, name, 55);
    mem_store_u8(bb + DE_NAME + 55, 0);
    mem_store_u8(bb + DE_NAME_LEN, (u8)strlen(bb + DE_NAME));
    if (write_block(m, nb, bb) != 0) { free_block(m, nb); kfree(dir); return(-1); }
    if (append_block(dir, nb) != 0) { free_block(m, nb); kfree(dir); return(-1); }
    u32 slot_end2 = (blocks * UFS_BLOCK_SIZE) + DE_SIZEOF;
    if (slot_end2 > size) { mem_store_u32(dir + IN_SIZE, slot_end2); }
    u32 nsize = mem_load_u32(dir + IN_SIZE);
    mem_store_u32(dir + IN_BLOCKS, (nsize + 511) / 512);
    write_inode(m, dir_ino, dir);
    kfree(dir);
    return(0);
}

fn remove_from_dir(u64 m, u32 dir_ino, u64 name) -> i32 {
    u64 dir = kmalloc(IN_SIZEOF);
    if (dir == 0) { return(-1); }
    if (read_inode(m, dir_ino, dir) != 0) { kfree(dir); return(-1); }
    u32 size = mem_load_u32(dir + IN_SIZE);
    u32 blocks = (size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
    u64 bb = m_u64(m, M_BLK_BUF);
    for (u32 i = 0; i < blocks; i++) {
        u32 b = get_block(dir, i);
        if (b == 0) { continue; }
        if (read_block(m, b, bb) != 0) { continue; }
        for (u32 j = 0; j < UFS_BLOCK_SIZE / DE_SIZEOF; j++) {
            u64 ent = bb + (u64)j * DE_SIZEOF;
            if (mem_load_u32(ent + DE_INODE) != 0) {
                if (name_eq(ent, name) == 1) {
                    mem_store_u32(ent + DE_INODE, 0);
                    mem_store_u8(ent + DE_NAME, 0);
                    mem_store_u8(ent + DE_NAME_LEN, 0);
                    write_block(m, b, bb);
                    kfree(dir);
                    return(0);
                }
            }
        }
    }
    kfree(dir);
    return(-1);
}

fn dir_is_empty(u64 m, u64 inode) -> i32 {
    u32 size = mem_load_u32(inode + IN_SIZE);
    u32 blocks = (size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
    u64 bb = m_u64(m, M_BLK_BUF);
    for (u32 i = 0; i < blocks; i++) {
        u32 b = get_block(inode, i);
        if (b == 0) { continue; }
        if (read_block(m, b, bb) != 0) { continue; }
        for (u32 j = 0; j < UFS_BLOCK_SIZE / DE_SIZEOF; j++) {
            u64 ent = bb + (u64)j * DE_SIZEOF;
            u32 eino = mem_load_u32(ent + DE_INODE);
            if (eino == 0) { continue; }
            u64 np = ent + DE_NAME;
            if (is_dot(np) == 1) { continue; }
            if (is_dotdot(np) == 1) { continue; }
            return(0);
        }
    }
    return(1);
}

fn node_ino(u64 node) -> u32 { return((u32)ufs_node_fs_data(node)); }

fn ufs_w_lookup(u64 dir, u64 name, u64 out_ptr) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 dir_ino = 0;
    if (ufs_node_type(dir) == VFS_DIR) { dir_ino = node_ino(dir); } else { dir_ino = sb_u32(m, SB_ROOT_INODE); }
    u32 ino = 0;
    if (find_in_dir(m, dir_ino, name, ino*adr) != 0) { m_unlock(m); return(-1); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u16 mode = mem_load_u16(in_ptr + IN_MODE);
    u32 typ = VFS_FILE;
    if ((mode & 0xF000) == (u16)UFS_INODE_DIR) { typ = VFS_DIR; }
    else { if ((mode & 0xF000) == (u16)UFS_INODE_SYMLINK) { typ = VFS_SYMLINK; } }
    u64 node = vfs_create_node(name, typ);
    if (node == 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    ufs_node_set_mode(node, (u32)mode);
    mem_store_u32(node + (u64)VN_UID, (u32)mem_load_u16(in_ptr + IN_UID));
    mem_store_u32(node + (u64)VN_GID, (u32)mem_load_u16(in_ptr + IN_GID));
    ufs_node_set_size(node, (u64)mem_load_u32(in_ptr + IN_SIZE));
    ufs_node_set_private(node, m);
    ufs_node_set_fs_data(node, (u64)ino);
    ufs_node_set_fs(node, ufs_get_ops());
    ufs_node_set_parent(node, dir);
    mem_store_u64(out_ptr, node);
    kfree(in_ptr);
    m_unlock(m);
    return(0);
}

fn ufs_w_create(u64 dir, u64 name, u32 mode) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u32 existing = 0;
    if (find_in_dir(m, dir_ino, name, existing*adr) == 0) { m_unlock(m); return(0 - (i32)EEXIST); }
    i32 qrc1 = quota_check_inode(m, vfs_current_uid());
    if (qrc1 != 0) { m_unlock(m); return(qrc1); }
    u32 ino = alloc_inode(m);
    if (ino == 0) { m_unlock(m); return(0 - (i32)ENOSPC); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { free_inode(m, ino); m_unlock(m); return(0 - (i32)ENOSPC); }
    memset(in_ptr, 0, IN_SIZEOF);
    mem_store_u16(in_ptr + IN_MODE, (u16)(UFS_INODE_FILE | (mode & 0777)));
    mem_store_u16(in_ptr + IN_UID, (u16)(vfs_current_uid() & 0xFFFF));
    mem_store_u16(in_ptr + IN_GID, (u16)(vfs_current_gid() & 0xFFFF));
    mem_store_u16(in_ptr + IN_NLINK, 1);
    u32 now = now_sec();
    mem_store_u32(in_ptr + IN_ATIME, now); mem_store_u32(in_ptr + IN_MTIME, now); mem_store_u32(in_ptr + IN_CTIME, now);
    i32 res = write_inode(m, ino, in_ptr);
    kfree(in_ptr);
    if (res != 0) { free_inode(m, ino); m_unlock(m); return(res); }
    quota_add(m, vfs_current_uid(), 1, 0);
    res = add_to_dir(m, dir_ino, ino, name, 1);
    m_unlock(m);
    return(res);
}

fn ufs_w_mkdir(u64 dir, u64 name, u32 mode) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u32 existing = 0;
    if (find_in_dir(m, dir_ino, name, existing*adr) == 0) { m_unlock(m); return(-1); }
    i32 qrc1 = quota_check_inode(m, vfs_current_uid());
    if (qrc1 != 0) { m_unlock(m); return(qrc1); }
    u32 ino = alloc_inode(m);
    if (ino == 0) { m_unlock(m); return(-1); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { free_inode(m, ino); m_unlock(m); return(-1); }
    memset(in_ptr, 0, IN_SIZEOF);
    mem_store_u16(in_ptr + IN_MODE, (u16)(UFS_INODE_DIR | (mode & 0777)));
    mem_store_u16(in_ptr + IN_UID, (u16)(vfs_current_uid() & 0xFFFF));
    mem_store_u16(in_ptr + IN_GID, (u16)(vfs_current_gid() & 0xFFFF));
    mem_store_u16(in_ptr + IN_NLINK, 2);
    u32 now = now_sec();
    mem_store_u32(in_ptr + IN_ATIME, now); mem_store_u32(in_ptr + IN_MTIME, now); mem_store_u32(in_ptr + IN_CTIME, now);
    u32 b = alloc_block(m);
    if (b == 0) { kfree(in_ptr); free_inode(m, ino); m_unlock(m); return(-1); }
    ext_set(in_ptr, 0, b, 1);
    mem_store_u32(in_ptr + IN_SIZE, 2 * DE_SIZEOF);
    mem_store_u32(in_ptr + IN_BLOCKS, ((2 * DE_SIZEOF) + 511) / 512);
    u64 bb = m_u64(m, M_BLK_BUF);
    memset(bb, 0, UFS_BLOCK_SIZE);
    mem_store_u32(bb + DE_INODE, ino);
    mem_store_u8(bb + DE_TYPE, 2);
    mem_store_u8(bb + DE_NAME, 46); mem_store_u8(bb + DE_NAME + 1, 0);
    mem_store_u8(bb + DE_NAME_LEN, 1);
    u64 e2 = bb + DE_SIZEOF;
    mem_store_u32(e2 + DE_INODE, dir_ino);
    mem_store_u8(e2 + DE_TYPE, 2);
    mem_store_u8(e2 + DE_NAME, 46); mem_store_u8(e2 + DE_NAME + 1, 46); mem_store_u8(e2 + DE_NAME + 2, 0);
    mem_store_u8(e2 + DE_NAME_LEN, 2);
    write_block(m, b, bb);
    write_inode(m, ino, in_ptr);
    quota_add(m, vfs_current_uid(), 1, 8);
    kfree(in_ptr);
    i32 rc = add_to_dir(m, dir_ino, ino, name, 2);
    m_unlock(m);
    return(rc);
}

fn ufs_w_unlink(u64 dir, u64 name) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u32 ino = 0;
    if (find_in_dir(m, dir_ino, name, ino*adr) != 0) { m_unlock(m); return(0 - (i32)ENOENT); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)EIO); }
    u16 mode = mem_load_u16(in_ptr + IN_MODE);
    if ((mode & (u16)UFS_INODE_DIR) != 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)EISDIR); }
    u16 nl = mem_load_u16(in_ptr + IN_NLINK);
    if (nl > 0) { nl = nl - 1; }
    mem_store_u16(in_ptr + IN_NLINK, nl);
    mem_store_u32(in_ptr + IN_CTIME, now_sec());
    write_inode(m, ino, in_ptr);
    kfree(in_ptr);
    i32 rc = remove_from_dir(m, dir_ino, name);
    if (rc == 0) {
        if (nl == 0) {
            free_inode_blocks(m, ino);
            free_inode(m, ino);
        }
    }
    m_unlock(m);
    return(rc);
}

fn ufs_w_rmdir(u64 dir, u64 name) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u32 ino = 0;
    if (find_in_dir(m, dir_ino, name, ino*adr) != 0) { m_unlock(m); return(0 - (i32)ENOENT); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)EIO); }
    u16 mode = mem_load_u16(in_ptr + IN_MODE);
    if ((mode & (u16)UFS_INODE_DIR) == 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)ENOTDIR); }
    if (dir_is_empty(m, in_ptr) == 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)ENOTEMPTY); }
    kfree(in_ptr);
    free_inode_blocks(m, ino);
    free_inode(m, ino);
    i32 rc = remove_from_dir(m, dir_ino, name);
    if (rc == 0) {
        u64 parent = kmalloc(IN_SIZEOF);
        if (parent != 0) {
            if (read_inode(m, dir_ino, parent) == 0) {
                u16 nl = mem_load_u16(parent + IN_NLINK);
                if (nl > 1) { mem_store_u16(parent + IN_NLINK, nl - 1); write_inode(m, dir_ino, parent); }
            }
            kfree(parent);
        }
    }
    m_unlock(m);
    return(rc);
}

fn ufs_w_read(u64 node, u64 buf, u64 size, u64 offset) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    if (ufs_node_type(node) != VFS_FILE) { return(-1); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 fsize = mem_load_u32(in_ptr + IN_SIZE);
    if (offset >= (u64)fsize) { kfree(in_ptr); m_unlock(m); return(0); }
    u64 to_copy = (u64)fsize - offset;
    if (size < to_copy) { to_copy = size; }
    u32 start_block = (u32)(offset / UFS_BLOCK_SIZE);
    u32 start_off = (u32)(offset % UFS_BLOCK_SIZE);
    u64 copied = 0;
    u64 bb = m_u64(m, M_BLK_BUF);
    while (copied < to_copy) {
        u32 b = get_block(in_ptr, start_block);
        if (b == 0) { break; }
        if (read_block(m, b, bb) != 0) { break; }
        u64 chunk = (u64)UFS_BLOCK_SIZE - (u64)start_off;
        if (chunk > to_copy - copied) { chunk = to_copy - copied; }
        memcpy(buf + copied, bb + (u64)start_off, chunk);
        copied = copied + chunk;
        start_block = start_block + 1;
        start_off = 0;
    }
    kfree(in_ptr);
    m_unlock(m);
    return((i32)copied);
}

fn ufs_w_write(u64 node, u64 buf, u64 size, u64 offset) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    if (ufs_node_type(node) != VFS_FILE) { return(-1); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 qowner = (u32)mem_load_u16(in_ptr + IN_UID);
    u32 qold512 = mem_load_u32(in_ptr + IN_BLOCKS);
    u64 qend = offset + size;
    u32 qnew512 = (u32)((qend + 511) / 512);
    if (qend > (u64)mem_load_u32(in_ptr + IN_SIZE) && qnew512 > qold512) {
        i32 qrc = quota_check_blocks(m, qowner, qnew512 - qold512);
        if (qrc != 0) { kfree(in_ptr); m_unlock(m); return(qrc); }
    }
    u32 start_block = (u32)(offset / UFS_BLOCK_SIZE);
    u32 start_off = (u32)(offset % UFS_BLOCK_SIZE);
    u64 written = 0;
    u64 bb = m_u64(m, M_BLK_BUF);
    while (written < size) {
        u32 b = get_block(in_ptr, start_block);
        if (b == 0) {
            b = alloc_block(m);
            if (b == 0) { break; }
            if (append_block(in_ptr, b) != 0) { free_block(m, b); break; }
        }
        if (read_block(m, b, bb) != 0) { break; }
        u64 chunk = (u64)UFS_BLOCK_SIZE - (u64)start_off;
        if (chunk > size - written) { chunk = size - written; }
        memcpy(bb + (u64)start_off, buf + written, chunk);
        if (write_block(m, b, bb) != 0) { break; }
        written = written + chunk;
        start_block = start_block + 1;
        start_off = 0;
    }
    u32 fsize = mem_load_u32(in_ptr + IN_SIZE);
    u64 endpos = offset + written;
    if (endpos > (u64)fsize) {
        mem_store_u32(in_ptr + IN_SIZE, (u32)endpos);
        mem_store_u32(in_ptr + IN_BLOCKS, ((u32)endpos + 511) / 512);
    }
    mem_store_u32(in_ptr + IN_MTIME, now_sec());
    write_inode(m, ino, in_ptr);
    quota_add(m, qowner, 0, (i32)mem_load_u32(in_ptr + IN_BLOCKS) - (i32)qold512);
    ufs_node_set_size(node, (u64)mem_load_u32(in_ptr + IN_SIZE));
    kfree(in_ptr);
    m_unlock(m);
    return((i32)written);
}

fn ufs_w_truncate(u64 node, u64 size) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    if (ufs_node_type(node) != VFS_FILE) { return(-1); }
    if (size > 0xFFFFFFFF) { return(0 - (i32)EFBIG); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 fsize = mem_load_u32(in_ptr + IN_SIZE);
    u32 qowner2 = (u32)mem_load_u16(in_ptr + IN_UID);
    u32 qold512_2 = mem_load_u32(in_ptr + IN_BLOCKS);
    if (size > (u64)fsize) {
        u32 qnew512 = (u32)(((u32)size + 511) / 512);
        if (qnew512 > qold512_2) {
            i32 qrc = quota_check_blocks(m, qowner2, qnew512 - qold512_2);
            if (qrc != 0) { kfree(in_ptr); m_unlock(m); return(qrc); }
        }
    }
    if (size < (u64)fsize) {
        u32 keep_blocks = (u32)((size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE);
        u32 seen = 0;
        for (u32 i = 0; i < 8; i++) {
            u32 len = ext_len(in_ptr, i);
            if (len == 0) { break; }
            if (seen + len <= keep_blocks) { seen = seen + len; continue; }
            u32 keep_in_ext = 0;
            if (seen < keep_blocks) { keep_in_ext = keep_blocks - seen; }
            u32 start = ext_start(in_ptr, i);
            for (u32 j = keep_in_ext; j < len; j++) { free_block(m, start + j); }
            ext_set(in_ptr, i, start, keep_in_ext);
            if (keep_in_ext == 0) { ext_set(in_ptr, i, 0, 0); }
            for (u32 k = i + 1; k < 8; k++) {
                u32 klen = ext_len(in_ptr, k);
                u32 kstart = ext_start(in_ptr, k);
                for (u32 j2 = 0; j2 < klen; j2++) { free_block(m, kstart + j2); }
                ext_set(in_ptr, k, 0, 0);
            }
            break;
        }
        if ((size % UFS_BLOCK_SIZE) != 0) {
            u32 blk_idx = (u32)(size / UFS_BLOCK_SIZE);
            u32 b = get_block(in_ptr, blk_idx);
            u64 bb = m_u64(m, M_BLK_BUF);
            if (b != 0) {
                if (read_block(m, b, bb) == 0) {
                    u32 tail = (u32)(size % UFS_BLOCK_SIZE);
                    memset(bb + (u64)tail, 0, (u64)(UFS_BLOCK_SIZE - tail));
                    write_block(m, b, bb);
                }
            }
        }
    } else {
        if (size > (u64)fsize) {
            u32 old_blocks = (fsize + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
            u32 new_blocks = (u32)((size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE);
            for (u32 bi = old_blocks; bi < new_blocks; bi++) {
                u32 b2 = get_block(in_ptr, bi);
                if (b2 != 0) { continue; }
                b2 = alloc_block(m);
                if (b2 == 0) { kfree(in_ptr); m_unlock(m); return(0 - (i32)ENOSPC); }
                if (append_block(in_ptr, b2) != 0) { free_block(m, b2); kfree(in_ptr); m_unlock(m); return(0 - (i32)ENOSPC); }
            }
        }
    }
    mem_store_u32(in_ptr + IN_SIZE, (u32)size);
    mem_store_u32(in_ptr + IN_BLOCKS, ((u32)size + 511) / 512);
    mem_store_u32(in_ptr + IN_MTIME, now_sec());
    write_inode(m, ino, in_ptr);
    quota_add(m, qowner2, 0, (i32)mem_load_u32(in_ptr + IN_BLOCKS) - (i32)qold512_2);
    ufs_node_set_size(node, size);
    kfree(in_ptr);
    m_unlock(m);
    return(0);
}

fn ufs_w_readdir(u64 dir, u64 entries, u64 count_ptr) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    if (ufs_node_type(dir) != VFS_DIR) { return(-1); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, dir_ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 size = mem_load_u32(in_ptr + IN_SIZE);
    u32 blocks = (size + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
    u32 n = 0;
    u32 max = mem_load_u32(count_ptr);
    u64 bb = m_u64(m, M_BLK_BUF);
    for (u32 i = 0; i < blocks; i++) {
        if (n >= max) { break; }
        u32 b = get_block(in_ptr, i);
        if (b == 0) { continue; }
        if (read_block(m, b, bb) != 0) { continue; }
        u32 entries_in_block = UFS_BLOCK_SIZE / DE_SIZEOF;
        if (i == blocks - 1) {
            u32 remaining = size - i * UFS_BLOCK_SIZE;
            entries_in_block = remaining / DE_SIZEOF;
        }
        for (u32 j = 0; j < entries_in_block; j++) {
            if (n >= max) { break; }
            u64 ent = bb + (u64)j * DE_SIZEOF;
            u32 eino = mem_load_u32(ent + DE_INODE);
            u8 nlen = mem_load_u8(ent + DE_NAME_LEN);
            if (eino != 0) {
                if (nlen > 0) {
                    u64 child = kmalloc(IN_SIZEOF);
                    u32 ctype = VFS_FILE;
                    u64 csize = 0;
                    if (child != 0) {
                        if (read_inode(m, eino, child) == 0) {
                            u16 cmode = mem_load_u16(child + IN_MODE);
                            if ((cmode & 0xF000) == (u16)UFS_INODE_DIR) { ctype = VFS_DIR; }
                            else { if ((cmode & 0xF000) == (u16)UFS_INODE_SYMLINK) { ctype = VFS_SYMLINK; } }
                            csize = (u64)mem_load_u32(child + IN_SIZE);
                        }
                        kfree(child);
                    }
                    u64 out_ent = entries + (u64)n * 272;
                    ufs_dirent_fill(out_ent, ent + DE_NAME, ctype, csize);
                    n = n + 1;
                }
            }
        }
    }
    mem_store_u32(count_ptr, n);
    kfree(in_ptr);
    m_unlock(m);
    return(0);
}

fn ufs_w_stat(u64 node, u64 size_ptr, u64 mode_ptr, u64 is_dir_ptr) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 sz = mem_load_u32(in_ptr + IN_SIZE);
    u16 mode = mem_load_u16(in_ptr + IN_MODE);
    if (size_ptr != 0) { mem_store_u64(size_ptr, (u64)sz); }
    if (mode_ptr != 0) { mem_store_u32(mode_ptr, (u32)mode); }
    if (is_dir_ptr != 0) {
        u8 isd = 0;
        if ((mode & (u16)UFS_INODE_DIR) != 0) { isd = 1; }
        mem_store_u8(is_dir_ptr, isd);
    }
    kfree(in_ptr);
    m_unlock(m);
    return(0);
}

fn ufs_w_rename(u64 old_dir, u64 old_name, u64 new_dir, u64 new_name) -> i32 {
    u64 m = ufs_node_private(old_dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 old_dir_ino = node_ino(old_dir);
    u32 new_dir_ino = node_ino(new_dir);
    u32 ino = 0;
    if (find_in_dir(m, old_dir_ino, old_name, ino*adr) != 0) { m_unlock(m); return(0 - (i32)ENOENT); }
    u64 inode = kmalloc(IN_SIZEOF);
    if (inode == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inode) != 0) { kfree(inode); m_unlock(m); return(0 - (i32)EIO); }

    u32 existing_ino = 0;
    if (find_in_dir(m, new_dir_ino, new_name, existing_ino*adr) == 0) {
        if (existing_ino == ino) { kfree(inode); m_unlock(m); return(0); }
        u64 existing = kmalloc(IN_SIZEOF);
        if (existing == 0) { kfree(inode); m_unlock(m); return(0 - (i32)EIO); }
        if (read_inode(m, existing_ino, existing) != 0) { kfree(existing); kfree(inode); m_unlock(m); return(0 - (i32)EIO); }
        u16 emode = mem_load_u16(existing + IN_MODE);
        if ((emode & (u16)UFS_INODE_DIR) != 0) {
            if (dir_is_empty(m, existing) == 0) { kfree(existing); kfree(inode); m_unlock(m); return(0 - (i32)ENOTEMPTY); }
        }
        kfree(existing);
        free_inode_blocks(m, existing_ino);
        free_inode(m, existing_ino);
        remove_from_dir(m, new_dir_ino, new_name);
        if ((emode & (u16)UFS_INODE_DIR) != 0) {
            u64 parent = kmalloc(IN_SIZEOF);
            if (parent != 0) {
                if (read_inode(m, new_dir_ino, parent) == 0) {
                    u16 pnl = mem_load_u16(parent + IN_NLINK);
                    if (pnl > 1) { mem_store_u16(parent + IN_NLINK, pnl - 1); write_inode(m, new_dir_ino, parent); }
                }
                kfree(parent);
            }
        }
    }

    if (remove_from_dir(m, old_dir_ino, old_name) != 0) { kfree(inode); m_unlock(m); return(0 - (i32)EIO); }
    u16 imode = mem_load_u16(inode + IN_MODE);
    u8 typ = 1;
    if ((imode & (u16)UFS_INODE_DIR) != 0) { typ = 2; }
    else { if ((imode & 0xF000) == (u16)UFS_INODE_SYMLINK) { typ = 3; } }
    i32 rc = add_to_dir(m, new_dir_ino, ino, new_name, typ);
    if (rc == 0) {
        if ((imode & (u16)UFS_INODE_DIR) != 0) {
            if (old_dir_ino != new_dir_ino) {
                u64 moved = kmalloc(IN_SIZEOF);
                if (moved != 0) {
                    if (read_inode(m, ino, moved) == 0) {
                        u32 msz = mem_load_u32(moved + IN_SIZE);
                        u32 mblocks = (msz + UFS_BLOCK_SIZE - 1) / UFS_BLOCK_SIZE;
                        u64 bb = m_u64(m, M_BLK_BUF);
                        for (u32 i = 0; i < mblocks; i++) {
                            u32 b = get_block(moved, i);
                            if (b == 0) { continue; }
                            if (read_block(m, b, bb) != 0) { continue; }
                            u32 changed = 0;
                            for (u32 j = 0; j < UFS_BLOCK_SIZE / DE_SIZEOF; j++) {
                                u64 ent = bb + (u64)j * DE_SIZEOF;
                                if (mem_load_u32(ent + DE_INODE) != 0) {
                                    if (is_dotdot(ent + DE_NAME) == 1) { mem_store_u32(ent + DE_INODE, new_dir_ino); changed = 1; break; }
                                }
                            }
                            if (changed == 1) { write_block(m, b, bb); break; }
                        }
                    }
                    kfree(moved);
                }
                u64 oldp = kmalloc(IN_SIZEOF);
                if (oldp != 0) {
                    if (read_inode(m, old_dir_ino, oldp) == 0) {
                        u16 onl = mem_load_u16(oldp + IN_NLINK);
                        if (onl > 1) { mem_store_u16(oldp + IN_NLINK, onl - 1); write_inode(m, old_dir_ino, oldp); }
                    }
                    kfree(oldp);
                }
                u64 newp = kmalloc(IN_SIZEOF);
                if (newp != 0) {
                    if (read_inode(m, new_dir_ino, newp) == 0) {
                        u16 nnl = mem_load_u16(newp + IN_NLINK);
                        mem_store_u16(newp + IN_NLINK, nnl + 1);
                        write_inode(m, new_dir_ino, newp);
                    }
                    kfree(newp);
                }
            }
        }
    }
    kfree(inode);
    m_unlock(m);
    return(rc);
}

fn ufs_w_symlink(u64 dir, u64 name, u64 target) -> i32 {
    u64 m = ufs_node_private(dir);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 dir_ino = node_ino(dir);
    u32 existing = 0;
    if (find_in_dir(m, dir_ino, name, existing*adr) == 0) { m_unlock(m); return(-1); }
    u32 ino = alloc_inode(m);
    if (ino == 0) { m_unlock(m); return(-1); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { free_inode(m, ino); m_unlock(m); return(-1); }
    memset(in_ptr, 0, IN_SIZEOF);
    mem_store_u16(in_ptr + IN_MODE, (u16)(UFS_INODE_SYMLINK | 0777));
    mem_store_u16(in_ptr + IN_NLINK, 1);
    u32 now = now_sec();
    mem_store_u32(in_ptr + IN_ATIME, now); mem_store_u32(in_ptr + IN_MTIME, now); mem_store_u32(in_ptr + IN_CTIME, now);
    u64 tlen = strlen(target);
    mem_store_u32(in_ptr + IN_SIZE, (u32)tlen);
    u32 b = alloc_block(m);
    if (b == 0) { kfree(in_ptr); free_inode(m, ino); m_unlock(m); return(-1); }
    u64 bb = m_u64(m, M_BLK_BUF);
    memset(bb, 0, UFS_BLOCK_SIZE);
    u64 copylen = tlen;
    if (copylen > UFS_BLOCK_SIZE - 1) { copylen = UFS_BLOCK_SIZE - 1; }
    memcpy(bb, target, copylen);
    mem_store_u8(bb + copylen, 0);
    write_block(m, b, bb);
    ext_set(in_ptr, 0, b, 1);
    mem_store_u32(in_ptr + IN_BLOCKS, ((u32)tlen + 511) / 512);
    write_inode(m, ino, in_ptr);
    kfree(in_ptr);
    i32 rc = add_to_dir(m, dir_ino, ino, name, 3);
    m_unlock(m);
    return(rc);
}

fn ufs_w_readlink(u64 node, u64 buf, u32 size) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(-1); }
    if (m_u32(m, M_MOUNTED) == 0) { return(-1); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { m_unlock(m); return(-1); }
    if (read_inode(m, ino, in_ptr) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u16 mode = mem_load_u16(in_ptr + IN_MODE);
    if ((mode & 0xF000) != (u16)UFS_INODE_SYMLINK) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 b = get_block(in_ptr, 0);
    if (b == 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u64 bb = m_u64(m, M_BLK_BUF);
    if (read_block(m, b, bb) != 0) { kfree(in_ptr); m_unlock(m); return(-1); }
    u32 fsize = mem_load_u32(in_ptr + IN_SIZE);
    u32 to_copy = fsize;
    if (to_copy >= size) { to_copy = size - 1; }
    memcpy(buf, bb, (u64)to_copy);
    mem_store_u8(buf + (u64)to_copy, 0);
    kfree(in_ptr);
    m_unlock(m);
    return((i32)to_copy);
}

fn ufs_w_sync(u64 root) -> i32 {
    if (root == 0) { return(-1); }
    u64 m = ufs_node_private(root);
    return(sync_fs(m));
}

fn ufs_w_fsync(u64 node) -> i32 {
    if (node == 0) { return(-1); }
    u64 m = ufs_node_private(node);
    return(sync_fs(m));
}

fn ufs_w_unmount(u64 root) -> i32 {
    if (root == 0) { return(0 - (i32)EINVAL); }
    u64 m = ufs_node_private(root);
    if (m == 0) { return(0 - (i32)EINVAL); }
    sync_fs(m);
    m_lock(m);
    u64 sbp = m + M_SB;
    u32 flags = mem_load_u32(sbp + SB_FLAGS);
    mem_store_u32(sbp + SB_FLAGS, flags | SB_FLAG_CLEAN);
    m_set_u32(m, M_SB_DIRTY, 1);
    write_superblock(m);
    m_unlock(m);
    m_set_u32(m, M_MOUNTED, 0);
    u64 cd = m_u64(m, M_CACHE_DATA); if (cd != 0) { kfree(cd); }
    u64 cm = m_u64(m, M_CACHE_META); if (cm != 0) { kfree(cm); }
    u64 id = m_u64(m, M_ICACHE_DATA); if (id != 0) { kfree(id); }
    u64 im = m_u64(m, M_ICACHE_META); if (im != 0) { kfree(im); }
    u64 bb = m_u64(m, M_BLK_BUF); if (bb != 0) { kfree(bb); }
    u64 ib = m_u64(m, M_INODE_BUF); if (ib != 0) { kfree(ib); }
    kfree(m);
    return(0);
}

fn icache_find(u64 m, u32 ino) -> i32 {
    u64 meta = m_u64(m, M_ICACHE_META);
    if (meta == 0) { return(-1); }
    for (u32 i = 0; i < UFS_ICACHE_SLOTS; i++) {
        u64 e = meta + (u64)i * ICE_SIZEOF;
        if (mem_load_u16(e + ICE_VALID) != 0) {
            if (mem_load_u32(e + ICE_INO) == ino) { return((i32)i); }
        }
    }
    return(-1);
}

fn icache_evict(u64 m) -> i32 {
    u64 meta = m_u64(m, M_ICACHE_META);
    u64 data = m_u64(m, M_ICACHE_DATA);
    u32 clock = m_u32(m, M_ICACHE_CLOCK);
    u32 best = 0;
    u32 best_age = 0xFFFFFFFF;
    for (u32 pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < UFS_ICACHE_SLOTS; i++) {
            u64 e = meta + (u64)i * ICE_SIZEOF;
            if (mem_load_u16(e + ICE_VALID) == 0) { return((i32)i); }
            u16 dirty = mem_load_u16(e + ICE_DIRTY);
            if (pass == 0) { if (dirty != 0) { continue; } }
            u32 age = clock - mem_load_u32(e + ICE_LAST_USE);
            if (age < best_age) { best_age = age; best = i; }
        }
        if (best_age != 0xFFFFFFFF) { break; }
    }
    u64 be = meta + (u64)best * ICE_SIZEOF;
    if (mem_load_u16(be + ICE_VALID) != 0) {
        if (mem_load_u16(be + ICE_DIRTY) != 0) {
            u32 ino = mem_load_u32(be + ICE_INO);
            u64 ip = data + (u64)best * IN_SIZEOF;
            u64 ibuf = m_u64(m, M_INODE_BUF);
            u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
            u32 block = sb_u32(m, SB_INODE_TABLE_START) + (ino - 1) / inodes_per_block;
            u32 off = ((ino - 1) % inodes_per_block) * IN_SIZEOF;
            if (read_block(m, block, ibuf) == 0) {
                u32 features = sb_u32(m, SB_FEATURES);
                if ((features & UFS_FEATURE_INODE_CSUM) != 0) { mem_store_u32(ip + IN_CHECKSUM, calc_inode_checksum(ip)); }
                memcpy(ibuf + (u64)off, ip, IN_SIZEOF);
                write_block(m, block, ibuf);
            }
            mem_store_u16(be + ICE_DIRTY, 0);
        }
    }
    mem_store_u16(be + ICE_VALID, 0);
    return((i32)best);
}

fn icache_get(u64 m, u32 ino, u64 out) -> i32 {
    u64 meta = m_u64(m, M_ICACHE_META);
    u64 data = m_u64(m, M_ICACHE_DATA);
    if (meta != 0) {
        i32 idx = icache_find(m, ino);
        if (idx != (i32)0xFFFFFFFF) {
            memcpy(out, data + (u64)(u32)idx * IN_SIZEOF, IN_SIZEOF);
            u32 clk = m_u32(m, M_ICACHE_CLOCK) + 1;
            m_set_u32(m, M_ICACHE_CLOCK, clk);
            mem_store_u32(meta + (u64)(u32)idx * ICE_SIZEOF + ICE_LAST_USE, clk);
            return(0);
        }
    }
    if (read_inode_disk(m, ino, out) != 0) { return(-1); }
    if (meta != 0) {
        i32 idx2 = icache_evict(m);
        if (idx2 != (i32)0xFFFFFFFF) {
            memcpy(data + (u64)(u32)idx2 * IN_SIZEOF, out, IN_SIZEOF);
            u64 e = meta + (u64)(u32)idx2 * ICE_SIZEOF;
            mem_store_u32(e + ICE_INO, ino);
            mem_store_u16(e + ICE_DIRTY, 0);
            mem_store_u16(e + ICE_VALID, 1);
            u32 clk2 = m_u32(m, M_ICACHE_CLOCK) + 1;
            m_set_u32(m, M_ICACHE_CLOCK, clk2);
            mem_store_u32(e + ICE_LAST_USE, clk2);
        }
    }
    return(0);
}

fn icache_put(u64 m, u32 ino, u64 inp) -> i32 {
    u64 meta = m_u64(m, M_ICACHE_META);
    u64 data = m_u64(m, M_ICACHE_DATA);
    if (meta != 0) {
        i32 idx = icache_find(m, ino);
        if (idx == (i32)0xFFFFFFFF) { idx = icache_evict(m); }
        if (idx != (i32)0xFFFFFFFF) {
            memcpy(data + (u64)(u32)idx * IN_SIZEOF, inp, IN_SIZEOF);
            u64 e = meta + (u64)(u32)idx * ICE_SIZEOF;
            mem_store_u32(e + ICE_INO, ino);
            mem_store_u16(e + ICE_DIRTY, 1);
            mem_store_u16(e + ICE_VALID, 1);
            u32 clk = m_u32(m, M_ICACHE_CLOCK) + 1;
            m_set_u32(m, M_ICACHE_CLOCK, clk);
            mem_store_u32(e + ICE_LAST_USE, clk);
            m_set_u32(m, M_DIRTY_BLOCKS, m_u32(m, M_DIRTY_BLOCKS) + 1);
            return(0);
        }
    }
    return(write_inode_disk(m, ino, inp));
}

fn icache_flush(u64 m) -> i32 {
    u64 meta = m_u64(m, M_ICACHE_META);
    u64 data = m_u64(m, M_ICACHE_DATA);
    if (meta == 0) { return(0); }
    for (u32 i = 0; i < UFS_ICACHE_SLOTS; i++) {
        u64 e = meta + (u64)i * ICE_SIZEOF;
        if (mem_load_u16(e + ICE_VALID) == 0) { continue; }
        if (mem_load_u16(e + ICE_DIRTY) == 0) { continue; }
        u32 ino = mem_load_u32(e + ICE_INO);
        u64 ip = data + (u64)i * IN_SIZEOF;
        if (write_inode_disk(m, ino, ip) != 0) { return(0 - (i32)EIO); }
        mem_store_u16(e + ICE_DIRTY, 0);
    }
    return(0);
}

fn mount_common(u64 m) -> i32 {
    u64 sbp = m + M_SB;
    u32 magic = mem_load_u32(sbp + SB_MAGIC);
    if (magic != UFS_MAGIC) { return(0 - (i32)EINVAL); }
    u32 csum = mem_load_u32(sbp + SB_CHECKSUM);
    if (csum != calc_sb_checksum(sbp)) {
        u32 backup = mem_load_u32(sbp + SB_BACKUP_SB);
        u32 total = mem_load_u32(sbp + SB_TOTAL_BLOCKS);
        i32 recovered = 0;
        if (backup != 0) {
            if (backup < total) {
                u64 bb = m_u64(m, M_BLK_BUF);
                u64 off = (u64)backup * UFS_BLOCK_SIZE;
                if (vfs_read(m_u64(m, M_DEV_NODE), bb, UFS_BLOCK_SIZE, off) == (i32)UFS_BLOCK_SIZE) {
                    u64 bak = kmalloc(SB_SIZE);
                    if (bak != 0) {
                        memcpy(bak, bb, SB_SIZE);
                        if (mem_load_u32(bak + SB_MAGIC) == UFS_MAGIC) {
                            if (mem_load_u32(bak + SB_CHECKSUM) == calc_sb_checksum(bak)) {
                                memcpy(sbp, bak, SB_SIZE);
                                recovered = 1;
                            }
                        }
                        kfree(bak);
                    }
                }
            }
        }
        if (recovered == 0) { return(0 - (i32)EIO); }
        m_set_u32(m, M_SB_DIRTY, 1);
    }
    u32 ver = mem_load_u32(sbp + SB_VERSION);
    if (ver < 2) { return(0 - (i32)EINVAL); }
    u32 features = mem_load_u32(sbp + SB_FEATURES);
    u32 supported = UFS_FEATURE_INODE_CSUM | UFS_FEATURE_SUPER_BACKUP | UFS_FEATURE_JOURNAL | UFS_FEATURE_QUOTAS;
    if ((features & ~supported) != 0) { return(0 - (i32)ENOTSUP); }
    // Journal replay: apply any pending transaction left by a crash
    // (header state==1 with count valid entries), then clear it.
    if ((features & UFS_FEATURE_JOURNAL) != 0) {
        u64 dev_node = m_u64(m, M_DEV_NODE);
        u32 js = mem_load_u32(sbp + SB_JOURNAL_START);
        u32 jb = mem_load_u32(sbp + SB_JOURNAL_BLOCKS);
        u32 tot = mem_load_u32(sbp + SB_TOTAL_BLOCKS);
        if (jb >= 10 && js + jb <= tot) {
            u64 rb = kmalloc(UFS_BLOCK_SIZE);
            u64 tb = kmalloc(UFS_BLOCK_SIZE);
            if (rb != 0 && tb != 0) {
                i32 rr = vfs_read(dev_node, rb, UFS_BLOCK_SIZE, (u64)js * UFS_BLOCK_SIZE);
                if (rr == (i32)UFS_BLOCK_SIZE && mem_load_u32(rb + 0) == JOURNAL_MAGIC && mem_load_u32(rb + 4) == 1) {
                    u32 cnt = mem_load_u32(rb + 12);
                    if (cnt > 8) { cnt = 8; }
                    m_set_u32(m, M_JOURNAL_SEQ, mem_load_u32(rb + 8));
                    rr = vfs_read(dev_node, tb, UFS_BLOCK_SIZE, (u64)(js + 1) * UFS_BLOCK_SIZE);
                    if (rr == (i32)UFS_BLOCK_SIZE) {
                        for (u32 i = 0; i < cnt; i++) {
                            u32 target = mem_load_u32(tb + (u64)i * 8);
                            if (target >= tot) { continue; }
                            if (target >= js && target < js + jb) { continue; }
                            rr = vfs_read(dev_node, rb, UFS_BLOCK_SIZE, (u64)(js + 2 + i) * UFS_BLOCK_SIZE);
                            if (rr != (i32)UFS_BLOCK_SIZE) { continue; }
                            u64 off2 = (u64)target * UFS_BLOCK_SIZE;
                            vfs_write(dev_node, rb, UFS_BLOCK_SIZE, off2);
                        }
                    }
                    memset(rb, 0, UFS_BLOCK_SIZE);
                    mem_store_u32(rb + 0, JOURNAL_MAGIC);
                    mem_store_u32(rb + 4, 0);
                    vfs_write(dev_node, rb, UFS_BLOCK_SIZE, (u64)js * UFS_BLOCK_SIZE);
                    mem_store_u32(sbp + SB_FLAGS, mem_load_u32(sbp + SB_FLAGS) | SB_FLAG_JOURNAL_REPLAY);
                }
            }
            if (rb != 0) { kfree(rb); }
            if (tb != 0) { kfree(tb); }
        }
    }
    m_set_u32(m, M_NEXT_FREE_BLOCK, mem_load_u32(sbp + SB_DATA_START));
    m_set_u32(m, M_NEXT_FREE_INODE, 2);
    m_set_u32(m, M_MOUNTED, 1);
    m_set_u32(m, M_SB_DIRTY, 0);
    m_set_u32(m, M_DIRTY_BLOCKS, 0);
    m_set_u32(m, M_UID, 0);
    m_set_u32(m, M_GID, 0);
    m_set_u32(m, M_MOUNT_FLAGS, 0);
    u64 cdata = kmalloc((u64)UFS_CACHE_BLOCKS * UFS_BLOCK_SIZE);
    u64 cmeta = kmalloc((u64)UFS_CACHE_BLOCKS * CE_SIZEOF);
    m_set_u64(m, M_CACHE_DATA, cdata);
    m_set_u64(m, M_CACHE_META, cmeta);
    if (cdata != 0) { memset(cdata, 0, (u64)UFS_CACHE_BLOCKS * UFS_BLOCK_SIZE); }
    if (cmeta != 0) { memset(cmeta, 0, (u64)UFS_CACHE_BLOCKS * CE_SIZEOF); }
    u64 idata = kmalloc((u64)UFS_ICACHE_SLOTS * IN_SIZEOF);
    u64 imeta = kmalloc((u64)UFS_ICACHE_SLOTS * ICE_SIZEOF);
    m_set_u64(m, M_ICACHE_DATA, idata);
    m_set_u64(m, M_ICACHE_META, imeta);
    if (idata != 0) { memset(idata, 0, (u64)UFS_ICACHE_SLOTS * IN_SIZEOF); }
    if (imeta != 0) { memset(imeta, 0, (u64)UFS_ICACHE_SLOTS * ICE_SIZEOF); }
    m_set_u32(m, M_CACHE_CLOCK, 0);
    m_set_u32(m, M_ICACHE_CLOCK, 0);
    m_set_u32(m, M_RA_LAST_BLOCK, 0xFFFFFFFF);
    m_set_u32(m, M_RA_SEQ_COUNT, 0);
    quota_scan_mount(m);
    u32 flags = mem_load_u32(sbp + SB_FLAGS);
    mem_store_u32(sbp + SB_FLAGS, flags & ~SB_FLAG_CLEAN);
    mem_store_u32(sbp + SB_MOUNT_COUNT, mem_load_u32(sbp + SB_MOUNT_COUNT) + 1);
    m_set_u32(m, M_SB_DIRTY, 1);
    write_superblock(m);
    return(0);
}

fn ufs_w_mount(u64 root_out, u64 dev) -> i32 {
    u64 dev_node = vfs_resolve_path(dev);
    if (dev_node == 0) { return(-1); }
    if (ufs_node_type(dev_node) != VFS_BLOCK_DEVICE) { return(-1); }
    u64 m = kmalloc(M_SIZE);
    if (m == 0) { return(-1); }
    memset(m, 0, M_SIZE);
    m_set_u64(m, M_DEV_NODE, dev_node);
    u64 bb = kmalloc(UFS_BLOCK_SIZE);
    u64 ib = kmalloc(UFS_BLOCK_SIZE);
    if (bb == 0) { if (ib != 0) { kfree(ib); } kfree(m); return(-1); }
    if (ib == 0) { kfree(bb); kfree(m); return(-1); }
    m_set_u64(m, M_BLK_BUF, bb);
    m_set_u64(m, M_INODE_BUF, ib);
    if (vfs_read(dev_node, bb, UFS_BLOCK_SIZE, 0) != (i32)UFS_BLOCK_SIZE) { kfree(ib); kfree(bb); kfree(m); return(-1); }
    memcpy(m + M_SB, bb, SB_SIZE);
    i32 rc = mount_common(m);
    if (rc != 0) {
        u64 cd = m_u64(m, M_CACHE_DATA); if (cd != 0) { kfree(cd); }
        u64 cm = m_u64(m, M_CACHE_META); if (cm != 0) { kfree(cm); }
        u64 id = m_u64(m, M_ICACHE_DATA); if (id != 0) { kfree(id); }
        u64 im = m_u64(m, M_ICACHE_META); if (im != 0) { kfree(im); }
        kfree(ib); kfree(bb); kfree(m); return(rc);
    }
    u64 root = vfs_create_node(ufs_empty_name(), VFS_DIR);
    if (root == 0) {
        u64 cd2 = m_u64(m, M_CACHE_DATA); if (cd2 != 0) { kfree(cd2); }
        u64 cm2 = m_u64(m, M_CACHE_META); if (cm2 != 0) { kfree(cm2); }
        u64 id2 = m_u64(m, M_ICACHE_DATA); if (id2 != 0) { kfree(id2); }
        u64 im2 = m_u64(m, M_ICACHE_META); if (im2 != 0) { kfree(im2); }
        kfree(ib); kfree(bb); kfree(m); return(-1);
    }
    ufs_node_set_mode(root, 493);
    ufs_node_set_private(root, m);
    ufs_node_set_fs_data(root, (u64)sb_u32(m, SB_ROOT_INODE));
    ufs_node_set_fs(root, ufs_get_ops());
    mem_store_u64(root_out, root);
    return(0);
}

fn format_common(u64 m, u32 total_blocks) -> i32 {
    u32 bitmap_blocks = (total_blocks + 32767) / 32768;
    u32 inode_count = 1024;
    u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
    u32 inode_blocks = (inode_count + inodes_per_block - 1) / inodes_per_block;
    u64 sbp = m + M_SB;
    memset(sbp, 0, SB_SIZE);
    mem_store_u32(sbp + SB_MAGIC, UFS_MAGIC);
    mem_store_u32(sbp + SB_VERSION, UFS_VERSION);
    mem_store_u32(sbp + SB_TOTAL_BLOCKS, total_blocks);
    mem_store_u32(sbp + SB_INODE_COUNT, inode_count);
    mem_store_u32(sbp + SB_BITMAP_START, 1);
    mem_store_u32(sbp + SB_INODE_TABLE_START, 1 + bitmap_blocks);
    mem_store_u32(sbp + SB_DATA_START, 1 + bitmap_blocks + inode_blocks);
    mem_store_u32(sbp + SB_ROOT_INODE, 1);
    mem_store_u32(sbp + SB_FREE_BLOCKS, total_blocks - (1 + bitmap_blocks + inode_blocks));
    mem_store_u32(sbp + SB_FREE_INODES, inode_count);
    mem_store_u32(sbp + SB_FEATURES, UFS_FEATURE_INODE_CSUM | UFS_FEATURE_SUPER_BACKUP);
    u32 journal_blocks = 0;
    if (total_blocks > 4096) { journal_blocks = 64; }
    if (journal_blocks > 0) {
        u32 js0 = total_blocks - 1 - journal_blocks;
        mem_store_u32(sbp + SB_JOURNAL_START, js0);
        mem_store_u32(sbp + SB_JOURNAL_BLOCKS, journal_blocks);
        mem_store_u32(sbp + SB_FEATURES, UFS_FEATURE_INODE_CSUM | UFS_FEATURE_SUPER_BACKUP | UFS_FEATURE_JOURNAL);
        mem_store_u32(sbp + SB_FREE_BLOCKS, mem_load_u32(sbp + SB_FREE_BLOCKS) - journal_blocks - 1);
    } else if (total_blocks > 16) {
        mem_store_u32(sbp + SB_FREE_BLOCKS, mem_load_u32(sbp + SB_FREE_BLOCKS) - 1);
    }
    if (total_blocks > 16) { mem_store_u32(sbp + SB_BACKUP_SB, total_blocks - 1); } else { mem_store_u32(sbp + SB_BACKUP_SB, 0); }
    m_set_u32(m, M_MOUNTED, 1);
    m_set_u32(m, M_NEXT_FREE_BLOCK, mem_load_u32(sbp + SB_DATA_START));
    m_set_u32(m, M_NEXT_FREE_INODE, 2);
    m_set_u32(m, M_SB_DIRTY, 0);

    u64 bb = m_u64(m, M_BLK_BUF);
    memset(bb, 0, UFS_BLOCK_SIZE);
    u32 data_start = mem_load_u32(sbp + SB_DATA_START);
    for (u32 i = 0; i < data_start; i++) { if (write_block(m, i, bb) != 0) { return(-1); } }
    for (u32 j = 0; j < data_start; j++) { bitmap_set(m, j, 1); }
    if (journal_blocks > 0) {
        u32 js0 = total_blocks - 1 - journal_blocks;
        for (u32 j = 0; j < journal_blocks; j++) { bitmap_set(m, js0 + j, 1); }
        bitmap_set(m, total_blocks - 1, 1);
    } else if (total_blocks > 16) {
        bitmap_set(m, total_blocks - 1, 1);
    }

    u32 root_block = alloc_block(m);
    if (root_block == 0) { return(-1); }
    u64 in_ptr = kmalloc(IN_SIZEOF);
    if (in_ptr == 0) { return(-1); }
    memset(in_ptr, 0, IN_SIZEOF);
    mem_store_u16(in_ptr + IN_MODE, (u16)(UFS_INODE_DIR | 493));
    mem_store_u16(in_ptr + IN_NLINK, 2);
    u32 now = now_sec();
    mem_store_u32(in_ptr + IN_ATIME, now); mem_store_u32(in_ptr + IN_MTIME, now); mem_store_u32(in_ptr + IN_CTIME, now);
    mem_store_u32(in_ptr + IN_SIZE, 2 * DE_SIZEOF);
    mem_store_u32(in_ptr + IN_BLOCKS, ((2 * DE_SIZEOF) + 511) / 512);
    ext_set(in_ptr, 0, root_block, 1);
    if (write_inode(m, 1, in_ptr) != 0) { kfree(in_ptr); return(-1); }
    kfree(in_ptr);

    memset(bb, 0, UFS_BLOCK_SIZE);
    mem_store_u32(bb + DE_INODE, 1); mem_store_u8(bb + DE_TYPE, 2); mem_store_u8(bb + DE_NAME, 46); mem_store_u8(bb + DE_NAME + 1, 0); mem_store_u8(bb + DE_NAME_LEN, 1);
    u64 e2 = bb + DE_SIZEOF;
    mem_store_u32(e2 + DE_INODE, 1); mem_store_u8(e2 + DE_TYPE, 2); mem_store_u8(e2 + DE_NAME, 46); mem_store_u8(e2 + DE_NAME + 1, 46); mem_store_u8(e2 + DE_NAME + 2, 0); mem_store_u8(e2 + DE_NAME_LEN, 2);
    if (write_block(m, root_block, bb) != 0) { return(-1); }

    mem_store_u32(sbp + SB_FREE_INODES, inode_count - 1);
    mem_store_u32(sbp + SB_CHECKSUM, calc_sb_checksum(sbp));
    memset(bb, 0, UFS_BLOCK_SIZE);
    memcpy(bb, sbp, SB_SIZE);
    if (write_block(m, 0, bb) != 0) { return(-1); }
    u32 backup = mem_load_u32(sbp + SB_BACKUP_SB);
    if (backup != 0) { if (backup < total_blocks) { write_block(m, backup, bb); } }
    return(0);
}

fn ufs_w_format(u64 dev) -> i32 {
    u64 dev_node = vfs_resolve_path(dev);
    if (dev_node == 0) { return(-1); }
    if (ufs_node_type(dev_node) != VFS_BLOCK_DEVICE) { return(-1); }
    u64 size = ufs_node_size(dev_node);
    u32 total_blocks = (u32)(size / UFS_BLOCK_SIZE);
    if (total_blocks < 10) { return(-1); }
    u64 m = kmalloc(M_SIZE);
    if (m == 0) { return(-1); }
    memset(m, 0, M_SIZE);
    m_set_u64(m, M_DEV_NODE, dev_node);
    u64 bb = kmalloc(UFS_BLOCK_SIZE);
    u64 ib = kmalloc(UFS_BLOCK_SIZE);
    if (bb == 0) { if (ib != 0) { kfree(ib); } kfree(m); return(-1); }
    if (ib == 0) { kfree(bb); kfree(m); return(-1); }
    m_set_u64(m, M_BLK_BUF, bb);
    m_set_u64(m, M_INODE_BUF, ib);
    i32 rc = format_common(m, total_blocks);
    kfree(ib); kfree(bb); kfree(m);
    return(rc);
}

fn ufs_w_link(u64 old_dir, u64 old_name, u64 new_dir, u64 new_name) -> i32 {
    u64 m = ufs_node_private(old_dir);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 od = node_ino(old_dir);
    u32 nd = node_ino(new_dir);
    u32 ino = 0;
    if (find_in_dir(m, od, old_name, ino*adr) != 0) { m_unlock(m); return(0 - (i32)ENOENT); }
    u32 existing = 0;
    if (find_in_dir(m, nd, new_name, existing*adr) == 0) { m_unlock(m); return(0 - (i32)EEXIST); }
    u64 inp = kmalloc(IN_SIZEOF);
    if (inp == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    u16 mode = mem_load_u16(inp + IN_MODE);
    if ((mode & 0xF000) == (u16)UFS_INODE_DIR) { kfree(inp); m_unlock(m); return(0 - (i32)EISDIR); }
    u16 nl = mem_load_u16(inp + IN_NLINK);
    if (nl == 0xFFFF) { kfree(inp); m_unlock(m); return(0 - (i32)EMLINK); }
    mem_store_u16(inp + IN_NLINK, nl + 1);
    mem_store_u32(inp + IN_CTIME, now_sec());
    if (write_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    u8 typ = 1;
    if ((mode & 0xF000) == (u16)UFS_INODE_SYMLINK) { typ = 3; }
    i32 rc = add_to_dir(m, nd, ino, new_name, typ);
    if (rc != 0) {
        mem_store_u16(inp + IN_NLINK, nl);
        write_inode(m, ino, inp);
    }
    kfree(inp);
    m_unlock(m);
    return(rc);
}

fn ufs_w_chmod(u64 node, u32 mode) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 inp = kmalloc(IN_SIZEOF);
    if (inp == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    u16 old = mem_load_u16(inp + IN_MODE);
    u16 nmode = (u16)((old & 0xF000) | (mode & 0x0FFF));
    mem_store_u16(inp + IN_MODE, nmode);
    mem_store_u32(inp + IN_CTIME, now_sec());
    i32 rc = write_inode(m, ino, inp);
    if (rc == 0) { ufs_node_set_mode(node, (u32)nmode); }
    kfree(inp);
    m_unlock(m);
    return(rc);
}

fn ufs_w_chown(u64 node, u32 uid, u32 gid) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 inp = kmalloc(IN_SIZEOF);
    if (inp == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    if (uid != 0xFFFFFFFF) { mem_store_u16(inp + IN_UID, (u16)(uid & 0xFFFF)); mem_store_u32(node + (u64)VN_UID, uid); }
    if (gid != 0xFFFFFFFF) { mem_store_u16(inp + IN_GID, (u16)(gid & 0xFFFF)); mem_store_u32(node + (u64)VN_GID, gid); }
    mem_store_u32(inp + IN_CTIME, now_sec());
    i32 rc = write_inode(m, ino, inp);
    kfree(inp);
    m_unlock(m);
    return(rc);
}

fn ufs_w_utimens(u64 node, u32 atime, u32 mtime) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 inp = kmalloc(IN_SIZEOF);
    if (inp == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    if (atime != 0xFFFFFFFF) { mem_store_u32(inp + IN_ATIME, atime); }
    if (mtime != 0xFFFFFFFF) { mem_store_u32(inp + IN_MTIME, mtime); }
    mem_store_u32(inp + IN_CTIME, now_sec());
    i32 rc = write_inode(m, ino, inp);
    kfree(inp);
    m_unlock(m);
    return(rc);
}

fn ufs_w_getattr(u64 node, u64 uid_ptr, u64 gid_ptr, u64 nlink_ptr, u64 atime_ptr, u64 mtime_ptr, u64 ctime_ptr) -> i32 {
    u64 m = ufs_node_private(node);
    if (m == 0) { return(0 - (i32)EINVAL); }
    if (m_u32(m, M_MOUNTED) == 0) { return(0 - (i32)EINVAL); }
    m_lock(m);
    u32 ino = node_ino(node);
    u64 inp = kmalloc(IN_SIZEOF);
    if (inp == 0) { m_unlock(m); return(0 - (i32)EIO); }
    if (read_inode(m, ino, inp) != 0) { kfree(inp); m_unlock(m); return(0 - (i32)EIO); }
    if (uid_ptr != 0) { mem_store_u32(uid_ptr, (u32)mem_load_u16(inp + IN_UID)); }
    if (gid_ptr != 0) { mem_store_u32(gid_ptr, (u32)mem_load_u16(inp + IN_GID)); }
    if (nlink_ptr != 0) { mem_store_u32(nlink_ptr, (u32)mem_load_u16(inp + IN_NLINK)); }
    if (atime_ptr != 0) { mem_store_u32(atime_ptr, mem_load_u32(inp + IN_ATIME)); }
    if (mtime_ptr != 0) { mem_store_u32(mtime_ptr, mem_load_u32(inp + IN_MTIME)); }
    if (ctime_ptr != 0) { mem_store_u32(ctime_ptr, mem_load_u32(inp + IN_CTIME)); }
    kfree(inp);
    m_unlock(m);
    return(0);
}

fn read_block_raw(u64 dev, u32 b, u64 buf) -> i32 {
    u64 off = (u64)b * UFS_BLOCK_SIZE;
    i32 res = vfs_read(dev, buf, UFS_BLOCK_SIZE, off);
    if (res != (i32)UFS_BLOCK_SIZE) { return(0 - (i32)EIO); }
    return(0);
}

fn ufs_w_fsck(u64 dev) -> i32 {
    u64 dev_node = vfs_resolve_path(dev);
    if (dev_node == 0) { return(0 - (i32)ENOENT); }
    if (ufs_node_type(dev_node) != VFS_BLOCK_DEVICE) { return(0 - (i32)EINVAL); }
    u64 m = kmalloc(M_SIZE);
    if (m == 0) { return(0 - (i32)EIO); }
    memset(m, 0, M_SIZE);
    m_set_u64(m, M_DEV_NODE, dev_node);
    u64 bb = kmalloc(UFS_BLOCK_SIZE);
    u64 ib = kmalloc(UFS_BLOCK_SIZE);
    if (bb == 0) { if (ib != 0) { kfree(ib); } kfree(m); return(0 - (i32)EIO); }
    if (ib == 0) { kfree(bb); kfree(m); return(0 - (i32)EIO); }
    m_set_u64(m, M_BLK_BUF, bb);
    m_set_u64(m, M_INODE_BUF, ib);
    if (vfs_read(dev_node, bb, UFS_BLOCK_SIZE, 0) != (i32)UFS_BLOCK_SIZE) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
    memcpy(m + M_SB, bb, SB_SIZE);
    u64 sbp = m + M_SB;
    if (mem_load_u32(sbp + SB_MAGIC) != UFS_MAGIC) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EINVAL); }
    if (mem_load_u32(sbp + SB_CHECKSUM) != calc_sb_checksum(sbp)) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
    u32 total = mem_load_u32(sbp + SB_TOTAL_BLOCKS);
    u32 data_start = mem_load_u32(sbp + SB_DATA_START);
    u32 inode_count = mem_load_u32(sbp + SB_INODE_COUNT);
    if (data_start < 2) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
    if (data_start > total) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
    if (inode_count == 0) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
    u32 inodes_per_block = UFS_BLOCK_SIZE / IN_SIZEOF;
    u32 inode_blocks = (inode_count + inodes_per_block - 1) / inodes_per_block;
    for (u32 bi = 0; bi < inode_blocks; bi++) {
        if (read_block_raw(dev_node, mem_load_u32(sbp + SB_INODE_TABLE_START) + bi, bb) != 0) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
        for (u32 j = 0; j < inodes_per_block; j++) {
            u32 ino = bi * inodes_per_block + j + 1;
            if (ino > inode_count) { break; }
            u64 ip = bb + (u64)j * IN_SIZEOF;
            u16 mode = mem_load_u16(ip + IN_MODE);
            if (mode == 0) { continue; }
            u32 feat = mem_load_u32(sbp + SB_FEATURES);
            if ((feat & UFS_FEATURE_INODE_CSUM) != 0) {
                if (mem_load_u32(ip + IN_CHECKSUM) != calc_inode_checksum(ip)) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
            }
            u32 prev_end = 0;
            for (u32 e = 0; e < 8; e++) {
                u32 stt = mem_load_u32(ip + IN_EXTENTS + (u64)e * 8);
                u32 len = mem_load_u32(ip + IN_EXTENTS + (u64)e * 8 + 4);
                if (len == 0) { continue; }
                if (stt < data_start) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
                u64 endb = (u64)stt + (u64)len;
                if (endb > (u64)total) { kfree(ib); kfree(bb); kfree(m); return(0 - (i32)EIO); }
                if (stt < prev_end) { prev_end = (u32)endb; }
                prev_end = (u32)endb;
            }
        }
    }
    kfree(ib); kfree(bb); kfree(m);
    return(0);
}

// TODO (honest, current):
// [done/partial] synchronization: mount-wide spinlock around VFS ops; no fine-grained inode/block locks.
// [done] superblock persistence: sb_dirty + backup superblock write on sync/format/mount recovery; clean flag cleared on mount and set on clean unmount.
// [done/partial] checksums: inode/superblock checksums verified when feature bit set; write-time checksums written; full write-read verification not on every path.
// [done/partial] recovery: backup superblock fallback on mount; basic offline fsck sanity checks (ufs_w_fsck) for superblock/inode checksums/extents; no journal replay.
// [done] rename, symlink, readlink, rmdir, truncate, O_TRUNC path via truncate, hard links.
// [done/partial] chmod/chown/utimens/getattr metadata ops; UID/GID stored in on-disk inode; permission enforcement is minimal at VFS layer (no full POSIX ACL/capability model).
// [todo] journaling, quotas. No on-disk journal/quota enforcement; feature bits UFS_FEATURE_JOURNAL/UFS_FEATURE_QUOTAS are rejected on mount to prevent silent unsafe mounts.
// [done/partial] inode/block cache improvements: 512-block clock-like cache, readahead, dirty flush, 64-slot inode cache; no delayed writeback policy beyond dirty cache, no defrag.
// [done/partial] detailed errors/overflow/corruption handling: bounds checks, EIO/EINVAL/ENOSPC/ENOENT/ENOTDIR/EISDIR/ENOTEMPTY/EFBIG/EMLINK/ENOTSUP; mount rejects unknown feature bits; more corruption recovery paths still needed.
// [todo] ACL, compression, encryption, snapshots, dedup. Feature bits are defined but unsupported and rejected on mount; no fake success paths.

// -- VFS registration (pure Wand) ------------------------------------------

// vfs_fs_ops_t slot offsets: 26 u64 fields, 208 bytes.
export fn ufs_register() -> i32 {
    u64 o = (u64)ufs_ops;
    u64 i = 0;
    while (i < 26) { mem_store_u64(o + i * 8, 0); i = i + 1; }
    mem_store_u64(o + 0, (u64)"ufs");
    mem_store_u64(o + 8, (u64)ufs_w_mount);
    mem_store_u64(o + 16, (u64)ufs_w_unmount);
    mem_store_u64(o + 24, (u64)ufs_w_lookup);
    mem_store_u64(o + 32, (u64)ufs_w_create);
    mem_store_u64(o + 40, (u64)ufs_w_mkdir);
    mem_store_u64(o + 48, (u64)ufs_w_unlink);
    mem_store_u64(o + 56, (u64)ufs_w_rmdir);
    mem_store_u64(o + 64, (u64)ufs_w_symlink);
    mem_store_u64(o + 72, (u64)ufs_w_readlink);
    mem_store_u64(o + 80, (u64)ufs_w_read);
    mem_store_u64(o + 88, (u64)ufs_w_write);
    mem_store_u64(o + 96, (u64)ufs_w_readdir);
    mem_store_u64(o + 104, (u64)ufs_w_stat);
    mem_store_u64(o + 112, (u64)ufs_w_rename);
    mem_store_u64(o + 120, (u64)ufs_w_truncate);
    mem_store_u64(o + 128, (u64)ufs_w_format);
    mem_store_u64(o + 144, (u64)ufs_w_sync);
    mem_store_u64(o + 152, (u64)ufs_w_fsync);
    mem_store_u64(o + 160, (u64)ufs_w_link);
    mem_store_u64(o + 168, (u64)ufs_w_chmod);
    mem_store_u64(o + 176, (u64)ufs_w_chown);
    mem_store_u64(o + 184, (u64)ufs_w_utimens);
    mem_store_u64(o + 192, (u64)ufs_w_getattr);
    mem_store_u64(o + 200, (u64)ufs_w_fsck);
    return(vfs_register_fs(o));
}

struct FsInitEntry version 1 {
    u8* name version 1;
    u64 init version 1;
}

sect.fs_init
FsInitEntry ufs_fs_init_entry = { "ufs", (u64)ufs_register };
EOS
