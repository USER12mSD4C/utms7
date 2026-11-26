sc.false

// Runtime/model config. No f32/f64 full-model training.

const UZ_DTYPE_F16 = 1;
const UZ_DTYPE_I8 = 2;
const UZ_DTYPE_I4 = 3;
const UZ_DTYPE_BF16 = 4;

struct UzConfig {
    u32 hidden;
    u32 layers;
    u32 vocab;
    u32 ctx;
    u32 tt_rank;
    u32 num_experts;
    u32 window;
    u32 update_interval;
    u32 dtype_weights;
    u32 dtype_accum;     // 0 = local f32 accumulators only
    u32 max_batch;
}

fn uz_config_default(UzConfig* c) -> u32 {
    c.hidden = 768;
    c.layers = 12;
    c.vocab = 50257;
    c.ctx = 1024;
    c.tt_rank = 64;
    c.num_experts = 6;
    c.window = 4096;
    c.update_interval = 10000;
    c.dtype_weights = UZ_DTYPE_F16;
    c.dtype_accum = 0;
    c.max_batch = 1;
    return(0);
}

fn uz_config_validate(UzConfig* c) -> u32 {
    if (c.hidden == 0 || c.layers == 0 || c.vocab == 0 || c.ctx == 0) { return(0); }
    if (c.dtype_weights != UZ_DTYPE_F16 && c.dtype_weights != UZ_DTYPE_I8 && c.dtype_weights != UZ_DTYPE_I4 && c.dtype_weights != UZ_DTYPE_BF16) { return(0); }
    return(1);
}
