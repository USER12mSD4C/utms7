/* C mirror of the Wand PLL structs in i915_dpll.w.
 * All fields are u32; the Wand ABI for all-u32 structs matches C exactly.
 */
#ifndef I915_DPLL_H
#define I915_DPLL_H

#include "types.h"

typedef struct {
    u32 dot_min, dot_max, vco_min, vco_max;
    u32 n_min, n_max, m_min, m_max;
    u32 m1_min, m1_max, m2_min, m2_max;
    u32 p_min, p_max, p1_min, p1_max;
    u32 p2_slow, p2_fast;
} i915_dpll_limit_t;

typedef struct {
    u32 n, m1, m2, p1, p2;
    u32 m, p, vco, dot;
} i915_dpll_t;

/* Wand exports */
u32 i915_find_best_dpll(i915_dpll_limit_t* limit, u32 target, u32 refclk,
                        u32 p2, i915_dpll_t* best);
u32 i915_compute_fp(i915_dpll_t* c);
u32 i915_needs_cb_tune(i915_dpll_t* c, u32 factor);
u32 i915_compute_dpll_reg(i915_dpll_t* c, u32 is_lvds, u32 use_ssc, u32 factor);
u32 i915_limits_dual_lvds(i915_dpll_limit_t* l);
u32 i915_limits_single_lvds(i915_dpll_limit_t* l);
u32 i915_fp_decode(u32 fp0, u32 dpll_reg, i915_dpll_t* out);
u32 i915_dot_for_refclk(u32 fp0, u32 dpll_reg, u32 refclk, i915_dpll_t* out);
u32 i915_calc_params(i915_dpll_t* c, u32 refclk);

/* C helpers */
void i915_dpll_limit_lvds_single(i915_dpll_limit_t* l, u32 refclk_is_100m);
void i915_dpll_limit_lvds_dual(i915_dpll_limit_t* l, u32 refclk_is_100m);

#endif
