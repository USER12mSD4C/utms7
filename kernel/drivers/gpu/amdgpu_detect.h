#ifndef AMDGPU_DETECT_H
#define AMDGPU_DETECT_H

#include "../../../include/types.h"

/* Wand decision tables (amdgpu_detect.w) */
u64 amdgpu_is_polaris10(u64 did);
u64 amdgpu_is_polaris11(u64 did);
u64 amdgpu_is_polaris12(u64 did);
u64 amdgpu_is_rx570(u64 did);
u64 amdgpu_is_vega_apu(u64 did);
u64 amdgpu_is_supported(u64 vendor, u64 did);
u64 amdgpu_mmio_bar(u64 did);
u64 amdgpu_fb_bar(u64 did);
u64 amdgpu_mmio_map_size(void);
u64 amdgpu_asic_kind(u64 did);
u64 amdgpu_vram_size_mb(u64 config_memsize_reg);
u64 amdgpu_vram_width(u64 mc_arb_ramcfg, u64 mc_shared_chmap);
u64 amdgpu_fb_base(u64 fb_location_reg);
u64 amdgpu_fb_offset(u64 fb_offset_reg);
typedef struct {
    u64 vram_end;
    u32 aper_low, aper_high;
} amdgpu_gmc_aperture_t;
u64 amdgpu_gmc_aperture(u64 vram_start, u64 vram_size, amdgpu_gmc_aperture_t* out);

typedef struct {
    u32 addr_lo, addr_hi, pitch_dwords, x_end, y_end;
} amdgpu_scanout_plan_t;
u64 amdgpu_dce11_scanout_plan(u64 is_apu, u64 fb_bar_phys, u64 fb_phys,
                              u64 pitch_bytes, u64 width, u64 height,
                              amdgpu_scanout_plan_t* out);
u64 amdgpu_feature_probe(void);
u64 amdgpu_feature_diag(void);
u64 amdgpu_feature_firmware(void);
u64 amdgpu_feature_gmc(void);
u64 amdgpu_feature_gem_vram(void);
u64 amdgpu_feature_sdma(void);
u64 amdgpu_feature_compute(void);
u64 amdgpu_fw_mc(void);
u64 amdgpu_fw_smc(void);
u64 amdgpu_fw_pfp(void);
u64 amdgpu_fw_me(void);
u64 amdgpu_fw_ce(void);
u64 amdgpu_fw_mec(void);
u64 amdgpu_fw_mec2(void);
u64 amdgpu_fw_rlc(void);
u64 amdgpu_fw_sdma(void);
u64 amdgpu_fw_sdma1(void);

#endif
