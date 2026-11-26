/* Gen6 (Sandy Bridge) display register definitions.
 *
 * Offsets and bitfields taken from Linux 4.19
 * drivers/gpu/drm/i915/i915_reg.h.  Only the registers needed for a
 * single-pipe LVDS modeset through FDI/PCH are listed.
 */
#ifndef I915_REGS_GEN6_H
#define I915_REGS_GEN6_H

/* CPU display plane / pipe (MMIO bar[0], display_mmio_offset = 0 on SNB) */
#define G6_DPLL_A                 0x6014
#define G6_DPLL_B                 0x6018
#define G6_FPA0                   0x6040
#define G6_FPA1                   0x6044
#define G6_FPB0                   0x6048
#define G6_FPB1                   0x604c
#define G6_FDI_TX_CTL_A           0x60100
#define G6_HTOTAL_A               0x60000
#define G6_HBLANK_A               0x60004
#define G6_HSYNC_A                0x60008
#define G6_VTOTAL_A               0x6000c
#define G6_VBLANK_A               0x60010
#define G6_VSYNC_A                0x60014
#define G6_VSYNCSHIFT_A           0x60028
#define G6_PIPE_DATA_M1_A         0x60030
#define G6_PIPE_DATA_N1_A         0x60034
#define G6_PIPE_LINK_M1_A         0x60040
#define G6_PIPE_LINK_N1_A         0x60044
#define G6_PIPEASRC               0x6001c
#define G6_PIPEACONF              0x70008
#define G6_DSPACNTR               0x70180
#define G6_DSPASTRIDE             0x70188
#define G6_DSPALINOFF             0x70184
#define G6_DSPATILEOFF            0x701a4
#define G6_DSPASURF               0x7019c
#define G6_DSPASURFLIVE           0x701ac

/* CPU DPLL bitfields (ironlake_compute_dpll) */
#define G6_DPLL_VCO_ENABLE        (1u << 31)
#define G6_DPLLB_MODE_LVDS        (2u << 26)
#define G6_DPLLB_MODE_DAC_SERIAL  (1u << 26)
#define G6_DPLLB_LVDS_P2_DIV_7    (1u << 24)
#define G6_DPLLB_LVDS_P2_DIV_14   (0u << 24)
#define G6_DPLL_DAC_P2_DIV_5      (1u << 24)
#define G6_DPLL_DAC_P2_DIV_10     (0u << 24)
#define G6_PLL_REF_DREFCLK        (0u << 13)
#define G6_PLL_REF_SSC            (3u << 13)
#define G6_DPLL_FPA_P1_SHIFT      16
#define G6_DPLL_FPA1_P1_SHIFT     0
#define G6_FP_CB_TUNE             (3u << 22)

/* PIPEACONF bits */
#define G6_PIPECONF_ENABLE        (1u << 31)
#define G6_PIPECONF_GAMMA         (1u << 24)
#define G6_PIPECONF_8BPC          (0u << 5)
#define G6_PIPECONF_PROGRESSIVE   (0u << 21)

/* DSPACNTR bits */
#define G6_DISPLAY_PLANE_ENABLE   (1u << 31)
#define G6_DISPPLANE_GAMMA_ENABLE (1u << 30)
#define G6_DISPPLANE_BGRX888      (6u << 26)
#define G6_DISPPLANE_RGBX888      (0xeu << 26)

/* FDI TX bits (CPU side) */
#define G6_FDI_TX_ENABLE          (1u << 31)
#define G6_FDI_TX_PLL_ENABLE      (1u << 14)
#define G6_FDI_TX_ENHANCE_FRAME   (1u << 18)
#define G6_FDI_LINK_TRAIN_PAT1    (0u << 28)
#define G6_FDI_LINK_TRAIN_PAT2    (1u << 28)
#define G6_FDI_LINK_TRAIN_NONE    (3u << 28)
#define G6_FDI_VOL_EMP_MASK       (0x3fu << 22)
#define G6_FDI_400MV_0DB_SNB_B    (0x0u << 22)
#define G6_FDI_400MV_6DB_SNB_B    (0x3au << 22)
#define G6_FDI_600MV_3_5DB_SNB_B  (0x39u << 22)
#define G6_FDI_800MV_0DB_SNB_B    (0x38u << 22)
#define G6_FDI_DP_PORT_WIDTH_SHIFT 19
#define G6_FDI_DP_PORT_WIDTH(w)   (((w) - 1) << G6_FDI_DP_PORT_WIDTH_SHIFT)

/* PCH display registers (same MMIO bar, offset 0xC0000+) */
#define G6_PCH_DPLL_A             0xc6014
#define G6_PCH_DPLL_B             0xc6018
#define G6_PCH_FPA0               0xc6040
#define G6_PCH_FPA1               0xc6044
#define G6_PCH_FPB0               0xc6048
#define G6_PCH_FPB1               0xc604c
#define G6_PCH_DPLL_SEL           0xc7000
#define G6_TRANS_DPLL_ENABLE(p)   (1u << ((p) * 4 + 3))
#define G6_TRANS_DPLLB_SEL(p)     (1u << ((p) * 4))

/* Panel power sequencing */
#define G6_PP_STATUS              0xc7200
#define G6_PP_CONTROL             0xc7204
#define G6_PP_ON_DELAYS           0xc7208
#define G6_PP_OFF_DELAYS          0xc720c
#define G6_PP_DIVISOR             0xc7210
#define G6_PP_ON                  (1u << 31)
#define G6_PP_READY               (1u << 30)
#define G6_PANEL_UNLOCK_REGS      (0xabcdu << 16)
#define G6_PANEL_POWER_ON         (1u << 0)
#define G6_PANEL_POWER_RESET      (1u << 1)
#define G6_PANEL_PORT_SELECT_LVDS (0u << 30)

/* LVDS port control.  Sandy Bridge is PCH-split: Linux
 * intel_lvds.c:865 uses PCH_LVDS (0xe1180), not the CPU-side LVDS
 * register (0x61180).  Programming 0x61180 leaves the real panel port
 * disabled and the PP_ON wait unsatisfied. */
#define G6_LVDS                   0x61180   /* CPU-side, pre-PCH only */
#define G6_PCH_LVDS               0xe1180   /* Sandy Bridge panel port */
#define G6_LVDS_DETECTED          (1u << 1) /* read-only, preserve */
#define G6_LVDS_PORT_EN           (1u << 31)
#define G6_LVDS_PIPE_SEL_CPT_MASK (3u << 29)
#define G6_LVDS_PIPE_SEL_CPT(p)   ((u32)(p) << 29)
#define G6_LVDS_A0A2_CLKA_POWER_UP (3u << 8)
#define G6_LVDS_B0B3_POWER_UP     (3u << 2)
#define G6_LVDS_CLKB_POWER_UP     (3u << 4)
#define G6_LVDS_A3_POWER_UP       (3u << 6)
#define G6_LVDS_HSYNC_POLARITY    (1u << 20)
#define G6_LVDS_VSYNC_POLARITY    (1u << 21)

/* PCH transcoder A (timings at 0xE0000, conf at 0xF0008) */
#define G6_PCH_TRANS_HTOTAL_A     0xe0000
#define G6_PCH_TRANS_HBLANK_A     0xe0004
#define G6_PCH_TRANS_HSYNC_A      0xe0008
#define G6_PCH_TRANS_VTOTAL_A     0xe000c
#define G6_PCH_TRANS_VBLANK_A     0xe0010
#define G6_PCH_TRANS_VSYNC_A      0xe0014
#define G6_PCH_TRANS_VSYNCSHIFT_A 0xe0028
#define G6_PCH_TRANS_DATA_M1_A    0xe0030
#define G6_PCH_TRANS_DATA_N1_A    0xe0034
#define G6_PCH_TRANS_LINK_M1_A    0xe0040
#define G6_PCH_TRANS_LINK_N1_A    0xe0044
#define G6_PCH_TRANS_CONF_A       0xf0008
#define G6_TRANS_ENABLE           (1u << 31)
#define G6_TRANS_STATE_MASK       (1u << 30)
#define G6_TRANS_STATE_ENABLE     (1u << 30)
#define G6_TRANS_STATE_DISABLE    (0u << 30)
#define G6_TRANS_PROGRESSIVE      (0u << 21)
/* Cougar Point timing override (Linux TRANS_CHICKEN2, 0xf0064) */
#define G6_TRANS_CHICKEN2_A       0xf0064
#define G6_TRANS_CHICKEN2_TIMING_OVERRIDE (1u << 31)
#define G6_TRANS_CHICKEN2_FRAME_START_MASK (3u << 27)

/* GGTT invalidate (Linux GFX_FLSH_CNTL_GEN6, 0x101008) */
#define G6_GFX_FLSH_CNTL         0x101008
#define G6_GFX_FLSH_CNTL_EN      (1u << 0)

/* FDI RX (PCH side) */
#define G6_FDI_RX_CTL_A           0xf000c
#define G6_FDI_RX_MISC_A          0xf0010
#define G6_FDI_RX_IIR_A           0xf0014
#define G6_FDI_RX_IMR_A           0xf0018
#define G6_FDI_RX_TUSIZE1_A       0xf0030
#define G6_FDI_RX_ENABLE          (1u << 31)
#define G6_FDI_RX_PLL_ENABLE      (1u << 13)
#define G6_FDI_RX_ENHANCE_FRAME   (1u << 6)
#define G6_FDI_PCDCLK             (1u << 4)
#define G6_FDI_8BPC               (0u << 16)
#define G6_FDI_LINK_TRAIN_PAT1_CPT (0u << 8)
#define G6_FDI_LINK_TRAIN_PAT2_CPT (1u << 8)
#define G6_FDI_LINK_TRAIN_NORMAL_CPT (3u << 8)
#define G6_FDI_LINK_TRAIN_MASK_CPT (3u << 8)
#define G6_FDI_RX_TP1_TO_TP2_48   (2u << 20)
#define G6_FDI_RX_FDI_DELAY_90    (0x90u << 0)
#define G6_FDI_RX_SYMBOL_LOCK     (1u << 9)
#define G6_FDI_RX_BIT_LOCK        (1u << 8)

/* Backlight (PCH-split PWM, Linux intel_backlight_regs.h) */
#define G6_BLC_PWM_CPU_CTL2       0x48250
#define G6_BLC_PWM_CPU_CTL        0x48254
#define G6_BLC_PWM_PCH_CTL1       0xc8250
#define G6_BLC_PWM_PCH_CTL2       0xc8254
#define G6_BLM_PWM_ENABLE         (1u << 31)
#define G6_BLM_PCH_PWM_ENABLE     (1u << 31)
#define G6_BLM_PCH_POLARITY       (1u << 29)
#define G6_BACKLIGHT_DUTY_MASK    0xffffu

#define G6_PFA_CTL                0x68080
#define G6_PFB_CTL                0x68880
#define G6_PFA_WIN_POS            0x68070
#define G6_PFA_WIN_SZ             0x68074
#define G6_PFB_WIN_POS            0x68870
#define G6_PFB_WIN_SZ             0x68874
#define G6_PF_ENABLE              (1u << 31)
#define G6_PF_FILTER_MED_3X3      (1u << 23)
#define G6_PF_WIN_XPOS_SHIFT      16
#define G6_PF_WIN_YPOS_MASK       0xffffu
#define G6_PF_WIN_XSIZE_SHIFT     16
#define G6_PF_WIN_YSIZE_MASK      0xffffu

/* GMBus (EDID) */
#define G6_GMBUS0                 0xc5100
#define G6_GMBUS1                 0xc5104
#define G6_GMBUS2                 0xc5108
#define G6_GMBUS3                 0xc510c
#define G6_GMBUS4                 0xc5110
#define G6_GMBUS5                 0xc5120

/* Timing helpers (matching Linux I915_WRITE of HTOTAL/HBLANK/HSYNC/etc.) */
#define G6_TIMING(total, active) \
    ((((u32)(total) - 1) << 16) | (((u32)(active) - 1) & 0xffff))
#define G6_BLANK(end, start) \
    ((((u32)(end) - 1) << 16) | (((u32)(start) - 1) & 0xffff))

#endif
