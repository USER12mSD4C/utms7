sc.false

extern fn uz_puts(u8* s) -> i32;
extern fn uz_streq(u8* a, u8* b) -> i32;
extern fn uz_uleat_to_uleat2(u8* in_path, u8* out_path) -> i32;
extern fn uz_uleat2_info(u8* path) -> i32;
extern fn uz_file_exists(u8* path) -> i32;

extern fn uz_tok_load_file(u64 t, u8* path) -> i32;
extern fn uz_tok_init(u64 t) -> u32;
extern fn uz_tok_vocab(u64 t) -> u32;
extern fn uz_tok_free(u64 t) -> u32;

struct UzTokShim { i32 handle; u64 merges_ptr; u32 merge_count; u32 vocab_size; }
struct UzConfigShim { u32 hidden; u32 layers; u32 vocab; u32 ctx; u32 tt_rank; u32 num_experts; u32 window; u32 update_interval; u32 dtype_weights; u32 dtype_accum; u32 max_batch; }
struct UzInferShim { u32 loaded; u32 vocab; u32 hidden; u32 layers; u32 ctx; u64 weight_map_ptr; }

extern fn uz_config_default(u64 c) -> u32;
extern fn uz_config_validate(u64 c) -> u32;
extern fn uz_infer_init(u64 s) -> u32;
extern fn uz_infer_probe_syscalls() -> i32;

fn usage() -> u32 {
    uz_puts("uzaleat - UTMS7/Wand uzaLEAT port skeleton\n");
    uz_puts("usage:\n");
    uz_puts("  uzaleat convert <in.uleat> <out.uleat2>\n");
    uz_puts("  uzaleat info <model.uleat2>\n");
    uz_puts("  uzaleat tokinfo <tokenizer.bin>\n");
    uz_puts("  uzaleat probe\n");
    uz_puts("notes: no f32/f64 full-model training; 4B f16/int4 target needs new tensor syscalls\n");
    return(0);
}

fn cmd_probe() -> i32 {
    i32 rc = uz_infer_probe_syscalls();
    uz_puts("probe rc="); 
    // simple sign print via C shim would be better; keep minimal
    if (rc < 0) { uz_puts("-1\n"); } else { uz_puts("ok\n"); }
    return(rc);
}

export fn main(i32 argc, u64 argv) -> i32 {
    if (argc < 2) { usage(); return(1); }
    // Wand/C argv interop is shim-dependent; this main is a compile-oriented skeleton.
    // The C shim entry in uzaleat_shim.c provides uz_main for hosted tests.
    usage();
    return(0);
}
