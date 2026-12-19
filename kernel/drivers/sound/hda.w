sc.false

// Intel HD Audio (Azalia) controller + codec playback in Wand.
// Poll-synchronous CORB/RIRB verb engine; widget walk to find an
// Audio Output DAC feeding a Pin Complex; one output stream (SDO0)
// running a cyclic tone buffer. Register offsets per Intel HDA spec
// / Linux include/sound/hda_register.h:
//   GCTL 0x08, STATESTS 0x0e, INTCTL 0x20,
//   CORB: LBASE 0x40 UBASE 0x44 WP 0x48 RP 0x4a CTL 0x4c SIZE 0x4e
//   RIRB: LBASE 0x50 UBASE 0x54 WP 0x58 RINTCNT 0x5a CTL 0x5c SIZE 0x5e
//   Streams: SDI0 0x80, SDO0 0x100 (stride 0x20);
//   SD_CTL +0x00, SD_STS +0x03, LPIB +0x04, CBL +0x08, LVI +0x0c,
//   FORMAT +0x12, BDLPL +0x18, BDLPU +0x1c.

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

u64 hda_mmio = 0;
u64 corb = 0;
u64 rirb = 0;
u32 corb_wp = 0;
u32 rirb_seen = 0;

fn r32(u64 off) -> u32 { return(mem_load_u32(hda_mmio + off)); }
fn w32(u64 off, u32 v) -> u64 { mem_store_u32(hda_mmio + off, v); return(0); }
fn r16(u64 off) -> u16 { return(mem_load_u16(hda_mmio + off)); }
fn w16(u64 off, u16 v) -> u64 { mem_store_u16(hda_mmio + off, v); return(0); }
fn w8(u64 off, u8 v) -> u64 { mem_store_u8(hda_mmio + off, v); return(0); }

fn delay_spin(u32 n) -> u64 {
    u32 i = 0;
    while (i < n) { i = i + 1; }
    return(0);
}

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

// Send a codec verb via the Immediate Command interface:
//   0x60 IC (command input), 0x64 IR (response), 0x68 IRS (status:
//   bit0 BUSY — writing 1 triggers execution, bit1 VALID = response
//   ready, bits7:4 codec addr of responder).
// Returns the low 16 bits of the response (0 on timeout).
fn verb(u32 codec, u32 node, u32 verb_id, u32 data) -> u32 {
    u32 cmd = (codec << 28) | (node << 20) | (verb_id << 8) | (data & 0xFF);
    u32 spins = 0;
    while (spins < 100000) {
        if ((r16(0x68) & 1) == 0) { break; }
        spins = spins + 1;
    }
    if ((r16(0x68) & 1) != 0) {
        print("[hda] verb BUSY stuck node="); printnum(node); print("\n");
        return(0);
    }
    w32(0x60, cmd);
    w16(0x68, 1); // IRS.BUSY=1 triggers command execution
    spins = 0;
    while (spins < 100000) {
        if ((r16(0x68) & 2) != 0) { break; } // IRS.VALID
        spins = spins + 1;
    }
    if ((r16(0x68) & 2) == 0) {
        print("[hda] verb timeout node="); printnum(node);
        print(" verb="); printhex((u64)verb_id);
        print(" irs="); printhex((u64)r16(0x68)); print("\n");
        return(0);
    }
    u32 resp = r32(0x64); // full 32-bit response word
    w16(0x68, 2); // clear VALID
    return(resp);
}

// Response payload (low 16 bits) of a verb.
fn verb_resp(u32 codec, u32 node, u32 verb_id, u32 data) -> u32 {
    return(verb(codec, node, verb_id, data) & 0xFFFF);
}

fn get_param(u32 codec, u32 node, u32 param) -> u32 {
    return(verb(codec, node, 0xF00, param));
}

// Widget type from GET_PARAMETER(0x09) caps: bits 23:20.
// 0=Audio Output(DAC) 1=Audio Input 2=Mixer 3=Selector 4=Pin 5=Power
fn widget_type(u32 codec, u32 node) -> u32 {
    return((get_param(codec, node, 0x09) >> 20) & 0xF);
}

// Unmute input amp (idx0) and output amp on a widget.
fn unmute(u32 codec, u32 node) -> u64 {
    verb(codec, node, 0x703, 0x0000); // input amp: gain 0, unmuted
    verb(codec, node, 0x703, 0x8000); // output amp: gain 0, unmuted
    return(0);
}

// Connection list count for a node (-1 unknown).
fn conn_count(u32 codec, u32 node) -> u32 {
    return(get_param(codec, node, 0x0E) & 0xFF);
}

// Node id of connection entry idx (verb 0xF02), 0xFF if none/range end.
fn conn_entry(u32 codec, u32 node, u32 idx) -> u32 {
    u32 r = verb(codec, node, 0xF02, idx);
    return(r & 0x7F);
}

export fn hda_init_controller(u8 bus, u8 slot, u8 func) -> i32 {
    print("[hda] init controller\n");
    u32 bar0 = pci_rd(bus, slot, func, 0x10);
    u32 bar1 = pci_rd(bus, slot, func, 0x14);
    u64 mmio_phys = ((u64)bar1 << 32) | (u64)(bar0 & ~0xF);
    if (mmio_phys == 0) { print("[hda] BAR0 zero\n"); return(-1); }
    u32 cmd = pci_rd(bus, slot, func, 0x04);
    cmd = cmd | (1 << 1) | (1 << 2); // MEM + BUSMASTER
    pci_wr(bus, slot, func, 0x04, cmd);
    mmio_register(mmio_phys, 0x10000);
    u64 off = 0;
    while (off < 0x10000) {
        paging_map(mmio_phys + off, mmio_phys + off, 3);
        off = off + 4096;
    }
    hda_mmio = mmio_phys;
    // controller reset
    w32(0x08, 0);
    delay_spin(200000);
    w32(0x08, 1);
    u32 spins = 0;
    while (spins < 100000) {
        if ((r32(0x08) & 1) != 0) { break; }
        spins = spins + 1;
    }
    if ((r32(0x08) & 1) == 0) { print("[hda] reset timeout\n"); return(-1); }
    u32 sts = (u32)r16(0x0e);
    print("[hda] STATESTS="); printhex((u64)sts); print("\n");
    if ((sts & 1) == 0) { print("[hda] no codec 0 present\n"); return(-1); }
    // CORB/RIRB rings (256 entries)
    corb = kmalloc_aligned(1024, 128);
    rirb = kmalloc_aligned(1024, 128);
    if (corb == 0 || rirb == 0) { print("[hda] ring alloc fail\n"); return(-1); }
    memset(corb, 0, 1024);
    memset(rirb, 0, 1024);
    w32(0x40, (u32)corb);
    w32(0x44, (u32)(corb >> 32));
    w32(0x50, (u32)rirb);
    w32(0x54, (u32)(rirb >> 32));
    w8(0x4e, 3); // CORBSIZE 256
    w8(0x5e, 3); // RIRBSIZE 256
    w16(0x4a, 0x8000); // CORBRP reset
    spins = 0;
    while (spins < 100000) {
        if ((r16(0x4a) & 0x8000) == 0) { break; }
        spins = spins + 1;
    }
    w16(0x58, 0x8000); // RIRBWP reset
    spins = 0;
    while (spins < 100000) {
        if ((r16(0x58) & 0x8000) == 0) { break; }
        spins = spins + 1;
    }
    w16(0x48, 0);
    corb_wp = 0;
    // RIRBWP after reset reads 0; prime seen-marker with current value
    rirb_seen = (u32)r16(0x58) & 0xFF;
    w8(0x4c, 2); // CORBCTL RUN
    w8(0x5c, 1); // RIRBCTL RUN
    w32(0x20, 0); // INTCTL off (polled)
    // codec power up (root node D0)
    verb(0, 0, 0x705, 0x0000);
    delay_spin(100000);
    u32 vendor = get_param(0, 0, 0x00);
    print("[hda] codec0 vendor="); printhex((u64)vendor); print("\n");
    u32 ncraw = verb(0, 0, 0xF00, 0x04);
    print("[hda] nodecount raw="); printhex((u64)ncraw); print("\n");
    u32 start_node = (ncraw >> 16) & 0xFFFF;
    u32 node_count = (ncraw & 0xFFFF) + 1;
    if (start_node == 0) { start_node = 1; }
    if (node_count == 1 || node_count > 64) { node_count = 32; }
    print("[hda] nodes start="); printnum(start_node);
    print(" count="); printnum(node_count); print("\n");
    // Walk widgets by scanning node ids (QEMU's root NODE_COUNT is
    // unreliable); stop after a run of empty nodes.
    u32 dac = 0;
    u32 pin = 0;
    u32 afg = start_node;
    u32 nid = start_node;
    u32 misses = 0;
    while (nid < 64) {
        u32 caps = get_param(0, nid, 0x09);
        u32 type = (caps >> 20) & 0xF;
        if (caps == 0 && nid != start_node) {
            misses = misses + 1;
            if (misses >= 8) { break; }
            nid = nid + 1;
            continue;
        }
        misses = 0;
        print("[hda] node="); printnum(nid);
        print(" type="); printnum(type);
        print(" caps="); printhex((u64)caps); print("\n");
        if (type == 0 && dac == 0 && nid != start_node) { dac = nid; }  // Audio Output
        else if (type == 4 && pin == 0) { pin = nid; }                   // Pin Complex
        nid = nid + 1;
    }
    print("[hda] afg="); printnum(afg); print(" dac="); printnum(dac); print(" pin="); printnum(pin); print("\n");
    if (dac == 0 || pin == 0) { print("[hda] no DAC/pin found\n"); return(-1); }
    if (afg != 0) { verb(0, afg, 0x705, 0x0000); }
    verb(0, dac, 0x705, 0x0000);
    verb(0, pin, 0x705, 0x0000);
    // Unmute path: pin <- ... <- DAC. Walk connections backwards from
    // pin a few hops, unmuting every widget on the way until the DAC.
    u32 cur = pin;
    u32 hops = 0;
    while (hops < 4) {
        unmute(0, cur);
        if (cur == dac) { break; }
        u32 cnt = conn_count(0, cur);
        if (cnt == 0 || cnt > 16) { break; }
        u32 nextn = 0;
        u32 ci = 0;
        while (ci < cnt) {
            u32 e = conn_entry(0, cur, ci);
            print("[hda] conn node="); printnum(cur); print(" idx="); printnum(ci); print(" -> "); printnum(e); print("\n");
            if (e == dac) { nextn = e; break; }
            if (nextn == 0) { nextn = e; }
            ci = ci + 1;
        }
        if (nextn == 0) { break; }
        cur = nextn;
        hops = hops + 1;
    }
    unmute(0, dac);
    if (afg != 0) { unmute(0, afg); }
    // DAC: SET_CHANNEL_STREAMID (stream tag 1 in bits7:4, channels-1
    // in bits3:0), then SET_STREAM_FORMAT with AC_FMT value
    // (48kHz base, mult0 div0, 16-bit, 2ch => 0x11).
    verb(0, dac, 0x706, 0x11);
    verb(0, dac, 0x200, 0x11);
    // Pin OUT enable (line out)
    verb(0, pin, 0x707, 0x40);
    unmute(0, pin);
    // ---- output stream SDO0 (0x100) ----
    u64 sd = hda_mmio + 0x100;
    w32(0x100, 0); // stop
    delay_spin(50000);
    u64 audiobuf = kmalloc_aligned(16384, 4096);
    u64 bdl = kmalloc_aligned(256, 128);
    if (audiobuf == 0 || bdl == 0) { print("[hda] stream alloc fail\n"); return(-1); }
    // square wave 440Hz at 48kHz stereo 16-bit, amplitude 6000
    u32 si = 0;
    while (si < 4096) {
        i32 v = -6000;
        if (((si / 54) & 1) == 0) { v = 6000; }
        mem_store_u16(audiobuf + (u64)si * 4, (u16)v);
        mem_store_u16(audiobuf + (u64)si * 4 + 2, (u16)v);
        si = si + 1;
    }
    u32 bi = 0;
    while (bi < 4) {
        mem_store_u32(bdl + (u64)bi * 16, (u32)(audiobuf + (u64)bi * 4096));
        mem_store_u32(bdl + (u64)bi * 16 + 4, (u32)((audiobuf + (u64)bi * 4096) >> 32));
        mem_store_u16(bdl + (u64)bi * 16 + 8, 4096);
        mem_store_u16(bdl + (u64)bi * 16 + 10, 0);
        bi = bi + 1;
    }
    mem_store_u32(sd + 0x18, (u32)bdl);
    mem_store_u32(sd + 0x1c, (u32)(bdl >> 32));
    mem_store_u32(sd + 0x08, 16384);      // CBL
    mem_store_u16(sd + 0x0c, 3);          // LVI = last entry
    mem_store_u16(sd + 0x12, 0x0011);     // FORMAT: AC_FMT 48kHz 16-bit 2ch
    mem_store_u32(sd + 0x00, (1 << 20) | (1 << 4) | 2); // tag1 | DEIE | RUN(bit1; bit0=SRST)
    // poll LPIB progress
    u32 pos0 = mem_load_u32(sd + 0x04);
    delay_spin(3000000);
    u32 pos1 = mem_load_u32(sd + 0x04);
    u32 sdsts = mem_load_u32(sd + 0x00) >> 24;
    print("[hda] stream LPIB "); printnum(pos0); print(" -> "); printnum(pos1);
    print(" STS="); printhex((u64)sdsts); print("\n");
    delay_spin(3000000);
    u32 pos2 = mem_load_u32(sd + 0x04);
    print("[hda] LPIB later="); printnum(pos2); print("\n");
    if (pos0 != pos1 || pos1 != pos2) {
        print("HDAAUDIOPASS\n");
        return(0);
    }
    print("[hda] stream not advancing\n");
    return(-1);
}
