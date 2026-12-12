sc.false

const G6_DPLL_VCO_ENABLE = 0x80000000;
const G6_DPLLB_MODE_LVDS = 0x08000000;
const G6_DPLLB_MODE_DAC_SERIAL = 0x04000000;
const G6_DPLLB_LVDS_P2_DIV_7 = 0x01000000;
const G6_DPLLB_LVDS_P2_DIV_14 = 0x00000000;
const G6_DPLL_DAC_P2_DIV_5 = 0x01000000;
const G6_DPLL_DAC_P2_DIV_10 = 0x00000000;
const G6_PLL_REF_SSC = 0x00006000;
const G6_PLL_REF_DREFCLK = 0x00000000;
const G6_DPLL_FPA_P1_SHIFT = 16;
const G6_DPLL_FPA1_P1_SHIFT = 0;

// Pure Gen6/ILK PLL computation, ported from Linux 4.19
// intel_display.c (g4x_find_best_dpll + ironlake_compute_dpll).
// No module state; everything is passed in via structs/locals.

struct WI915Limit version 1 {
    u32 dot_min version 1;
    u32 dot_max version 1;
    u32 vco_min version 1;
    u32 vco_max version 1;
    u32 n_min version 1;
    u32 n_max version 1;
    u32 m_min version 1;
    u32 m_max version 1;
    u32 m1_min version 1;
    u32 m1_max version 1;
    u32 m2_min version 1;
    u32 m2_max version 1;
    u32 p_min version 1;
    u32 p_max version 1;
    u32 p1_min version 1;
    u32 p1_max version 1;
    u32 p2_slow version 1;
    u32 p2_fast version 1;
}

struct WI915Dpll version 1 {
    u32 n version 1;
    u32 m1 version 1;
    u32 m2 version 1;
    u32 p1 version 1;
    u32 p2 version 1;
    u32 m version 1;
    u32 p version 1;
    u32 vco version 1;
    u32 dot version 1;
}

fn i915_dpll_m(u32 m1, u32 m2) -> u32 {
    return(5 * (m1 + 2) + (m2 + 2));
}

fn i915_round_close(u64 num, u64 den) -> u32 {
    return((num + den / 2) / den);
}

fn i915_calc_params(WI915Dpll* c*o, u32 refclk) -> u32 {
    c->m = i915_dpll_m(c->m1, c->m2);
    c->p = c->p1 * c->p2;
    if (c->p == 0) {
        c->vco = 0;
        c->dot = 0;
        return(0);
    }
    u64 den = (u64)c->n + 2;
    c->vco = (u32)i915_round_close((u64)refclk * (u64)c->m, den);
    c->dot = (u32)i915_round_close((u64)c->vco, (u64)c->p);
    return(c->dot);
}

fn i915_pll_valid(WI915Limit* limit, WI915Dpll* c) -> u32 {
    if (c->n < limit->n_min || c->n > limit->n_max) { return(0); }
    if (c->p1 < limit->p1_min || c->p1 > limit->p1_max) { return(0); }
    if (c->m2 < limit->m2_min || c->m2 > limit->m2_max) { return(0); }
    if (c->m1 < limit->m1_min || c->m1 > limit->m1_max) { return(0); }
    if (c->m1 <= c->m2) { return(0); }
    if (c->p < limit->p_min || c->p > limit->p_max) { return(0); }
    if (c->m < limit->m_min || c->m > limit->m_max) { return(0); }
    if (c->vco < limit->vco_min || c->vco > limit->vco_max) { return(0); }
    if (c->dot < limit->dot_min || c->dot > limit->dot_max) { return(0); }
    return(1);
}

fn i915_abs_diff(u32 a, u32 b) -> u32 {
    if (a > b) { return(a - b); }
    return(b - a);
}

fn i915_find_best_dpll(WI915Limit* limit, u32 target, u32 refclk, u32 p2, WI915Dpll* best*o) -> u32 {
    u32 err_most = (target >> 8) + (target >> 9);
    u32 found = 0;
    u32 max_n = limit->n_max;

    best->n = 0;
    best->m1 = 0;
    best->m2 = 0;
    best->p1 = 0;
    best->p2 = 0;
    best->m = 0;
    best->p = 0;
    best->vco = 0;
    best->dot = 0;

    u32 n = limit->n_min;
    while (n <= max_n) {
        u32 m1 = limit->m1_max;
        while (m1 >= limit->m1_min) {
            u32 m2 = limit->m2_max;
            while (m2 >= limit->m2_min) {
                u32 p1 = limit->p1_max;
                while (p1 >= limit->p1_min) {
                    WI915Dpll c;
                    c.n = n;
                    c.m1 = m1;
                    c.m2 = m2;
                    c.p1 = p1;
                    c.p2 = p2;
                    i915_calc_params(c*adr, refclk);
                    if (i915_pll_valid(limit, c*adr) != 0) {
                        u32 err = i915_abs_diff(c.dot, target);
                        if (err < err_most) {
                            best->n = c.n;
                            best->m1 = c.m1;
                            best->m2 = c.m2;
                            best->p1 = c.p1;
                            best->p2 = c.p2;
                            best->m = c.m;
                            best->p = c.p;
                            best->vco = c.vco;
                            best->dot = c.dot;
                            err_most = err;
                            max_n = n;
                            found = 1;
                        }
                    }
                    if (p1 == 0) { break; }
                    p1--;
                }
                if (m2 == 0) { break; }
                m2--;
            }
            if (m1 == 0) { break; }
            m1--;
        }
        n++;
    }
    return(found);
}

fn i915_compute_fp(WI915Dpll* c) -> u32 {
    return((c->n << 16) | (c->m1 << 8) | c->m2);
}

fn i915_needs_cb_tune(WI915Dpll* c, u32 factor) -> u32 {
    if (i915_dpll_m(c->m1, c->m2) < factor * c->n) { return(1); }
    return(0);
}

// Ironlake/SNB dual-channel LVDS limits (Linux intel_dpll.c
// ilk_limits_dual_lvds). Register values are actual-2 for n/m1/m2.
fn i915_limits_dual_lvds(WI915Limit* l) -> u32 {
    l->dot_min = 25000; l->dot_max = 350000;
    l->vco_min = 1760000; l->vco_max = 3510000;
    l->n_min = 1; l->n_max = 3;
    l->m_min = 79; l->m_max = 127;
    l->m1_min = 12; l->m1_max = 22;
    l->m2_min = 5; l->m2_max = 9;
    l->p_min = 14; l->p_max = 56;
    l->p1_min = 2; l->p1_max = 8;
    l->p2_slow = 7; l->p2_fast = 7;
    return(1);
}

// Ironlake/SNB single-channel LVDS limits (ilk_limits_single_lvds).
fn i915_limits_single_lvds(WI915Limit* l) -> u32 {
    l->dot_min = 25000; l->dot_max = 350000;
    l->vco_min = 1760000; l->vco_max = 3510000;
    l->n_min = 1; l->n_max = 3;
    l->m_min = 79; l->m_max = 118;
    l->m1_min = 12; l->m1_max = 22;
    l->m2_min = 5; l->m2_max = 9;
    l->p_min = 28; l->p_max = 112;
    l->p1_min = 2; l->p1_max = 8;
    l->p2_slow = 14; l->p2_fast = 14;
    return(1);
}

// Decode an FP0 register + DPLL register into divider fields.
// FP layout: n[23:16], m1[15:8], m2[7:0] (register values, actual-2).
// P1: one-hot in DPLL bits [21:16] (FPA0_P1) and [5:0] (FPA1_P1);
// p1 = bit_position + 1 within either field.
fn i915_fp_decode(u32 fp0, u32 dpll_reg, WI915Dpll* out*o) -> u32 {
    out->n = (fp0 >> 16) & 255;
    out->m1 = (fp0 >> 8) & 255;
    out->m2 = fp0 & 255;
    u32 p1bits = (dpll_reg >> 16) & 255;
    u32 p1 = 0;
    u32 i = 0;
    while (i < 8) {
        if ((p1bits & (1 << i)) != 0) { p1 = i + 1; break; }
        i = i + 1;
    }
    if (p1 == 0) {
        u32 b1 = dpll_reg & 255;
        i = 0;
        while (i < 8) {
            if ((b1 & (1 << i)) != 0) { p1 = i + 1; break; }
            i = i + 1;
        }
    }
    out->p1 = p1;
    if ((dpll_reg & G6_DPLLB_LVDS_P2_DIV_7) != 0) { out->p2 = 7; }
    else { out->p2 = 14; }
    return(1);
}

// Decode FP0+DPLL into dividers and compute the resulting dot clock for a
// candidate reference clock. Used to identify the BIOS refclk (96000 SSC /
// 120000 DREFCLK / 100000) by matching htotal*vtotal*refresh.
fn i915_dot_for_refclk(u32 fp0, u32 dpll_reg, u32 refclk, WI915Dpll* out*o) -> u32 {
    i915_fp_decode(fp0, dpll_reg, out*adr);
    return(i915_calc_params(out*adr, refclk));
}

fn i915_compute_dpll_reg(WI915Dpll* c, u32 is_lvds, u32 use_ssc, u32 factor) -> u32 {
    u32 reg = G6_DPLL_VCO_ENABLE;

    if (is_lvds != 0) {
        reg = reg | G6_DPLLB_MODE_LVDS;
        if (c->p2 == 7) { reg = reg | G6_DPLLB_LVDS_P2_DIV_7; }
        else { reg = reg | G6_DPLLB_LVDS_P2_DIV_14; }
    } else {
        reg = reg | G6_DPLLB_MODE_DAC_SERIAL;
        if (c->p2 == 5) { reg = reg | G6_DPLL_DAC_P2_DIV_5; }
        else { reg = reg | G6_DPLL_DAC_P2_DIV_10; }
    }

    if (use_ssc != 0) { reg = reg | G6_PLL_REF_SSC; }
    else { reg = reg | G6_PLL_REF_DREFCLK; }

    u32 p1bit = 1 << (c->p1 - 1);
    reg = reg | (p1bit << G6_DPLL_FPA_P1_SHIFT);
    reg = reg | (p1bit << G6_DPLL_FPA1_P1_SHIFT);
    return(reg);
}
