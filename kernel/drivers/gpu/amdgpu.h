#ifndef AMDGPU_H
#define AMDGPU_H

#include "../../../include/config.h"
#include "../../../include/types.h"
#include "../pci/pci.h"

/*
 * UTMS7 AMDGPU staged bringup (Polaris10/RX570 first).
 * Safe by default: probe/identity/diag only. All MMIO writes/firmware/GMC/
 * ring programming must be behind explicit CONFIG_AMDGPU_* guards.
 */

#define AMDGPU_MAX_RINGS 8
#define AMDGPU_UCODE_MAX 16
#define AMDGPU_FW_NAME_MAX 64

typedef enum {
    AMDGPU_RING_NONE = 0,
    AMDGPU_RING_GFX = 1,
    AMDGPU_RING_COMPUTE = 2,
    AMDGPU_RING_SDMA = 3,
} amdgpu_ring_type_t;

typedef struct amdgpu_ring {
    amdgpu_ring_type_t type;
    u32 idx;
    u32 ready;
    u32 doorbell;
    u32 hwprio;
    u64 gpu_addr;
    u64 size_bytes;
    void *cpu_ptr;
    u64 wptr;
    u64 rptr;
    u64 fence;
} amdgpu_ring_t;

typedef struct amdgpu_ucode {
    char name[AMDGPU_FW_NAME_MAX];
    u32 required;
    u32 loaded;
    u32 valid;
    u32 fw_type;
    u64 size;
    u64 header_size;
    u32 ucode_version;
    u32 ucode_size;
    const u8 *data;
} amdgpu_ucode_t;

typedef struct amdgpu_gmc {
    u32 initialized;
    u32 vram_type;
    u32 vram_width_bits;
    u64 vram_size;
    u64 vram_visible;
    u64 gtt_size;
    u64 fb_start;
    u64 fb_end;
    u64 gart_start;
    u64 gart_end;
    u64 gart_table_phys;
    void *gart_table_virt;
} amdgpu_gmc_t;

typedef struct amdgpu_device {
    pci_dev_t *pci;
    u32 did;
    u32 rid;
    u32 asic_kind;
    u32 attached;
    u32 features;

    u64 mmio_phys;
    u64 mmio_size;
    volatile u8 *mmio;
    u64 fb_phys;
    u64 fb_size;

    u32 reg0;
    u32 reg4;
    u32 grbm_status;
    u32 grbm_status2;
    u32 mc_arb_ramcfg;
    u32 config_memsize_mb;
    u64 vram_size;
    u32 vram_width;
    u32 mc_seq_misc0;
    u32 mc_vm_fb_location;
    u32 mc_vm_fb_offset;
    u32 grph_control;
    u32 grph_addr_lo;
    u32 grph_addr_hi;
    u32 grph_pitch;
    u32 crtc_h_total;
    u32 crtc_v_total;
    u32 crtc_control;
    u64 vram_start;
    u64 fb_offset;
    u64 vram_end;
    u32 aper_low;
    u32 aper_high;

    /* Safe diagnostic capture: PCI topology/BAR identity, no GPU MMIO writes. */
    u32 pci_cmd;
    u32 pci_ssid;
    u32 bars[6];
    u64 bar_phys[6];
    u64 bar_size[6];
    u32 bar_is_64[6];
    u32 bar_is_prefetch[6];
    u32 bar_is_io[6];

    amdgpu_gmc_t gmc;
    amdgpu_ucode_t ucode[AMDGPU_UCODE_MAX];
    u32 ucode_count;
    amdgpu_ring_t rings[AMDGPU_MAX_RINGS];
    u32 ring_count;
} amdgpu_device_t;

int amdgpu_init(pci_dev_t *pci);
int amdgpu_present(void);
const amdgpu_device_t *amdgpu_get_device(void);
void amdgpu_dump_info(void);
int amdgpu_get_diag(char *out, int max);

/* GEM backing hooks - implemented in amdgpu_gem.c, safe stubs when disabled */
u64 amdgpu_gem_alloc(u64 size, u64 *paddr, u64 *vaddr, u64 *token, u32 domain);
void amdgpu_gem_free(u64 token, u32 domain);

/* Firmware skeleton - VFS integration point behind CONFIG_AMDGPU_FIRMWARE.
 * No hardware upload/programming. Loader validates and records manifest state.
 */
int amdgpu_fw_load_all(amdgpu_device_t *adev);
int amdgpu_fw_load_one(amdgpu_device_t *adev, u32 index);
int amdgpu_fw_validate_header(const u8 *data, u64 size, amdgpu_ucode_t *out);
void amdgpu_fw_release(amdgpu_device_t *adev);

/* Compute/ring skeleton - ABI seam for AI/quantized workloads.
 * Submission validates descriptors and enqueues only when a real ring backend
 * is ready; default build has no hardware submission.
 */
typedef struct amdgpu_compute_submit {
    u32 op;        /* UTMS_AMDGPU_AI_OP_* */
    u32 dtype;     /* 0=f16,1=i8,2=q4 */
    u32 m, n, k;
    u64 a_addr;
    u64 b_addr;
    u64 c_addr;
    u64 stride_a;
    u64 stride_b;
    u64 stride_c;
    u32 flags;
    u32 ring_hint; /* 0=auto,1=gfx,2=compute,3=sdma */
} amdgpu_compute_submit_t;

int amdgpu_compute_init(amdgpu_device_t *adev);
int amdgpu_compute_submit_f16_matmul(const void *desc, u64 size);
int amdgpu_compute_submit(const amdgpu_compute_submit_t *desc);

#endif
