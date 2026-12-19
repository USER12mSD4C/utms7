sc.false

// utms-palette-test - render all 16 ANSI palette entries as background blocks.
// Used to verify kernel/drivers/gpu/drm.c ansi_palette (bright 9-14) visually
// via QEMU screendump.  Prints a scrolled 4x4 grid so every entry is visible.

extern fn syscall(u64 num, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, u64 a6) -> i64;

u8[1] esc;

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
    puts("UTMS7 PALETTE TEST\n");
    u64 i = 0;
    while (i < 5) { nl(); i = i + 1; }
    // Row 1: 0-3 (normal backgrounds)
    sgr(40); puts("    0    "); sgr(41); puts("    1    ");
    sgr(42); puts("    2    "); sgr(43); puts("    3    "); nl();
    // Row 2: 4-7
    sgr(44); puts("    4    "); sgr(45); puts("    5    ");
    sgr(46); puts("    6    "); sgr(47); puts("    7    "); nl();
    // Row 3: 8-11 (bright backgrounds)
    sgr(100); puts("    8    "); sgr(101); puts("    9    ");
    sgr(102); puts("    10    "); sgr(103); puts("    11    "); nl();
    // Row 4: 12-15
    sgr(104); puts("    12    "); sgr(105); puts("    13    ");
    sgr(106); puts("    14    "); sgr(107); puts("    15    "); nl();
    puts("DONE\n");
    return 0;
}