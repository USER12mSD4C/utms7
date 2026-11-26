sc.false

// Inference MVP wired to UTMS ai_buf f16 ABI (1050-1063).
// 4B/f16-quantized target: weights live in ai buffers loaded from ULEAT2 via buf_load_file.
// No f32/f64 full-model training/copy. f32 accum is kernel-local inside GEMM.

extern fn uz_puts(u8* s) -> i32;
extern fn utms_ai_buf_create(u64 bytes, i32 dtype) -> i32;
extern fn utms_ai_buf_destroy(i32 h) -> i32;
extern fn utms_ai_buf_write(i32 h, u64 off, u8* src, u64 n) -> i32;
extern fn utms_ai_buf_read(i32 h, u64 off, u8* dst, u64 n) -> i32;
extern fn utms_ai_buf_fill_f16(i32 h, u64 n, u16 bits) -> i32;
extern fn utms_ai_gemm_f16_f32(i32 ha, i32 hb, i32 ho, i32 m, i32 n, i32 k) -> i32;
extern fn utms_ai_rmsnorm_f16(i32 hx, i32 hw, i32 ho, i32 n, u16 eps_bits) -> i32;
extern fn utms_ai_softmax_f16(i32 hx, i32 ho, i32 n) -> i32;
extern fn utms_ai_silu_mul_f16(i32 hg, i32 hu, i32 ho, i32 n) -> i32;
extern fn utms_ai_add_f16(i32 ha, i32 hb, i32 ho, i32 n) -> i32;
extern fn utms_ai_emb_f16(i32 htbl, i32 idx, i32 ho, i32 dim) -> i32;
extern fn utms_ai_argmax_f16(i32 hx, i32 n, u32* idx, u16* val_bits) -> i32;

const UZ_DTYPE_F16 = 1;
const UZ_ERR_NO_WEIGHTS = -1001;
const UZ_ERR_NO_ROPE = -1002;
const UZ_ERR_NO_KV = -1003;

struct UzInferState {
    u32 loaded;
    u32 vocab;
    u32 hidden;
    u32 layers;
    u32 ctx;
    i32 emb_h;    // ai_buf handle for embedding [vocab,hidden] f16
    i32 norm_w_h; // final norm weight f16
    i32 head_h;   // lm head [vocab,hidden] f16 (or tied)
    i32 tmp_h;    // scratch f16 [hidden]
    i32 logits_h; // f16 [vocab]
}

fn uz_infer_init(UzInferState* s) -> u32 {
    s.loaded = 0; s.vocab = 0; s.hidden = 0; s.layers = 0; s.ctx = 0;
    s.emb_h = -1; s.norm_w_h = -1; s.head_h = -1; s.tmp_h = -1; s.logits_h = -1;
    return(0);
}

fn uz_infer_set_weights(UzInferState* s, i32 emb_h, i32 norm_w_h, i32 head_h, u32 vocab, u32 hidden, u32 layers, u32 ctx) -> i32 {
    s.emb_h = emb_h; s.norm_w_h = norm_w_h; s.head_h = head_h;
    s.vocab = vocab; s.hidden = hidden; s.layers = layers; s.ctx = ctx;
    if (s.tmp_h < 0) { s.tmp_h = utms_ai_buf_create((u64)hidden * 2, UZ_DTYPE_F16); }
    if (s.logits_h < 0) { s.logits_h = utms_ai_buf_create((u64)vocab * 2, UZ_DTYPE_F16); }
    if (s.tmp_h < 0 || s.logits_h < 0) { return(-1); }
    s.loaded = 1;
    return(0);
}

fn uz_infer_release(UzInferState* s) -> u32 {
    if (s.tmp_h >= 0) { utms_ai_buf_destroy(s.tmp_h); s.tmp_h = -1; }
    if (s.logits_h >= 0) { utms_ai_buf_destroy(s.logits_h); s.logits_h = -1; }
    s.loaded = 0;
    return(0);
}

// MVP forward: embedding lookup + final rmsnorm + lm_head gemm + argmax.
// Missing: TT/SLESA layers, RoPE, KV cache, softmax sampling, quant dequant.
fn uz_infer_forward_step(UzInferState* s, u32 token, u32 pos) -> i32 {
    if (s.loaded == 0) { return(UZ_ERR_NO_WEIGHTS); }
    if (s.emb_h < 0 || s.head_h < 0) { return(UZ_ERR_NO_WEIGHTS); }
    i32 rc = utms_ai_emb_f16(s.emb_h, (i32)token, s.tmp_h, (i32)s.hidden);
    if (rc < 0) { return(rc); }
    if (s.norm_w_h >= 0) {
        rc = utms_ai_rmsnorm_f16(s.tmp_h, s.norm_w_h, s.tmp_h, (i32)s.hidden, 0);
        if (rc < 0) { return(rc); }
    }
    // logits = head[vocab,hidden] * tmp[hidden,1] -> [vocab,1]
    rc = utms_ai_gemm_f16_f32(s.head_h, s.tmp_h, s.logits_h, (i32)s.vocab, (i32)s.hidden, 1);
    if (rc < 0) { return(rc); }
    u32 idx = 0;
    u16 vb = 0;
    rc = utms_ai_argmax_f16(s.logits_h, (i32)s.vocab, idx, vb);
    if (rc < 0) { return(rc); }
    return((i32)idx);
}

fn uz_infer_generate(UzInferState* s, u32* prompt, u32 prompt_n, u32 max_new, u32* out, u32 out_cap) -> i32 {
    if (s.loaded == 0) { return(UZ_ERR_NO_WEIGHTS); }
    u32 nout = 0;
    u32 pos = 0;
    u32 last = 0;
    for (u32 i = 0; i < prompt_n; i++) { last = prompt[i]; pos = pos + 1; }
    for (u32 i = 0; i < max_new && nout < out_cap; i++) {
        i32 next = uz_infer_forward_step(s, last, pos);
        if (next < 0) { return(next); }
        out[nout] = (u32)next;
        nout = nout + 1;
        last = (u32)next;
        pos = pos + 1;
    }
    return((i32)nout);
}
