#ifndef AMDGPU_REGS_H
#define AMDGPU_REGS_H

#include "../../../include/types.h"

/*
 * Curated Polaris10/VI register map for UTMS7 safe probe and staged bringup.
 * Provenance: Linux 7.2.1 drivers/gpu/drm/amd/include/asic_reg/
 *   gmc/gmc_8_1_d.h, gmc/gmc_8_1_sh_mask.h
 *   oss/oss_3_0_d.h
 *   smu/smu_7_1_3_d.h
 * Only read-safe identity/status registers are used by default.
 */

/* GMC / memory controller identity (read-only probe).
 * Provenance: Linux 7.2.1 amdgpu/include/asic_reg/gmc/gmc_8_1_d.h
 *   mmMC_SEQ_MISC0      = 0x0a80
 *   mmMC_VM_FB_LOCATION = 0x0809
 *   mmMC_VM_FB_OFFSET   = 0x081a
 *   mmCONFIG_MEMSIZE    = 0x150a
 * BIF_FB_EN (bif 4.1 d.h 0x1524, byte 0x5490) is outside the default 256KB
 * MMIO window and is NOT read by the safe probe.
 */
#define AMDGPU_MMMC_SEQ_MISC0           0x0a80
#define MC_SEQ_MISC0__MT__SHIFT         2
#define MC_SEQ_MISC0__MT__MASK          0x0000000Cu

#define AMDGPU_MMMC_VM_FB_LOCATION      0x0809
#define AMDGPU_MMMC_VM_FB_OFFSET        0x081a

/* Linux gmc_v8_0 uses mmCONFIG_MEMSIZE from gmc_8_1_d.h as 0x150a in reg space. */
#define AMDGPU_MMCONFIG_MEMSIZE         0x150a

/* mmMC_ARB_RAMCFG (0x2760) gives NOOFBANK/NOOFRANKS/CHANSIZE etc for vram type calc in Linux. */
#define AMDGPU_MMC_ARB_RAMCFG           0x2760
#define MC_ARB_RAMCFG__NOOFBANK__SHIFT  0
#define MC_ARB_RAMCFG__NOOFBANK_MASK    0x00000003L
#define MC_ARB_RAMCFG__NOOFRANKS__SHIFT 2
#define MC_ARB_RAMCFG__NOOFRANKS_MASK   0x00000004L
#define MC_ARB_RAMCFG__CHANSIZE__SHIFT  16
#define MC_ARB_RAMCFG__CHANSIZE_MASK    0x00010000L
#define MC_ARB_RAMCFG__BURSTLENGTH__SHIFT 20
#define MC_ARB_RAMCFG__BURSTLENGTH_MASK 0x00100000L
#define MC_ARB_RAMCFG__CHANSIZE_OVERRIDE__SHIFT 10
#define MC_ARB_RAMCFG__CHANSIZE_OVERRIDE_MASK  0x00000400L

/* BIOS signature (VBIOS ROM) is read via PCI ROM BAR, not MMIO; we only record address. */

/* GRBM / chip identity */
#define AMDGPU_MMGRBM_STATUS            0x2004
#define AMDGPU_MMGRBM_STATUS2           0x2005

/* DCE11 primary plane (CRTC0/DCP0), Linux dce_11_0_d.h (register indices;
 * byte offset = index * 4). Used by amdgpu_modeset BIOS scanout swap. */
#define AMDGPU_MMGRPH_CONTROL                 0x1a01
#define AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS 0x1a04
#define AMDGPU_MMGRPH_PITCH                   0x1a06
#define AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS_HIGH 0x1a07
#define AMDGPU_MMGRPH_X_START                 0x1a0b
#define AMDGPU_MMGRPH_Y_START                 0x1a0c
#define AMDGPU_MMGRPH_X_END                   0x1a0d
#define AMDGPU_MMGRPH_Y_END                   0x1a0e
#define AMDGPU_MMDCP0_GRPH_UPDATE             0x1a11
#define GRPH_UPDATE_LOCK                      (1u << 0)

/* Firmware UCODE header versions used by Linux amdgpu_ucode.h */
#define AMDGPU_UCODE_HEADER_MAGIC       0x41544D55u /* not a real magic; common header has size/version fields */

/* SDMA/GFX/compute ring skeleton constants (no MMIO writes until enabled) */
#define AMDGPU_RING_TYPE_GFX            0
#define AMDGPU_RING_TYPE_COMPUTE        1
#define AMDGPU_RING_TYPE_SDMA           2
#define AMDGPU_MAX_RINGS                8

/* AI compute ABI stub opcodes - UTMS-specific, not Linux ABI */
#define UTMS_AMDGPU_AI_OP_NOP           0
#define UTMS_AMDGPU_AI_OP_MATMUL_F16    1
#define UTMS_AMDGPU_AI_OP_MATMUL_I8     2
#define UTMS_AMDGPU_AI_OP_GEMM_Q4       3

#endif
