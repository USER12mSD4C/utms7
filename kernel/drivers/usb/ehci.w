sc.false

// EHCI host controller driver + USB mass-storage (BOT/SCSI) in Wand.
// Poll-synchronous: one qTD chain per transfer, completion by polling
// the Active bit. Scope: first EHCI controller, first mass-storage
// device (the T420's USB sticks); control + bulk endpoints only.
//
// EHCI register/descriptor layouts per EHCI spec 0.95 / Linux ehci.h:
//   qTD token: bit31 toggle, bits30-16 length, bit15 IOC,
//              bits11-10 CErr, bits9-8 PID, bits7-0 status
//              (bit7 Active, bit6 Halted, bits5-1 error/sts)
//   QH type tag in horiz link: QH = 2, end = LIST_END(1)
//   QH info1: bits6-0 addr, 10-7 epnum, bit15 HEAD, bit14 toggle-ctl,
//             bits13-12 speed (2=HS,0=FS,1=LS), bits26-16 maxpkt
//   QH info2: bits31-30 MULT (transactions per microframe)

// ---- externs (kernel C services) ----
extern fn outl(u16 port, u32 val) -> u64;
extern fn inl(u16 port) -> u32;
extern fn print(u64 s) -> u64;
extern fn print_char(u64 c) -> u64;
extern fn printnum(u32 n) -> u64;
extern fn printhex(u64 v) -> u64;
extern fn mem_load_u8(u64 a) -> u8;
extern fn mem_load_u16(u64 a) -> u16;
extern fn mem_load_u32(u64 a) -> u32;
extern fn mem_load_u64(u64 a) -> u64;
extern fn mem_store_u8(u64 a, u8 v) -> u64;
extern fn mem_store_u16(u64 a, u16 v) -> u64;
extern fn mem_store_u32(u64 a, u32 v) -> u64;
extern fn mem_store_u64(u64 a, u64 v) -> u64;
extern fn memset(u64 p, i32 c, u64 n) -> u64;
extern fn memcpy(u64 d, u64 s, u64 n) -> u64;
extern fn kmalloc_aligned(u64 size, u32 al) -> u64;
extern fn kfree(u64 p) -> u64;
extern fn mmio_register(u64 base, u64 len) -> u64;
extern fn paging_map(u64 phys, u64 virt, u64 flags) -> i32;
extern fn ehci_register_disk(u64 idx, u64 sec, u64 model) -> i32;

// ---- state ----
u64 ehci_mmio = 0;
u64 ehci_op = 0;
u32 ehci_nports = 0;
u64 ehci_head = 0;      // async schedule head QH
u64 ehci_tail = 0;      // last QH in schedule ring
u64 qh_ep0 = 0;
u64 qh_bulkin = 0;
u64 qh_bulkout = 0;
u32 cur_addr = 0;
u32 ep0_mps = 8;
u32 bulk_in_ep = 0;
u32 bulk_in_mps = 0;
u32 bulk_out_ep = 0;
u32 bulk_out_mps = 0;
u32 iface_num = 0;
u32 tog_in = 1;
u32 tog_out = 1;
u64 cap_sectors = 0;
u32 blk_size = 512;
u32 bot_tag = 1;

const EHCI_LIST_END = 1;

fn rd32(u64 a) -> u32 { return(mem_load_u32(a)); }
fn wr32(u64 a, u32 v) -> u64 { mem_store_u32(a, v); return(0); }
fn r16(u64 b, u32 off) -> u16 { return(mem_load_u16(b + (u64)off)); }
fn r32(u64 b, u32 off) -> u32 { return(mem_load_u32(b + (u64)off)); }

fn pci_rd(u8 bus, u8 slot, u8 func, u8 off) -> u32 {
    u32 a = 0x80000000;
    a = a | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | ((u32)off & 0xFC);
    outl(0xCF8, a);
    return(inl(0xCFC));
}
fn pci_wr(u8 bus, u8 slot, u8 func, u8 off, u32 v) -> u64 {
    u32 a = 0x80000000;
    a = a | ((u32)bus << 16) | ((u32)slot << 11) | ((u32)func << 8) | ((u32)off & 0xFC);
    outl(0xCF8, a);
    outl(0xCFC, v);
    return(0);
}

fn delay_spin(u32 n) -> u64 {
    u32 i = 0;
    while (i < n) { i = i + 1; }
    return(0);
}

// ---- QH helpers ----
// QH layout (64B alloc, hardware part 0x00-0x43; we use 64-bit cap off):
//  +0x00 horiz link (addr | Q_TYPE_QH=2)
//  +0x04 info1, +0x08 info2, +0x0C current qTD
//  +0x10 overlay: next, alt, token, buf0..4 (+0x20..hi zeroed)
fn qh_set_overlay_idle(u64 qh) -> u64 {
    mem_store_u32(qh + 0x10, EHCI_LIST_END);
    mem_store_u32(qh + 0x14, EHCI_LIST_END);
    mem_store_u32(qh + 0x18, 0);
    mem_store_u32(qh + 0x0C, EHCI_LIST_END);
    return(0);
}

fn qh_new(u32 addr, u32 ep, u32 speed, u32 mps, u32 control) -> u64 {
    u64 qh = kmalloc_aligned(128, 64);
    if (qh == 0) { return(0); }
    memset(qh, 0, 128);
    u32 info1 = addr | (ep << 8) | (speed << 12) | (mps << 16); // epnum bits11:8 (bit7=INACTIVATE)
    if (control != 0) { info1 = info1 | (1 << 14); }
    mem_store_u32(qh + 4, info1);
    mem_store_u32(qh + 8, (1 << 30)); // MULT=1
    qh_set_overlay_idle(qh);
    // append to schedule ring: head -> ... -> tail -> new -> head
    mem_store_u32(qh, (u32)ehci_head | 2);
    mem_store_u32(ehci_tail, (u32)qh | 2);
    ehci_tail = qh;
    return(qh);
}

fn qh_set_addr_mps(u64 qh, u32 addr, u32 mps) -> u64 {
    u32 info1 = mem_load_u32(qh + 4);
    info1 = (info1 & 0xFFFFFF80) | addr;            // bits 6-0
    info1 = (info1 & 0xF000FFFF) | (mps << 16);     // bits 26-16
    mem_store_u32(qh + 4, info1);
    return(0);
}

// ---- qTD helpers ----
// qTD (32B): +0 next, +4 alt, +8 token, +12 buf0..4, +32 hi0..4
fn qtd_fill(u64 qtd, u32 pid, u32 toggle, u64 buf, u32 len, u32 active) -> u64 {
    mem_store_u32(qtd + 0, EHCI_LIST_END);
    mem_store_u32(qtd + 4, EHCI_LIST_END);
    u32 tok = (toggle << 31) | ((len & 0x7FFF) << 16) | (3 << 10) | (pid << 8);
    if (active != 0) { tok = tok | (1 << 7); }
    mem_store_u32(qtd + 8, tok);
    u32 i = 0;
    while (i < 5) {
        mem_store_u32(qtd + 12 + (u64)i * 4, 0);
        mem_store_u32(qtd + 32 + (u64)i * 4, 0);
        i = i + 1;
    }
    if (len != 0) {
        mem_store_u32(qtd + 12, (u32)buf);
        mem_store_u32(qtd + 32, (u32)(buf >> 32));
        u32 page = (u32)((buf + 4096) & 0xFFFFFFFFFFFFF000);
        u32 idx = 1;
        u32 off = 4096 - (u32)(buf & 0xFFF);
        while (idx < 5) {
            if (off >= len) { off = off + 4096; idx = idx + 1; continue; }
            mem_store_u32(qtd + 12 + (u64)idx * 4, page + (idx - 1) * 4096);
            off = off + 4096;
            idx = idx + 1;
        }
    }
    return(0);
}

// Run a prebuilt qTD chain on qh. qtds[] implicitly chained by next ptrs
// already set by caller; last qTD token Active polls completion.
fn qh_run(u64 qh, u64 first, u64 last) -> i32 {
    qh_set_overlay_idle(qh);
    mem_store_u32(qh + 0x10, (u32)first);               // overlay next
    mem_store_u32(qh + 0x14, EHCI_LIST_END);            // overlay alt
    // doorbell: rewrite async list address to trigger advance
    wr32(ehci_op + 0x18, (u32)ehci_head);
    u32 spins = 0;
    while (spins < 20000000) {
        u32 tok = mem_load_u32(last + 8);               // qTD token (retirement writeback)
        if ((tok & (1 << 7)) == 0) {
            // Halted bit alone = normal end-of-chain retirement; real
            // errors set DBE/babble/xact/mmf/sts bits (mask 0x3E).
            if ((tok & 0x3E) != 0) {
                print("[ehci] qtd err tok="); printhex((u64)tok); print("\n");
                return(-1);
            }
            qh_set_overlay_idle(qh);
            return(0);
        }
        u32 otok = mem_load_u32(qh + 0x18);             // overlay: HC halted the queue
        if ((otok & (1 << 6)) != 0 && (otok & (1 << 7)) == 0) {
            if ((otok & 0x3E) != 0) {
                print("[ehci] overlay err tok="); printhex((u64)otok); print("\n");
                return(-1);
            }
            qh_set_overlay_idle(qh);
            return(0);
        }
        spins = spins + 1;
    }
    last = last;
    print("[ehci] transfer timeout tok="); printhex(mem_load_u32(qh + 0x18));
    print(" qhinfo="); printhex((u64)mem_load_u32(qh + 4));
    print(" qhtok="); printhex((u64)mem_load_u32(qh + 0x18));
    print(" qhcur="); printhex((u64)mem_load_u32(qh + 0x0C));
    print(" sts="); printhex((u64)rd32(ehci_op + 4)); print("\n");
    qh_set_overlay_idle(qh);
    return(-1);
}

// Control transfer on qh_ep0. buf may be 0 when len==0.
fn ctrl_xfer(u64 setup, u64 buf, u32 len, u32 dir_in) -> i32 {
    u64 chain = kmalloc_aligned(128, 64);
    if (chain == 0) { return(-1); }
    memset(chain, 0, 128);
    u64 q0 = chain;
    u64 q1 = chain + 32;
    u64 q2 = chain + 64;
    qtd_fill(q0, 2, 0, setup, 8, 1);                    // SETUP
    mem_store_u32(q0, (u32)q1);
    u64 first = q0;
    u64 last = q0;
    if (len != 0) {
        u32 pid = 0;
        if (dir_in != 0) { pid = 1; }
        qtd_fill(q1, pid, 1, buf, len, 1);              // DATA
        mem_store_u32(q1, (u32)q2);
        last = q1;
        qtd_fill(q2, pid ^ 1, 1, 0, 0, 1);              // STATUS (opposite)
    } else {
        qtd_fill(q1, 1, 1, 0, 0, 1);                    // STATUS IN
        mem_store_u32(q0, (u32)q1);
        last = q1;
    }
    i32 r = qh_run(qh_ep0, first, last);
    kfree(chain);
    return(r);
}

fn ctrl_req(u8 breq_type, u8 breq, u16 wvalue, u16 windex, u64 buf, u16 len, u32 dir_in) -> i32 {
    u64 setup = kmalloc_aligned(64, 64);
    if (setup == 0) { return(-1); }
    mem_store_u8(setup + 0, breq_type);
    mem_store_u8(setup + 1, breq);
    mem_store_u16(setup + 2, wvalue);
    mem_store_u16(setup + 4, windex);
    mem_store_u16(setup + 6, len);
    i32 r = ctrl_xfer(setup, buf, len, dir_in);
    kfree(setup);
    return(r);
}

// Bulk transfer split into maxpacket-sized qTDs with SW toggle tracking.
fn bulk_xfer(u64 qh, u64 buf, u32 len, u32 dir_in, u32 mps) -> i32 {
    if (len == 0) { return(0); }
    if (mps == 0) { mps = 64; }
    u32 nq = (len + mps - 1) / mps;
    u64 chain = kmalloc_aligned((u64)nq * 64 + 64, 64);
    if (chain == 0) { return(-1); }
    memset(chain, 0, (u64)nq * 64 + 64);
    u64 tog = 0;
    if (dir_in != 0) { tog = tog_in; } else { tog = tog_out; }
    u32 pid = 0;
    if (dir_in != 0) { pid = 1; }
    u32 i = 0;
    u64 last = 0;
    while (i < nq) {
        u64 qtd = chain + (u64)i * 64;
        u32 clen = mps;
        if (i == nq - 1) { clen = len - i * mps; }
        qtd_fill(qtd, pid, tog, buf + (u64)i * mps, clen, 1);
        tog = tog ^ 1;
        if (i + 1 < nq) { mem_store_u32(qtd, (u32)(qtd + 64)); }
        last = qtd;
        i = i + 1;
    }
    i32 r = qh_run(qh, chain, last);
    kfree(chain);
    if (r != 0) { return(r); }
    if (dir_in != 0) { tog_in = tog; } else { tog_out = tog; }
    return(0);
}

// ---- BOT / SCSI ----
fn bot_reset() -> i32 {
    return(ctrl_req(0x21, 0xFF, 0, (u16)iface_num, 0, 0, 0));
}

fn bot_xfer(u64 cb, u32 cb_len, u64 data, u32 data_len, u32 dir_in) -> i32 {
    u64 cbw = kmalloc_aligned(64, 64);
    u64 csw = kmalloc_aligned(64, 64);
    if (cbw == 0 || csw == 0) { return(-1); }
    memset(cbw, 0, 32);
    memset(csw, 0, 32);
    mem_store_u32(cbw + 0, 0x43425355);                 // USBC
    bot_tag = bot_tag + 1;
    mem_store_u32(cbw + 4, bot_tag);
    mem_store_u32(cbw + 8, data_len);
    if (dir_in != 0) { mem_store_u8(cbw + 12, 0x80); }
    mem_store_u8(cbw + 13, 0);                          // LUN 0
    mem_store_u8(cbw + 14, (u8)cb_len);
    memcpy(cbw + 15, cb, 16);
    i32 r = bulk_xfer(qh_bulkout, cbw, 31, 0, bulk_out_mps);
    if (r != 0) { print("[ehci] CBW out fail r="); printnum((u32)r); print("\n"); bot_reset(); kfree(cbw); kfree(csw); return(-1); }
    if (data_len != 0) {
        if (dir_in != 0) { r = bulk_xfer(qh_bulkin, data, data_len, 1, bulk_in_mps); }
        else { r = bulk_xfer(qh_bulkout, data, data_len, 0, bulk_out_mps); }
        if (r != 0) { print("[ehci] data fail r="); printnum((u32)r); print("\n"); bot_reset(); kfree(cbw); kfree(csw); return(-1); }
    }
    r = bulk_xfer(qh_bulkin, csw, 13, 1, bulk_in_mps);
    if (r != 0) { print("[ehci] CSW in fail r="); printnum((u32)r); print("\n"); bot_reset(); kfree(cbw); kfree(csw); return(-1); }
    u32 sig = mem_load_u32(csw);
    u32 tag = mem_load_u32(csw + 4);
    u8 st = mem_load_u8(csw + 12);
    kfree(cbw);
    kfree(csw);
    if (sig != 0x53425355 || tag != bot_tag || st != 0) { return(-1); }
    return(0);
}

fn scsi_cmd(u8 opcode, u32 lba, u32 count, u64 data, u32 data_len, u32 dir_in, u32 cb_len) -> i32 {
    u64 cb = kmalloc_aligned(64, 64);
    if (cb == 0) { return(-1); }
    memset(cb, 0, 16);
    mem_store_u8(cb, opcode);
    mem_store_u8(cb + 2, (u8)(lba >> 24));
    mem_store_u8(cb + 3, (u8)(lba >> 16));
    mem_store_u8(cb + 4, (u8)(lba >> 8));
    mem_store_u8(cb + 5, (u8)lba);
    mem_store_u8(cb + 7, (u8)(count >> 8));
    mem_store_u8(cb + 8, (u8)count);
    i32 r = bot_xfer(cb, cb_len, data, data_len, dir_in);
    kfree(cb);
    return(r);
}

export fn ehci_storage_read(u32 idx, u32 lba, u32 count, u64 buf) -> i32 {
    if (idx != 0) { return(-1); }
    u64 bounce = kmalloc_aligned((u64)count * 512 + 4096, 4096);
    if (bounce == 0) { return(-1); }
    u32 done = 0;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 16) { chunk = 16; }
        i32 r = scsi_cmd(0x28, lba + done, chunk, bounce + (u64)done * 512, chunk * 512, 1, 10);
        if (r != 0) { kfree(bounce); return(-1); }
        done = done + chunk;
    }
    memcpy(buf, bounce, (u64)count * 512);
    kfree(bounce);
    return(0);
}

export fn ehci_storage_write(u32 idx, u32 lba, u32 count, u64 buf) -> i32 {
    if (idx != 0) { return(-1); }
    u64 bounce = kmalloc_aligned((u64)count * 512 + 4096, 4096);
    if (bounce == 0) { return(-1); }
    memcpy(bounce, buf, (u64)count * 512);
    u32 done = 0;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 16) { chunk = 16; }
        i32 r = scsi_cmd(0x2A, lba + done, chunk, bounce + (u64)done * 512, chunk * 512, 0, 10);
        if (r != 0) { kfree(bounce); return(-1); }
        done = done + chunk;
    }
    kfree(bounce);
    return(0);
}

// ---- enumeration ----
fn get_desc(u8 dtype, u8 idx, u64 buf, u16 len) -> i32 {
    return(ctrl_req(0x80, 6, (u16)(((u16)dtype << 8) | idx), 0, buf, len, 1));
}

fn enumerate_port(u32 port, u32 speed) -> i32 {
    print("[ehci] enumerating port="); printnum(port);
    print(" speed="); printnum(speed); print("\n");
    cur_addr = 0;
    ep0_mps = 8;
    tog_in = 1;
    tog_out = 1;
    qh_ep0 = qh_new(0, 0, speed, 8, 1);
    if (qh_ep0 == 0) { return(-1); }
    u64 desc = kmalloc_aligned(512, 64);
    if (desc == 0) { return(-1); }
    memset(desc, 0, 512);
    if (get_desc(1, 0, desc, 64) != 0) {
        print("[ehci] device desc fail\n");
        kfree(desc);
        return(-1);
    }
    ep0_mps = (u32)mem_load_u8(desc + 7);
    if (ep0_mps == 0) { ep0_mps = 8; }
    qh_set_addr_mps(qh_ep0, 0, ep0_mps);
    print("[ehci] vid="); printhex((u64)r16(desc, 8));
    print(" pid="); printhex((u64)r16(desc, 10));
    print(" mps0="); printnum(ep0_mps); print("\n");
    memset(desc, 0, 512);
    if (get_desc(1, 0, desc, 18) != 0) { kfree(desc); return(-1); }
    // SET_ADDRESS 1
    if (ctrl_req(0x00, 5, 1, 0, 0, 0, 0) != 0) {
        print("[ehci] set address fail\n");
        kfree(desc);
        return(-1);
    }
    cur_addr = 1;
    delay_spin(200000);
    qh_set_addr_mps(qh_ep0, 1, ep0_mps);
    // config header
    memset(desc, 0, 512);
    if (get_desc(2, 0, desc, 9) != 0) { kfree(desc); return(-1); }
    u32 total = (u32)r16(desc, 2);
    if (total == 0 || total > 4096) { total = 255; }
    u64 cfg = kmalloc_aligned(4096, 64);
    if (cfg == 0) { kfree(desc); return(-1); }
    memset(cfg, 0, total);
    if (get_desc(2, 0, cfg, (u16)total) != 0) { kfree(cfg); kfree(desc); return(-1); }
    u32 cfgval = (u32)mem_load_u8(cfg + 5);
    if (ctrl_req(0x00, 9, (u16)cfgval, 0, 0, 0, 0) != 0) {
        print("[ehci] set configuration fail\n");
        kfree(cfg);
        kfree(desc);
        return(-1);
    }
    // parse: find mass-storage interface + bulk endpoints
    bulk_in_ep = 0;
    bulk_out_ep = 0;
    iface_num = 0;
    u32 off = 0;
    u32 found_ms = 0;
    while (off + 2 <= total) {
        u32 dlen = (u32)mem_load_u8(cfg + off);
        u32 dtype = (u32)mem_load_u8(cfg + off + 1);
        if (dlen < 2) { break; }
        if (dtype == 4) {
            u32 cls = (u32)mem_load_u8(cfg + off + 5);
            if (cls == 8) {
                iface_num = (u32)mem_load_u8(cfg + off + 2);
                found_ms = 1;
            }
        } else if (dtype == 5 && found_ms != 0) {
            u32 eaddr = (u32)mem_load_u8(cfg + off + 2);
            u32 attr = (u32)mem_load_u8(cfg + off + 3) & 3;
            u32 mps = (u32)r16(cfg, off + 4) & 0x7FF;
            if (attr == 2) {
                if ((eaddr & 0x80) != 0) { bulk_in_ep = eaddr & 0xF; bulk_in_mps = mps; }
                else { bulk_out_ep = eaddr & 0xF; bulk_out_mps = mps; }
            }
        }
        off = off + dlen;
    }
    kfree(cfg);
    kfree(desc);
    if (found_ms == 0 || bulk_in_ep == 0 || bulk_out_ep == 0) {
        print("[ehci] no mass-storage interface found\n");
        return(-1);
    }
    print("[ehci] ms iface="); printnum(iface_num);
    print(" in ep="); printnum(bulk_in_ep); print(" mps="); printnum(bulk_in_mps);
    print(" out ep="); printnum(bulk_out_ep); print(" mps="); printnum(bulk_out_mps); print("\n");
    // Endpoint maxpacket > 64 only exists at high speed (PORTSC speed
    // bits are unreliable on some HCs; trust the descriptors).
    u32 bspd = speed;
    if (bulk_in_mps > 64) { bspd = 2; }
    if (bulk_out_mps > 64) { bspd = 2; }
    qh_bulkin = qh_new(cur_addr, bulk_in_ep, bspd, bulk_in_mps, 0);
    qh_bulkout = qh_new(cur_addr, bulk_out_ep, bspd, bulk_out_mps, 0);
    if (qh_bulkin == 0 || qh_bulkout == 0) { return(-1); }
    tog_in = 0;
    tog_out = 0;
    // Force HC to reload the async schedule now that bulk QHs joined it:
    // drop ASE, wait for the schedule status to clear, re-enable.
    wr32(ehci_op + 0, rd32(ehci_op + 0) & 0xFFFFFFDF);
    u32 ssp = 0;
    while (ssp < 100000) {
        if ((rd32(ehci_op + 4) & (1 << 15)) == 0) { break; }
        ssp = ssp + 1;
    }
    wr32(ehci_op + 0x18, (u32)ehci_head);
    wr32(ehci_op + 0, rd32(ehci_op + 0) | (1 << 5));
    delay_spin(100000);
    // BOT reset + TEST UNIT READY (retry)
    bot_reset();
    i32 ready = -1;
    u32 tries = 0;
    while (tries < 5) {
        u64 cb = kmalloc_aligned(64, 64);
        memset(cb, 0, 16);
        mem_store_u8(cb, 0x00); // TEST UNIT READY
        ready = bot_xfer(cb, 6, 0, 0, 1);
        kfree(cb);
        if (ready == 0) { break; }
        bot_reset();
        delay_spin(100000);
        tries = tries + 1;
        tog_in = 0;
        tog_out = 0;
    }
    if (ready != 0) { print("[ehci] TEST UNIT READY fail\n"); return(-1); }
    // READ CAPACITY(10)
    u64 capb = kmalloc_aligned(64, 64);
    i32 r = scsi_cmd(0x25, 0, 0, capb, 8, 1, 10);
    if (r != 0) { print("[ehci] READ CAPACITY fail\n"); kfree(capb); return(-1); }
    u32 last_lba = ((u32)mem_load_u8(capb + 0) << 24) | ((u32)mem_load_u8(capb + 1) << 16) |
                   ((u32)mem_load_u8(capb + 2) << 8) | (u32)mem_load_u8(capb + 3);
    blk_size = ((u32)mem_load_u8(capb + 4) << 24) | ((u32)mem_load_u8(capb + 5) << 16) |
               ((u32)mem_load_u8(capb + 6) << 8) | (u32)mem_load_u8(capb + 7);
    kfree(capb);
    if (blk_size == 0) { blk_size = 512; }
    cap_sectors = ((u64)last_lba + 1) * (u64)blk_size / 512;
    print("[ehci] capacity sectors="); printnum((u32)cap_sectors);
    print(" blk="); printnum(blk_size); print("\n");
    u64 model = kmalloc_aligned(64, 64);
    memset(model, 0, 41);
    u8* ms = (u8*)"USB Mass Storage (EHCI)";
    u32 mi = 0;
    while (mi < 24) {
        mem_store_u8(model + (u64)mi, ms[mi]);
        mi = mi + 1;
    }
    i32 didx = ehci_register_disk(0, cap_sectors, model);
    kfree(model);
    if (didx < 0) { print("[ehci] no disk slot\n"); return(-1); }
    print("[ehci] attached as sd"); print_char((u64)('a' + didx)); print("\n");
    // smoke: read sector 0
    u64 probe = kmalloc_aligned(512, 64);
    if (probe != 0) {
        memset(probe, 0, 512);
        if (ehci_storage_read(0, 0, 1, probe) == 0) {
            print("EHCIUSBSMOKE PASS\n");
            print("[ehci] sector0[0..16]=");
            printhex((u64)mem_load_u8(probe));
            printhex((u64)mem_load_u8(probe + 510));
            print("\n");
        } else {
            print("EHCIUSBSMOKE FAIL read\n");
        }
        kfree(probe);
    }
    // Write-path smoke on the last sector: save, write pattern, read
    // back, verify, restore original contents.
    u64 wb = kmalloc_aligned(512, 64);
    u64 rb = kmalloc_aligned(512, 64);
    if (wb != 0 && rb != 0 && cap_sectors > 2) {
        u32 last = (u32)(cap_sectors - 1);
        memset(wb, 0, 512);
        memset(rb, 0, 512);
        if (ehci_storage_read(0, last, 1, wb) == 0) {
            u64 saved = kmalloc_aligned(512, 64);
            memcpy(saved, wb, 512);
            u32 wi = 0;
            while (wi < 512) { mem_store_u8(wb + (u64)wi, (u8)0xA5); wi = wi + 1; }
            mem_store_u8(wb, (u8)'E');
            mem_store_u8(wb + 1, (u8)'H');
            mem_store_u8(wb + 2, (u8)'W');
            if (ehci_storage_write(0, last, 1, wb) == 0 &&
                ehci_storage_read(0, last, 1, rb) == 0 &&
                mem_load_u8(rb) == (u8)'E' && mem_load_u8(rb + 1) == (u8)'H' &&
                mem_load_u8(rb + 2) == (u8)'W' && mem_load_u8(rb + 3) == (u8)0xA5 &&
                mem_load_u8(rb + 511) == (u8)0xA5) {
                print("EHCIWRITE PASS\n");
            } else {
                print("EHCIWRITE FAIL\n");
            }
            ehci_storage_write(0, last, 1, saved);
            kfree(saved);
        }
    }
    if (wb != 0) { kfree(wb); }
    if (rb != 0) { kfree(rb); }
    return(0);
}

fn port_reset_and_enumerate(u32 port) -> i32 {
    u64 portsc = ehci_op + 0x44 + (u64)port * 4;
    u32 v = rd32(portsc);
    if ((v & 1) == 0) { return(-1); } // not connected
    // reset assert
    wr32(portsc, (v & 0x0FFFFFFF) | (1 << 8));
    delay_spin(200000);
    u32 spins = 0;
    while (spins < 100000) {
        v = rd32(portsc);
        if ((v & (1 << 8)) == 0) { break; }
        spins = spins + 1;
    }
    wr32(portsc, v & 0xFFFFFEFF);
    delay_spin(400000);
    v = rd32(portsc);
    if ((v & (1 << 2)) == 0) {
        print("[ehci] port enable failed ps="); printhex((u64)v); print("\n");
        return(-1);
    }
    print("[ehci] portsc="); printhex((u64)v); print("\n");
    u32 speed = (v >> 26) & 3; // PORTSC[27:26]: 0=FS 1=LS 2=HS
    u32 hsspeed = 0;
    if (speed == 2) { hsspeed = 2; }
    else if (speed == 1) { hsspeed = 1; }
    return(enumerate_port(port, hsspeed));
}

export fn ehci_init_controller(u8 bus, u8 slot, u8 func, u8 progif) -> i32 {
    progif = progif;
    print("[ehci] init controller\n");
    u32 bar0 = pci_rd(bus, slot, func, 0x10);
    u32 bar1 = pci_rd(bus, slot, func, 0x14);
    u64 mmio_phys = ((u64)bar1 << 32) | (u64)(bar0 & ~0xF);
    if (mmio_phys == 0) { print("[ehci] BAR0 zero\n"); return(-1); }
    u32 cmd = pci_rd(bus, slot, func, 0x04);
    cmd = cmd | (1 << 1) | (1 << 2); // MEM + BUSMASTER
    pci_wr(bus, slot, func, 0x04, cmd);
    mmio_register(mmio_phys, 0x10000);
    u64 off = 0;
    while (off < 0x10000) {
        paging_map(mmio_phys + off, mmio_phys + off, 3);
        off = off + 4096;
    }
    ehci_mmio = mmio_phys;
    u32 caplen = rd32(ehci_mmio) & 0xFF;
    ehci_op = ehci_mmio + (u64)caplen;
    u32 hcs = rd32(ehci_mmio + 4);
    ehci_nports = hcs & 0xF;
    print("[ehci] caplen="); printhex((u64)caplen);
    print(" nports="); printnum(ehci_nports);
    print(" hcs="); printhex((u64)hcs); print("\n");
    // halt
    wr32(ehci_op + 0, rd32(ehci_op + 0) & 0xFFFFFFFE);
    u32 spins = 0;
    while (spins < 100000) {
        if ((rd32(ehci_op + 4) & 1) != 0) { break; }
        spins = spins + 1;
    }
    // reset
    wr32(ehci_op + 0, (1 << 1));
    spins = 0;
    while (spins < 1000000) {
        if ((rd32(ehci_op + 0) & (1 << 1)) == 0) { break; }
        spins = spins + 1;
    }
    if ((rd32(ehci_op + 0) & (1 << 1)) != 0) {
        print("[ehci] reset timeout\n");
        return(-1);
    }
    wr32(ehci_op + 0x40, 1); // CONFIGFLAG
    wr32(ehci_op + 0x08, 0); // USBINTR off
    // async head QH (reclaim head)
    ehci_head = kmalloc_aligned(128, 64);
    if (ehci_head == 0) { return(-1); }
    memset(ehci_head, 0, 128);
    u32 hinfo = (1 << 15) | (2 << 16); // HEAD bit, mps 2 dummy
    mem_store_u32(ehci_head + 4, hinfo);
    mem_store_u32(ehci_head + 8, 0);
    qh_set_overlay_idle(ehci_head);
    mem_store_u32(ehci_head, (u32)ehci_head | 2);
    ehci_tail = ehci_head;
    wr32(ehci_op + 0x18, (u32)ehci_head); // ASYNCLISTADDR
    // run + async enable
    wr32(ehci_op + 0, (1 << 0) | (1 << 5));
    spins = 0;
    while (spins < 100000) {
        u32 sts = rd32(ehci_op + 4);
        if ((sts & (1 << 15)) != 0 && (sts & 1) == 0) { break; }
        spins = spins + 1;
    }
    if ((rd32(ehci_op + 4) & (1 << 15)) == 0) {
        print("[ehci] async schedule did not start sts=");
        printhex((u64)rd32(ehci_op + 4)); print("\n");
        return(-1);
    }
    print("[ehci] controller running\n");
    u32 p = 0;
    while (p < ehci_nports) {
        if (port_reset_and_enumerate(p) == 0) { return(0); }
        p = p + 1;
    }
    print("[ehci] no storage device enumerated\n");
    return(-1);
}
