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
