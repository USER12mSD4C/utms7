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
