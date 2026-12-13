sc.false

// Polaris10/RX570 DID table. Source: Linux 7.2.1
// drivers/gpu/drm/amd/amdgpu/amdgpu_drv.c CHIP_POLARIS10 entries.
// Keep this table authoritative for UTMS7 probe decisions.

fn amdgpu_is_polaris10(u64 did) -> u64 {
    if (did == 0x67C0) { return(1); }
    if (did == 0x67C1) { return(1); }
    if (did == 0x67C2) { return(1); }
    if (did == 0x67C4) { return(1); }
    if (did == 0x67C7) { return(1); }
    if (did == 0x67C8) { return(1); }
    if (did == 0x67C9) { return(1); }
    if (did == 0x67CA) { return(1); }
    if (did == 0x67CC) { return(1); }
    if (did == 0x67CF) { return(1); }
    if (did == 0x67D0) { return(1); }
    if (did == 0x67DF) { return(1); }
    if (did == 0x6FDF) { return(1); }
    return(0);
}

fn amdgpu_is_polaris11(u64 did) -> u64 {
    if (did == 0x67E0) { return(1); }
    if (did == 0x67E1) { return(1); }
    if (did == 0x67E3) { return(1); }
    if (did == 0x67E7) { return(1); }
    if (did == 0x67E8) { return(1); }
    if (did == 0x67E9) { return(1); }
    if (did == 0x67EB) { return(1); }
    if (did == 0x67EF) { return(1); }
    if (did == 0x67FF) { return(1); }
    return(0);
}

fn amdgpu_is_polaris12(u64 did) -> u64 {
    if (did == 0x6980) { return(1); }
    if (did == 0x6981) { return(1); }
    if (did == 0x6985) { return(1); }
    if (did == 0x6986) { return(1); }
    if (did == 0x6987) { return(1); }
    if (did == 0x6995) { return(1); }
    if (did == 0x6997) { return(1); }
    if (did == 0x699F) { return(1); }
    return(0);
}

fn amdgpu_is_rx570(u64 did) -> u64 {
    if (did == 0x67DF) { return(1); }
    return(0);
}

// Vega iGPU APUs (GFX9): Renoir/Lucienne/Picasso Raven Ridge family.
// 0x15D8 Renoir (Vega 7), 0x1638 Lucienne (Vega 7), 0x1636 Renoir,
// 0x15DD Picasso/Raven2 (Vega 8/11). UMA: BAR0 is the shared-memory FB
// aperture, BAR5 carries the register MMIO window.
fn amdgpu_is_vega_apu(u64 did) -> u64 {
    if (did == 0x15D8) { return(1); }
    if (did == 0x1638) { return(1); }
    if (did == 0x1636) { return(1); }
    if (did == 0x15DD) { return(1); }
    return(0);
}

fn amdgpu_is_supported(u64 vendor, u64 did) -> u64 {
    if (vendor != 0x1002) { return(0); }
    if (amdgpu_is_polaris10(did) == 1) { return(1); }
    if (amdgpu_is_vega_apu(did) == 1) { return(1); }
    return(0);
}

// BARs follow Linux VI/Polaris PCI layout: BAR0 FB aperture, BAR2/5 MMIO doorbell/MMIO.
// UTMS7 keeps conservative selection: BAR5 MMIO, BAR0 FB.
fn amdgpu_mmio_bar(u64 did) -> u64 {
    if (amdgpu_is_polaris10(did) == 1) { return(5); }
    if (amdgpu_is_polaris11(did) == 1) { return(5); }
    if (amdgpu_is_polaris12(did) == 1) { return(5); }
    if (amdgpu_is_vega_apu(did) == 1) { return(5); }
    return(2);
}

fn amdgpu_fb_bar(u64 did) -> u64 {
    if (amdgpu_is_polaris10(did) == 1) { return(0); }
    if (amdgpu_is_polaris11(did) == 1) { return(0); }
    if (amdgpu_is_polaris12(did) == 1) { return(0); }
    return(0);
}

fn amdgpu_mmio_map_size() -> u64 {
    return(0x40000);
}

// Feature bits for staged bringup; C checks config.h before enabling writes.
// bit0 probe, bit1 diag, bit2 firmware, bit3 gmc, bit4 gem_vram, bit5 sdma, bit6 compute
fn amdgpu_feature_probe() -> u64 { return(1); }
fn amdgpu_feature_diag() -> u64 { return(2); }
fn amdgpu_feature_firmware() -> u64 { return(4); }
fn amdgpu_feature_gmc() -> u64 { return(8); }
fn amdgpu_feature_gem_vram() -> u64 { return(16); }
fn amdgpu_feature_sdma() -> u64 { return(32); }
fn amdgpu_feature_compute() -> u64 { return(64); }

fn amdgpu_asic_name_polaris10() -> u64 { return(10); }
fn amdgpu_asic_name_polaris11() -> u64 { return(11); }
fn amdgpu_asic_name_polaris12() -> u64 { return(12); }

fn amdgpu_asic_kind(u64 did) -> u64 {
    if (amdgpu_is_polaris10(did) == 1) { return(10); }
    if (amdgpu_is_polaris11(did) == 1) { return(11); }
    if (amdgpu_is_polaris12(did) == 1) { return(12); }
    if (amdgpu_is_vega_apu(did) == 1) { return(20); }
    return(0);
}

// VRAM size decode from CONFIG_MEMSIZE (Linux gmc_v8_0.c): value is MB;
// if upper 16 bits are garbage and low 16 are nonzero, keep low 16 only.
fn amdgpu_vram_size_mb(u64 config_memsize_reg) -> u64 {
    u64 tmp = config_memsize_reg;
    if ((tmp & 0xFFFF0000) != 0) {
        if ((tmp & 0xFFFF) != 0) { tmp = tmp & 0xFFFF; }
    }
    return(tmp);
}

// VRAM data width from MC_ARB_RAMCFG + MC_SHARED_CHMAP (Linux
// gmc_v8_0_mc_init fallback when ATOMBIOS width is unavailable).
fn amdgpu_vram_width(u64 mc_arb_ramcfg, u64 mc_shared_chmap) -> u64 {
    u64 chansize = 32;
    if ((mc_arb_ramcfg & 0x10000) != 0) { chansize = 64; }
    u64 noofchan = (mc_shared_chmap >> 12) & 15;
    u64 numchan = 1;
    if (noofchan == 1) { numchan = 2; }
    else if (noofchan == 2) { numchan = 4; }
    else if (noofchan == 3) { numchan = 8; }
    else if (noofchan == 4) { numchan = 3; }
    else if (noofchan == 5) { numchan = 6; }
    else if (noofchan == 6) { numchan = 10; }
    else if (noofchan == 7) { numchan = 12; }
    else if (noofchan == 8) { numchan = 16; }
    return(numchan * chansize);
}

// VRAM base in GPU VA space: MC_VM_FB_LOCATION low 16 bits << 24
// (gmc_v8_0_vram_gtt_location). FB offset: MC_VM_FB_OFFSET << 24.
fn amdgpu_fb_base(u64 fb_location_reg) -> u64 {
    return(((fb_location_reg & 0xFFFF) << 24));
}
fn amdgpu_fb_offset(u64 fb_offset_reg) -> u64 {
    return(((fb_offset_reg & 0xFFFFFF) << 24));
}

// GMC system-aperture planner (Linux gmc_v8_0_mc_program +
// amdgpu_gmc_vram_location): vram_end = vram_start + size - 1
// (non-XGMI single node, fb window == vram window), aperture
// registers hold frame numbers (addr >> 12). Invalid when size is 0.
struct WAmdgpuGmcAperture version 1 {
    u64 vram_end version 1;
    u32 aper_low version 1;
    u32 aper_high version 1;
}

fn amdgpu_gmc_aperture(u64 vram_start, u64 vram_size,
                       WAmdgpuGmcAperture* out*o) -> u64 {
    if (vram_size == 0) { return(1); }
    u64 vend = vram_start + vram_size - 1;
    out->vram_end = vend;
    out->aper_low = (u32)(vram_start >> 12);
    out->aper_high = (u32)(vend >> 12);
    return(0);
}

// DCE11 primary-plane scanout planner (BIOS-config preserved swap).
// GPU VA semantics from Linux 7.2.1 gmc_v8_0.c:
//   dGPU (RX570): vram_base_offset = 0  -> gpu_va = fb_phys - BAR0_phys
//   APU  (Vega):  vram_base_offset = MC_VM_FB_OFFSET << 22 and
//                 aper_base = MC_VM_FB_OFFSET << 22 -> gpu_va = fb_phys
struct WAmdgpuScanout version 1 {
    u32 addr_lo version 1;
    u32 addr_hi version 1;
    u32 pitch_dwords version 1;
    u32 x_end version 1;
    u32 y_end version 1;
}

fn amdgpu_dce11_scanout_plan(u64 is_apu, u64 fb_bar_phys, u64 fb_phys,
                             u64 pitch_bytes, u64 width, u64 height,
                             WAmdgpuScanout* out*o) -> u64 {
    u64 gpu_va = 0;
    if (is_apu != 0) { gpu_va = fb_phys; }
    else { gpu_va = fb_phys - fb_bar_phys; }
    out->addr_lo = (u32)gpu_va;
    out->addr_hi = (u32)(gpu_va >> 32) & 15;
    out->pitch_dwords = (u32)(pitch_bytes / 4);
    out->x_end = (u32)width - 1;
    out->y_end = (u32)height - 1;
    return(1);
}

// Required Polaris10 firmware names encoded as small IDs for C-side mapping.
// C keeps the actual strings to avoid Wand string ABI concerns.
fn amdgpu_fw_mc() -> u64 { return(1); }
fn amdgpu_fw_smc() -> u64 { return(2); }
fn amdgpu_fw_pfp() -> u64 { return(3); }
fn amdgpu_fw_me() -> u64 { return(4); }
fn amdgpu_fw_ce() -> u64 { return(5); }
fn amdgpu_fw_mec() -> u64 { return(6); }
fn amdgpu_fw_mec2() -> u64 { return(7); }
fn amdgpu_fw_rlc() -> u64 { return(8); }
fn amdgpu_fw_sdma() -> u64 { return(9); }
fn amdgpu_fw_sdma1() -> u64 { return(10); }
