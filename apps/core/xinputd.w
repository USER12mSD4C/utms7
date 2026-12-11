sc.false

// xinputd - bridge kernel evdev input into Xorg's inputtest driver.
//
// The kernel's PS/2 mouse driver pushes EV_REL/EV_KEY events into
// /dev/input/event0.  Xorg's inputtest driver accepts synthetic events
// over a unix socket (xf86-input-inputtest-protocol.h).  This daemon
// connects to the driver sockets, performs the version handshake and
// forwards motion, button and key events.
//
// Protocol structs (x86_64, natural alignment):
//   header        { u32 length; u32 type; }
//   valuators     { u32 has_unaccelerated; u8 mask[8]; double[64]; double[64]; }
//                 -> 1040 bytes (mask padded to 8-byte alignment)
//   clientVersion { header; u16 major; u16 minor; }            -> 12
//   motion        { header; u32 is_absolute; valuators; }      -> 1056
//   button        { header; i32 is_absolute; i32 button; u32 is_press; valuators; } -> 1064
//   key           { header; i32 key_code; u32 is_press; }      -> 16

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;
extern fn open(u8* path, i32 flags, i32 mode) -> i32;
extern fn read(i32 fd, u8* buf, u64 n) -> i64;
extern fn write(i32 fd, u8* buf, u64 n) -> i64;
extern fn close(i32 fd) -> i32;

const SYS_socket = 41;
const SYS_connect = 42;
const SYS_sleep_ms = 1020;

const EV_SYN = 0;
const EV_KEY = 1;
const EV_REL = 2;
const REL_X = 0;
const REL_Y = 1;
const BTN_LEFT = 0x110;
const BTN_RIGHT = 0x111;
const BTN_MIDDLE = 0x112;
const REL_WHEEL = 8;

const EVT_CLIENT_VERSION = 0;
const EVT_MOTION = 2;
const EVT_BUTTON = 4;
const EVT_KEY = 5;

const MOTION_LEN = 1056;
const BUTTON_LEN = 1064;
const KEY_LEN = 16;

i32 xlog = -1;

fn logmsg(u8* m, u64 n) -> u64 {
    if (xlog >= 0) { write(xlog, m, n); }
    return(0);
}

u8[128] cv;
u8[128] sv;
u8[110] sa;
u8[24] inbuf;
u8[MOTION_LEN] evm;
u8[BUTTON_LEN] evb;
u8[KEY_LEN] evk;
u8[512] kstate; // last forwarded press state per evdev code (dedupe)

fn st16(u8* b, u64 off, u16 v) -> u64 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    return(off + 2);
}

fn st32(u8* b, u64 off, u32 v) -> u64 {
    b[off] = (u8)(v & 0xFF);
    b[off + 1] = (u8)((v >> 8) & 0xFF);
    b[off + 2] = (u8)((v >> 16) & 0xFF);
    b[off + 3] = (u8)((v >> 24) & 0xFF);
    return(off + 4);
}

fn st64(u8* b, u64 off, u64 v) -> u64 {
    st32(b, off, (u32)(v & 0xFFFFFFFF));
    st32(b, off + 4, (u32)(v >> 32));
    return(off + 8);
}

fn ld16(u8* b, u64 off) -> u16 {
    u16 v = (u16)b[off];
    v = (u16)(v | ((u16)b[off + 1] << 8));
    return(v);
}

fn ld32(u8* b, u64 off) -> u32 {
    u32 v = (u32)b[off];
    v = v | ((u32)b[off + 1] << 8);
    v = v | ((u32)b[off + 2] << 16);
    v = v | ((u32)b[off + 3] << 24);
    return(v);
}

// Exact IEEE-754 double bits for an integer (|n| < 2^53).
fn dbl(i32 n) -> u64 {
    if (n == 0) { return(0); }
    u64 sign = 0;
    u64 a = (u64)n;
    if (n < 0) { sign = 0x8000000000000000; a = (u64)(0 - (i64)n); }
    u64 e = 0;
    while ((a >> (e + 1)) != 0) { e = e + 1; }
    u64 m = 0;
    if (e <= 52) { m = a << (52 - e); } else { m = a >> (e - 52); }
    return(sign | ((1023 + e) << 52) | (m & 0xFFFFFFFFFFFFF));
}

fn press(i32 v) -> i32 { if (v != 0) { return(1); } return(0); }

fn init_events() -> u64 {
    st32(evm, 0, MOTION_LEN);
    st32(evm, 4, EVT_MOTION);
    st32(evm, 8, 0);            // is_absolute = 0
    st32(evm, 20, 3);           // mask: valuators 0 and 1 (x, y)
    st32(evb, 0, BUTTON_LEN);
    st32(evb, 4, EVT_BUTTON);
    st32(evb, 8, 0);            // is_absolute = 0
    st32(evk, 0, KEY_LEN);
    st32(evk, 4, EVT_KEY);
    return(0);
}

fn send_handshake(i32 fd) -> i32 {
    st32(cv, 0, 12);
    st32(cv, 4, EVT_CLIENT_VERSION);
    st16(cv, 8, 1);
    st16(cv, 10, 1);
    if (write(fd, cv, 12) != 12) { return(-1); }
    // The server answers with its version; not needed to inject events.
    return(0);
}

fn connect_socket(u8* path, u64 pathlen) -> i32 {
    for (u32 t = 0; t < 900; t++) {
        i32 fd = (i32)syscall(SYS_socket, 1, 1, 0, 0, 0, 0); // AF_UNIX, SOCK_STREAM
        if (fd < 0) { syscall(SYS_sleep_ms, 1000, 0, 0, 0, 0, 0); continue; }
        st16(sa, 0, 1);        // AF_UNIX
        for (u64 i = 0; i < pathlen; i++) { sa[2 + i] = path[i]; }
        sa[2 + pathlen] = 0;
        if (syscall(SYS_connect, (u64)fd, (u64)sa, 110, 0, 0, 0) == 0) { return(fd); }
        close(fd);
        syscall(SYS_sleep_ms, 1000, 0, 0, 0, 0, 0);
    }
    return(-1);
}

fn send_motion(i32 fd, i32 dx, i32 dy) -> i32 {
    st64(evm, 32, dbl(dx));
    st64(evm, 40, dbl(dy));
    return((i32)write(fd, evm, MOTION_LEN));
}

fn send_button(i32 fd, i32 button, i32 press) -> i32 {
    st32(evb, 12, (u32)button);
    st32(evb, 16, (u32)press);
    return((i32)write(fd, evb, BUTTON_LEN));
}

fn send_key(i32 fd, i32 code, i32 press) -> i32 {
    st32(evk, 8, (u32)code);
    st32(evk, 12, (u32)press);
    return((i32)write(fd, evk, KEY_LEN));
}

export fn main(i32 argc, u64 argv) -> i32 {
    argc = argc; argv = argv;
    init_events();
    xlog = open("/xorg/xi.log", 1 | 64 | 512, 0644);
    logmsg("start\n", 6);

    i32 kfd = connect_socket("/tmp/it-kbd.sock", 17);
    if (kfd < 0) { logmsg("no kbd sock\n", 12); return(1); }
    send_handshake(kfd);
    logmsg("kbd connected\n", 14);

    i32 pfd = connect_socket("/tmp/it-ptr.sock", 17);
    if (pfd < 0) { logmsg("no ptr sock\n", 12); return(2); }
    send_handshake(pfd);
    logmsg("ptr connected\n", 14);

    i32 efd = open("/dev/input/event0", 0, 0);
    if (efd < 0) { logmsg("no evdev\n", 9); return(3); }
    logmsg("evdev open\n", 11);

    i32 dx = 0;
    i32 dy = 0;
    i32 last_l = 0;
    i32 last_r = 0;
    i32 last_m = 0;
    while (1) {
        i64 r = read(efd, inbuf, 24);
        if (r < 24) {
            syscall(SYS_sleep_ms, 2, 0, 0, 0, 0, 0);
            continue;
        }
        u16 et = ld16(inbuf, 16);
        u16 ec = ld16(inbuf, 18);
        i32 ev = (i32)ld32(inbuf, 20);
        if (et == EV_REL) {
            if (ec == REL_X) { dx = dx + ev; }
            else if (ec == REL_Y) { dy = dy + ev; }
            else if (ec == REL_WHEEL) {
                // no wheel source in the kernel yet; forward as buttons 4/5
                if (ev < 0) { send_button(pfd, 5, 1); send_button(pfd, 5, 0); }
                else if (ev > 0) { send_button(pfd, 4, 1); send_button(pfd, 4, 0); }
            }
        } else if (et == EV_KEY) {
            // The kernel re-sends absolute button state with every mouse
            // packet and make codes on key repeat. Forward transitions only.
            if (ec == BTN_LEFT) {
                i32 pr = press(ev);
                if (pr != last_l) { send_button(pfd, 1, pr); last_l = pr; }
            } else if (ec == BTN_RIGHT) {
                i32 pr = press(ev);
                if (pr != last_r) { send_button(pfd, 3, pr); last_r = pr; }
            } else if (ec == BTN_MIDDLE) {
                i32 pr = press(ev);
                if (pr != last_m) { send_button(pfd, 2, pr); last_m = pr; }
            } else if (kfd >= 0) {
                if (ec < 512) {
                    i32 pr = press(ev);
                    if ((i32)kstate[ec] != pr) {
                        kstate[ec] = (u8)pr;
                        send_key(kfd, (i32)ec + 8, pr);
                    }
                }
            }
        } else if (et == EV_SYN) {
            if (dx != 0 || dy != 0) {
                send_motion(pfd, dx, dy);
                dx = 0;
                dy = 0;
            }
        }
    }
    return(0);
}
