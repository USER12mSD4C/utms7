sc.false

// FLETTOHM-lite training skeleton. No f32/f64 full-model training.
// Weights stored f16/int8/int4; only small projected stats in f32 accumulators.

extern fn uz_puts(u8* s) -> i32;

const UZ_TRAIN_OK = 0;
const UZ_TRAIN_BLOCKED = -2001;

struct UzTrainState {
    u32 enabled;
    u32 pr;          // projection rank, small (e.g. 32/64)
    u32 out_dim;
    u32 tokens_seen;
}

fn uz_train_init(UzTrainState* t, u32 pr, u32 out_dim) -> u32 {
    t.enabled = 0;
    t.pr = pr;
    t.out_dim = out_dim;
    t.tokens_seen = 0;
    return(0);
}

fn uz_train_step_flettohm_lite(UzTrainState* t, u32* tokens, u32 n) -> i32 {
    // TODO: chunked CE, small-rank projected stats XTX/XTY in f32, apply deltas
    // directly to f16/int4 weights. Never allocate full-model f32/f64 copy.
    uz_puts("train: FLETTOHM-lite blocked pending f16 tensor/update syscalls\n");
    return(UZ_TRAIN_BLOCKED);
}
