sc.false

// UTMS7 kconfig - Wand config editor.
// Generates .config and include/config.h.
// Values: y=builtin, m=module(.ko), w=wexp module, n=disabled.

extern fn open(u8* path, i32 flags, i32 mode) -> i32;
extern fn close(i32 fd) -> i32;
extern fn read(i32 fd, u64 buf, u64 len) -> i64;
extern fn write(i32 fd, u64 buf, u64 len) -> i64;
extern fn malloc(u64 n) -> u64;
extern fn free(u64 p) -> u64;
extern fn memset(u64 p, i32 c, u64 n) -> u64;
extern fn memcpy(u64 d, u64 s, u64 n) -> u64;
extern fn strlen(u64 s) -> u32;
extern fn strcmp(u64 a, u64 b) -> i32;
extern fn strncmp(u64 a, u64 b, u64 n) -> i32;
extern fn strcpy(u64 d, u64 s) -> u64;
extern fn strstr(u64 h, u64 n) -> u64;
extern fn snprintf(u64 buf, u64 sz, u64 fmt, u64 a1, u64 a2, u64 a3) -> i32;
extern fn system(u64 cmd) -> i32;
extern fn tcgetattr(i32 fd, u64 t) -> i32;
extern fn tcsetattr(i32 fd, i32 opt, u64 t) -> i32;

extern fn mem_load_u8(u64 a) -> u8;
extern fn mem_store_u8(u64 a, u8 v) -> u64;
extern fn mem_load_u32(u64 a) -> u32;
extern fn mem_store_u32(u64 a, u32 v) -> u64;

const O_RDONLY = 0;
const O_WRONLY = 1;
const O_CREAT = 64;
const O_TRUNC = 512;
const ICANON = 2;
const ECHO = 8;
const TCSANOW = 0;

fn put(u64 s) -> i64 { return(write(1, s, (u64)strlen(s))); }
fn putn(u64 s, u64 n) -> i64 { return(write(1, s, n)); }
fn streq(u64 a, u64 b) -> i32 { if (strcmp(a,b)==0) { return(1); } return(0); }
fn contains(u64 h, u64 n) -> i32 { if (strstr(h,n)!=0) { return(1); } return(0); }

fn read_file(u64 path, u64 out_size) -> u64 {
    i32 fd = open((u8*)path, O_RDONLY, 0);
    if (fd < 0) { mem_store_u32(out_size,0); return(0); }
    // simple: read up to 64K
    u64 buf = malloc(65536);
    if (buf==0) { close(fd); mem_store_u32(out_size,0); return(0); }
    memset(buf,0,65536);
    i64 n = read(fd, buf, 65535);
    close(fd);
    if (n < 0) { free(buf); mem_store_u32(out_size,0); return(0); }
    mem_store_u32(out_size, (u32)n);
    return(buf);
}

fn write_file(u64 path, u64 data, u64 len) -> i32 {
    i32 fd = open((u8*)path, O_WRONLY|O_CREAT|O_TRUNC, 420);
    if (fd < 0) { return(-1); }
    i64 w = write(fd, data, len);
    close(fd);
    if (w < 0) { return(-1); }
    return(0);
}

fn set_raw_mode(u64 old) -> i32 {
    u64 t = malloc(256);
    if (t==0) { return(-1); }
    if (tcgetattr(0, t) != 0) { free(t); return(-1); }
    memcpy(old, t, 256);
    // Linux termios: c_lflag at offset 12 (u32) on x86_64 glibc? typically offset 12.
    u32 lflag = mem_load_u32(t + 12);
    lflag = lflag & ~(ICANON | ECHO);
    mem_store_u32(t + 12, lflag);
    // VMIN=1, VTIME=0 at c_cc[6],c_cc[5] - offsets vary; but for simple TUI it's enough.
    i32 rc = tcsetattr(0, TCSANOW, t);
    free(t);
    return(rc);
}

fn restore_mode(u64 old) { tcsetattr(0, TCSANOW, old); }

fn read_key() -> i32 {
    u8 c = 0;
    u64 cp=malloc(1); mem_store_u8(cp,0); i64 n = read(0, cp, 1); c=mem_load_u8(cp); free(cp);
    if (n <= 0) { return(-1); }
    if (c == 27) {
        u64 b1=malloc(1); mem_store_u8(b1,0); i64 n1=read(0,b1,1); u8 s1=mem_load_u8(b1); free(b1);
        if (n1 <= 0) { return(27); }
        if (s1 == '[') {
            u64 b2=malloc(1); mem_store_u8(b2,0); i64 n2=read(0,b2,1); u8 s2=mem_load_u8(b2); free(b2);
            if (n2 <= 0) { return(27); }
            if (s2 == 'A') { return(1000); }
            if (s2 == 'B') { return(1001); }
            return(27);
        }
        return(27);
    }
    return((i32)c);
}

// Options table encoded as static arrays in code. Keep small and explicit.
const NOPT = 26;
fn opt_name(u32 i) -> u64 {
    if (i==0) { return("CONFIG_AI_SYSCALLS"); }
    if (i==1) { return("CONFIG_PROCFS"); }
    if (i==2) { return("CONFIG_DEVFS"); }
    if (i==3) { return("CONFIG_DRM"); }
    if (i==4) { return("CONFIG_I915"); }
    if (i==5) { return("CONFIG_AMDGPU"); }
    if (i==6) { return("CONFIG_NOUVEAU"); }
    if (i==7) { return("CONFIG_PS2_KEYBOARD"); }
    if (i==8) { return("CONFIG_PS2_MOUSE"); }
    if (i==9) { return("CONFIG_EVDEV"); }
    if (i==10) { return("CONFIG_AHCI"); }
    if (i==11) { return("CONFIG_UDISK"); }
    if (i==12) { return("CONFIG_USB"); }
    if (i==13) { return("CONFIG_USB_XHCI"); }
    if (i==14) { return("CONFIG_SOUND"); }
    if (i==15) { return("CONFIG_NET"); }
    if (i==16) { return("CONFIG_E1000"); }
    if (i==17) { return("CONFIG_RTL8139"); }
    if (i==18) { return("CONFIG_UFS"); }
    if (i==19) { return("CONFIG_FAT"); }
    if (i==20) { return("CONFIG_EXT4"); }
    if (i==21) { return("CONFIG_I915_DIAG"); }
    if (i==22) { return("CONFIG_SERIAL_LOG"); }
    if (i==23) { return("CONFIG_I915_MMIO_READONLY"); }
    if (i==24) { return("CONFIG_I915_HW_BRINGUP"); }
    if (i==25) { return("CONFIG_AMDGPU_HW_BRINGUP"); }
    return("CONFIG_AI_SYSCALLS");
}
fn opt_prompt(u32 i) -> u64 {
    if (i==0) { return("AI/math fast-path syscalls"); }
    if (i==1) { return("procfs (/proc)"); }
    if (i==2) { return("devfs (/dev)"); }
    if (i==3) { return("DRM/KMS core"); }
    if (i==4) { return("Intel i915"); }
    if (i==5) { return("AMD GPU"); }
    if (i==6) { return("Nouveau/NVIDIA"); }
    if (i==7) { return("PS/2 keyboard"); }
    if (i==8) { return("PS/2 mouse"); }
    if (i==9) { return("evdev"); }
    if (i==10) { return("AHCI/SATA"); }
    if (i==11) { return("UDISK"); }
    if (i==12) { return("USB core"); }
    if (i==13) { return("xHCI"); }
    if (i==14) { return("Sound core"); }
    if (i==15) { return("Network stack"); }
    if (i==16) { return("Intel e1000"); }
    if (i==17) { return("Realtek RTL8139"); }
    if (i==18) { return("UFS"); }
    if (i==19) { return("FAT"); }
    if (i==20) { return("ext4 (read)"); }
    if (i==21) { return("i915 diag"); }
    if (i==22) { return("Serial logging"); }
    if (i==23) { return("i915 MMIO read-only snapshot"); }
    if (i==24) { return("i915 hardware bringup"); }
    if (i==25) { return("amdgpu hardware bringup"); }
    return("");
}
fn opt_kind(u32 i) -> u8 { // b=bool, t=tristate
    if (i==0 || i==21 || i==22 || i==23 || i==24 || i==25) { return('b'); }
    return('t');
}
fn opt_def(u32 i) -> u8 {
    if (i==6) { return('n'); }
    if (i==24 || i==25) { return('n'); }
    return('y');
}

fn load_vals(u64 vals) {
    for (u32 i=0; i<NOPT; i++) { mem_store_u8(vals+i, opt_def(i)); }
    u64 szp=malloc(4); mem_store_u32(szp,0); u64 buf = read_file(".config", szp); u32 sz=mem_load_u32(szp); free(szp);
    if (buf==0) { return; }
    for (u32 i=0; i<NOPT; i++) {
        u64 name = opt_name(i);
        u64 p = strstr(buf, name);
        if (p==0) { continue; }
        u64 eq = p + (u64)strlen(name);
        if (mem_load_u8(eq) != '=') { continue; }
        u8 v = mem_load_u8(eq+1);
        if (v=='y'||v=='m'||v=='n'||v=='w') { mem_store_u8(vals+i, v); }
    }
    free(buf);
}

fn save_vals(u64 vals) -> i32 {
    u64 out = malloc(65536);
    if (out==0) { return(-1); }
    memset(out,0,65536);
    u64 p = out;
    strcpy(p, "# UTMS7 kernel configuration\n# y=builtin, m=module(.ko), w=wexp, n=disabled\n\n"); p=p+strlen(p);
    for (u32 i=0; i<NOPT; i++) {
        u8 v = mem_load_u8(vals+i);
        u64 line = malloc(256);
        // snprintf format limited in wand? use simple append
        strcpy(p, opt_name(i)); p=p+strlen(p);
        mem_store_u8(p,'='); p=p+1;
        mem_store_u8(p,v); p=p+1;
        mem_store_u8(p,'\n'); p=p+1;
        mem_store_u8(p,0);
        free(line);
    }
    i32 rc = write_file(".config", out, (u64)(p-out));
    // generate config.h
    u64 h = malloc(65536);
    if (h==0) { free(out); return(rc); }
    memset(h,0,65536);
    u64 hp=h;
    strcpy(hp,"/* Generated from .config - do not edit manually */\n#ifndef UTMS_CONFIG_H\n#define UTMS_CONFIG_H\n\n"); hp=hp+strlen(hp);
    for (u32 i2=0; i2<NOPT; i2++) {
        u8 v2 = mem_load_u8(vals+i2);
        u64 nm = opt_name(i2);
        if (v2=='y') {
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp," 1\n"); hp=hp+3;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_MODULE 0\n"); hp=hp+10;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_WEXP 0\n"); hp=hp+8;
        } else if (v2=='m') {
            strcpy(hp,"/* #undef "); hp=hp+10; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp," */\n"); hp=hp+4;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_MODULE 1\n"); hp=hp+10;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_WEXP 0\n"); hp=hp+8;
        } else if (v2=='w') {
            strcpy(hp,"/* #undef "); hp=hp+10; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp," */\n"); hp=hp+4;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_MODULE 0\n"); hp=hp+10;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_WEXP 1\n"); hp=hp+8;
        } else {
            strcpy(hp,"/* #undef "); hp=hp+10; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp," */\n"); hp=hp+4;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_MODULE 0\n"); hp=hp+10;
            strcpy(hp,"#define "); hp=hp+8; strcpy(hp,nm); hp=hp+strlen(nm); strcpy(hp,"_WEXP 0\n"); hp=hp+8;
        }
    }
    strcpy(hp,"\n#endif\n"); hp=hp+8;
    write_file("include/config.h", h, (u64)(hp-h));
    free(h); free(out);
    return(rc);
}

fn draw(u64 vals, u32 sel) {
    put("\x1b[2J\x1b[H");
    put(" UTMS7 kconfig (arrows/jk:move space/y/m/w/n:set s:save q:save+quit)\n");
    put(" y=builtin  m=module(.ko)  w=wexp module  n=disabled\n\n");
    for (u32 i=0; i<NOPT; i++) {
        u8 v = mem_load_u8(vals+i);
        u64 mark = "[ ]";
        if (v=='y') { mark="[*]"; }
        if (v=='m') { mark="[M]"; }
        if (v=='w') { mark="[W]"; }
        if (i==sel) { put("\x1b[7m"); }
        put(" "); put(mark); put(" ");
        put(opt_name(i)); put("  "); put(opt_prompt(i));
        if (opt_kind(i)=='b') { put("  (bool)"); } else { put("  (tri)"); }
        put("\x1b[0m\n");
    }
    put("\n");
}

export fn main(i32 argc, u64 argv) -> i32 {
    u64 vals = malloc(NOPT);
    if (vals==0) { return(1); }
    load_vals(vals);
    u64 old = malloc(256);
    if (old==0) { free(vals); return(1); }
    if (set_raw_mode(old) != 0) {
        // fallback: save defaults and exit
        save_vals(vals);
        free(old); free(vals);
        return(0);
    }
    u32 sel = 0;
    i32 running = 1;
    while (running != 0) {
        draw(vals, sel);
        i32 k = read_key();
        if (k==1000 || k=='k') { if (sel>0) { sel=sel-1; } }
        else if (k==1001 || k=='j') { if (sel+1<NOPT) { sel=sel+1; } }
        else if (k==' ' || k=='\n' || k==13) {
            u8 v = mem_load_u8(vals+sel);
            if (opt_kind(sel)=='b') { if (v=='y') { mem_store_u8(vals+sel,'n'); } else { mem_store_u8(vals+sel,'y'); } }
            else {
                if (v=='n') { mem_store_u8(vals+sel,'y'); }
                else if (v=='y') { mem_store_u8(vals+sel,'m'); }
                else if (v=='m') { mem_store_u8(vals+sel,'w'); }
                else { mem_store_u8(vals+sel,'n'); }
            }
        }
        else if (k=='y') { mem_store_u8(vals+sel,'y'); }
        else if (k=='n') { mem_store_u8(vals+sel,'n'); }
        else if (k=='m') { if (opt_kind(sel)!='b') { mem_store_u8(vals+sel,'m'); } }
        else if (k=='w') { if (opt_kind(sel)!='b') { mem_store_u8(vals+sel,'w'); } }
        else if (k=='s') { save_vals(vals); }
        else if (k=='q' || k==27) { save_vals(vals); running=0; }
    }
    restore_mode(old);
    put("\x1b[2J\x1b[Hsaved .config and include/config.h\n");
    free(old); free(vals);
    return(0);
}
