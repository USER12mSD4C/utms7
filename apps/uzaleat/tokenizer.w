sc.false

// BPE tokenizer compat with uzaLEAT tokenizer.bin. Parsing in C shim.

extern fn uz_tok_load_handle(u8* path) -> i32;
extern fn uz_tok_handle_ptr(i32 h) -> u64;
extern fn uz_tok_handle_count(i32 h) -> u32;
extern fn uz_tok_handle_free(i32 h) -> void;
extern fn uz_tok_save(u8* path, u8* merges, u32 merge_count) -> i32;
extern fn uz_puts(u8* s) -> i32;

struct UzTokenizer {
    i32 handle;
    u64 merges_ptr;
    u32 merge_count;
    u32 vocab_size;
}

fn uz_tok_init(UzTokenizer* t) -> u32 {
    t.handle = -1;
    t.merges_ptr = 0;
    t.merge_count = 0;
    t.vocab_size = 256;
    return(0);
}

fn uz_tok_load_file(UzTokenizer* t, u8* path) -> i32 {
    i32 h = uz_tok_load_handle(path);
    if (h < 0) { return(-1); }
    if (t.handle >= 0) { uz_tok_handle_free(t.handle); }
    t.handle = h;
    t.merges_ptr = uz_tok_handle_ptr(h);
    t.merge_count = uz_tok_handle_count(h);
    t.vocab_size = 256 + t.merge_count;
    return(0);
}

fn uz_tok_save_file(UzTokenizer* t, u8* path) -> i32 {
    if (t.merges_ptr == 0) { return(-1); }
    return(uz_tok_save(path, (u8*)t.merges_ptr, t.merge_count));
}

fn uz_tok_free(UzTokenizer* t) -> u32 {
    if (t.handle >= 0) { uz_tok_handle_free(t.handle); t.handle = -1; }
    t.merges_ptr = 0;
    t.merge_count = 0;
    t.vocab_size = 256;
    return(0);
}

fn uz_tok_vocab(UzTokenizer* t) -> u32 { return(t.vocab_size); }
