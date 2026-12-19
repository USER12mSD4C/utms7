sc.false

// utms-palette-test - render all 16 ANSI palette entries as background blocks.
// Used to verify kernel/drivers/gpu/drm.c ansi_palette (bright 9-14) visually
// via QEMU screendump.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;

u8[1] esc;
u8[2] init;

fn puts(u8* s) -> u64 {
    u64 n = 0;
    while (s[n] != 0) { n = n + 1; }
    syscall(1, 1, (u64)s, n, 0, 0, 0);
    return 0;
}

fn nl() -> u64 {
    return syscall(1, 1, (u64)"\n", 1, 0, 0, 0);
}

fn putnum(u64 v) -> u64 {
    u8[16] b;
    u64 i = 0;
    if (v == 0) { b[0] = 48; syscall(1, 1, (u64)b, 1, 0, 0, 0); return 0; }
    while (v > 0) { b[i] = (u8)(48 + (v % 10)); v = v / 10; i = i + 1; }
    while (i > 0) { i = i - 1; syscall(1, 1, (u64)(b + i), 1, 0, 0, 0); }
    return 0;
}

fn sgr(u64 code) -> u64 {
    syscall(1, 1, (u64)esc, 1, 0, 0, 0);
    puts("[");
    putnum(code);
    puts("m");
    return 0;
}

export fn main(i32 argc, u64 argv) -> i32 {
    (void)argc; (void)argv;
    esc[0] = 27;
    init[0] = 91; init[1] = 0;
    puts("UTMS7 PALETTE TEST\n");
    puts("normal 40-47 = 0-7, bright 100-107 = 8-15\n");
    sgr(40); puts("    0    "); sgr(0); nl();
    sgr(41); puts("    1    "); sgr(0); nl();
    sgr(42); puts("    2    "); sgr(0); nl();
    sgr(43); puts("    3    "); sgr(0); nl();
    sgr(44); puts("    4    "); sgr(0); nl();
    sgr(45); puts("    5    "); sgr(0); nl();
    sgr(46); puts("    6    "); sgr(0); nl();
    sgr(47); puts("    7    "); sgr(0); nl();
    sgr(100); puts("    8    "); sgr(0); nl();
    sgr(101); puts("    9    "); sgr(0); nl();
    sgr(102); puts("    10    "); sgr(0); nl();
    sgr(103); puts("    11    "); sgr(0); nl();
    sgr(104); puts("    12    "); sgr(0); nl();
    sgr(105); puts("    13    "); sgr(0); nl();
    sgr(106); puts("    14    "); sgr(0); nl();
    sgr(107); puts("    15    "); sgr(0); nl();
    puts("DONE\n");
    return 0;
}