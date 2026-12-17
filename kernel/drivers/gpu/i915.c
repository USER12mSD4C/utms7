#include "../../../include/config.h"
#ifdef CONFIG_I915
#include "i915.h"
#include "../../core/memory.h"
#include "../../arch/x86_64/paging.h"
#include "../../../include/print.h"
#include "../../../include/io.h"
#include "../../../include/string.h"
#include "drm.h"
#include "i915_dpll.h"
#include "i915_plane.h"
#include "../pci/pci.h"

#define INTEL_VENDOR 0x8086
#define I915_MMIO_SIZE          0x400000u /* Gen6 GTTMMADR: 2MB MMIO + 2MB GGTT aperture window */
#define I915_MMIO_MAP_SIZE      0x200000u /* Stage 0/1: map MMIO only, read-only */
#define I915_GGTT_APERTURE_SIZE 0x200000u

/* PCI config: GMCH control, mirrored on the GPU device (Linux: include/drm/intel/i915_drm.h) */
#define SNB_GMCH_CTRL       0x50
#define   SNB_GMCH_GGMS_SHIFT 8   /* GTT graphics memory size */
#define   SNB_GMCH_GGMS_MASK  0x3
/* MMIO: Gen6 stolen memory window (Linux i915_reg.h) */
#define GEN6_DSMBASE        0x1080C0u /* stolen base (data stolen memory) */
#define GEN6_GSMBASE        0x108100u /* stolen top  (graphics stolen memory) */
#define   GEN6_BDSM_MASK    0xFFF00000u

#define PCH_PP_STATUS    0xC7200
#define PCH_PP_CONTROL   0xC7204
/* Panel power sequencing bits (Linux display/intel_pps_regs.h) */
#define   PANEL_UNLOCK_MASK   0xFFFF0000u
#define   PANEL_UNLOCK_REGS   0xABCD0000u
#define   EDP_BLC_ENABLE      (1u << 2)
#define   PANEL_POWER_RESET   (1u << 1)
#define   PANEL_POWER_ON      (1u << 0)
#define   PP_ON               (1u << 31)
#define   PP_READY            (1u << 30)
#define   PP_SEQUENCE_STATE_MASK 0xFu
#define   PP_SEQ_STATE_ON_IDLE   0x8u
#define DPLL_A           0x06014
#define   DPLL_VCO_ENABLE (1u << 31)
#define PIPE_ENABLE      (1u << 31)
#define PLANE_ENABLE     (1u << 31)
#define PIPEACONF        0x70008
#define PIPEASRC         0x6001C
#define DSPASURF         0x7019C
#define DSPASTRIDE       0x70188
#define DSPACNTR         0x70180
#define STOLEN_MEM_SIZE  (32 * 1024 * 1024) /* max stolen bytes handed out by our GEM */
#ifndef PAGE_PWT
#define PAGE_PWT 0x08
#endif
#ifndef PAGE_PCD
#define PAGE_PCD 0x10
#endif

typedef struct {
    u32 pipeconf;
    u32 pipesrc;
    u32 dspcntr;
    u32 dspstride;
    u32 dspsurf;
    u32 dsplinoff;
    u32 dsptileoff;
    u32 dpll_a;
    u32 dpll_b;
    u32 fpa0;
    u32 fpa1;
    u32 fpb0;
    u32 fpb1;
    u32 fdi_tx_ctl_a;
    u32 fdi_rx_ctl_a;
    u32 pch_lvds;
    u32 pp_status;
    u32 pp_control;
    u32 pch_trans_conf_a;
    u32 pch_dpll_a;
    u32 pch_dpll_b;
    u32 pch_dpll_sel;
    u32 pfit_control;
    u32 blc_pwm_cpu_ctl;
    u32 blc_pwm_pch_ctl1;
    u32 blc_pwm_pch_ctl2;
    u32 htotal_a, hblank_a, hsync_a, vtotal_a, vblank_a, vsync_a;
    u32 pch_trans_htotal_a, pch_trans_hblank_a, pch_trans_hsync_a;
    u32 pch_trans_vtotal_a, pch_trans_vblank_a, pch_trans_vsync_a;
} i915_display_snapshot_t;

typedef struct {
    pci_dev_t* pci;
    u16 vendor_id;
    u16 device_id;
    u8 revision;
    u8 bus;
    u8 slot;
    u8 func;
    u16 subsystem_vendor;
    u16 subsystem_device;
    u32 bar0_raw;
    u32 bar2_raw;
    u32 mmio_phys;
    u64 bar0_size;
    u64 bar2_size;
    void* mmio_virt;
    u32 gtt_phys;
    void* gtt_virt;
    u64 stolen_base;
    u64 stolen_size;
    u64 stolen_cursor;
    u64 gtt_size;
    int detected;
    int mmio_mapped;
    int mmio_readonly;
    int programming_enabled;
    int initialized;
    int snapshot_valid;
    int edid_valid;
    int modeset_rc;
    const char* modeset_fail; /* first failure step in gen6 full modeset */
    i915_edid_mode_t edid_mode;
    u32 pci_command;
    i915_display_snapshot_t snap;
} i915_softc_t;

typedef struct {
    u64 handle;
    u64 phys_addr;
    void* virt_addr;
    u32 size;
    int used;
} i915_gem_obj_t;

#define MAX_GEM_OBJECTS 64
static i915_gem_obj_t gem_objects[MAX_GEM_OBJECTS];
static i915_softc_t sc;

/* sc/gem_objects live in BSS VA >= 0x400000, which a static ET_EXEC
 * binary overlays in its AS; kernel entry points below must read them
 * under kernel CR3, never the caller's user CR3. */
extern u64 kcr3_enter(void);
extern void kcr3_exit(u64 old);
static u64 next_handle = 1;

static inline u32 i915_read32(u32 reg) {
    if (!sc.mmio_mapped || !sc.mmio_virt) return 0;
    return *(volatile u32*)((u64)sc.mmio_virt + reg);
}

static inline void i915_write32(u32 reg, u32 val) {
    if (!sc.programming_enabled || !sc.mmio_mapped || !sc.mmio_virt) return;
    *(volatile u32*)((u64)sc.mmio_virt + reg) = val;
}

static inline void i915_write32_force(u32 reg, u32 val) {
    if (!sc.mmio_mapped || !sc.mmio_virt) return;
    *(volatile u32*)((u64)sc.mmio_virt + reg) = val;
}

int i915_mmio_readonly_enabled(void) {
#ifdef CONFIG_I915_MMIO_READONLY
    return 1;
#else
    return 0;
#endif
}

static void i915_read_gmch_info(void) {
    /* Linux gen6_get_total_gtt_size(): GMCH control is mirrored on the GPU
     * device at PCI config 0x50 (SNB_GMCH_CTRL). */
    u16 gmch = (u16)pci_read_config(sc.pci->bus, sc.pci->slot, sc.pci->func, SNB_GMCH_CTRL);
    u32 ggms = (gmch >> SNB_GMCH_GGMS_SHIFT) & SNB_GMCH_GGMS_MASK;
    sc.gtt_size = (u64)ggms << 20;
    if (sc.gtt_size == 0 || sc.gtt_size > I915_GGTT_APERTURE_SIZE)
        sc.gtt_size = I915_GGTT_APERTURE_SIZE;
}

static void i915_read_stolen_info(void) {
    /* Linux i915_reg.h / gem/i915_gem_stolen.c: DSM base is GEN6_DSMBASE and
     * the top of the stolen region is GEN6_GSMBASE (32-bit on Gen6). */
    if (!sc.mmio_mapped) return;
    u32 dsm = i915_read32(GEN6_DSMBASE) & GEN6_BDSM_MASK;
    u32 gsm = i915_read32(GEN6_GSMBASE) & GEN6_BDSM_MASK;
    if (dsm && gsm > dsm) {
        sc.stolen_base = (u64)dsm;
        sc.stolen_size = (u64)(gsm - dsm);
        if (sc.stolen_size > STOLEN_MEM_SIZE) sc.stolen_size = STOLEN_MEM_SIZE;
    } else {
        sc.stolen_base = 0;
        sc.stolen_size = 0;
    }
    sc.stolen_cursor = 0;
}

static void i915_setup_gtt(void) {
    /* Gen6/SNB: GTTMMADR is BAR0 (4MB). MMIO is the first 2MB, the GGTT is
     * the second 2MB window (Linux gen6_gttadr_offset()). */
    if (sc.gtt_size == 0) sc.gtt_size = I915_GGTT_APERTURE_SIZE;
    if (sc.gtt_size > I915_GGTT_APERTURE_SIZE) sc.gtt_size = I915_GGTT_APERTURE_SIZE;
    sc.gtt_phys = sc.mmio_phys + 0x200000;
    for (u64 off = 0; off < sc.gtt_size; off += 0x1000) {
        paging_map(sc.gtt_phys + off, sc.gtt_phys + off,
                   PAGE_PRESENT | PAGE_WRITABLE | PAGE_PWT | PAGE_PCD);
    }
    sc.gtt_virt = (void*)(u64)sc.gtt_phys;
}

static u32 i915_gtt_bind(u64 phys, u64 size, u32 gtt_offset) {
    if (!sc.gtt_virt) return 0xFFFFFFFFu;
    u64 pages = (size + 0xFFF) >> 12;
    u32 start = gtt_offset >> 12;
    u64 entries = sc.gtt_size >> 2; /* 32-bit Gen6 PTEs */
    if (entries && (u64)start + pages > entries) return 0xFFFFFFFFu;
    volatile u32* gtt = (volatile u32*)sc.gtt_virt;
    for (u64 i = 0; i < pages; i++) {
        u64 paddr = (phys + (i << 12)) & ~0xFFFULL;
        /* Gen6 PTE: GEN6_PTE_ADDR_ENCODE | valid | GEN6_PTE_CACHE_LLC */
        u32 pte = ((u32)paddr & 0xFFFFF000u) | 0x1u | (2u << 1);
        pte |= (u32)(((paddr >> 28) & 0xff0u));
        gtt[start + (u32)i] = pte;
    }
    /* Readback barrier */
    (void)gtt[start];
    __asm__ volatile("mfence" ::: "memory");
    return gtt_offset;
}

static u64 i915_gem_create_impl(u32 size) {
    size = (size + 4095) & ~4095;
    int slot = -1;
    for (int i = 0; i < MAX_GEM_OBJECTS; i++) {
        if (!gem_objects[i].used) { slot = i; break; }
    }
    if (slot < 0) return 0;
    u64 phys = 0;
    void* virt = NULL;
    if (sc.stolen_cursor + size <= sc.stolen_size) {
        phys = sc.stolen_base + sc.stolen_cursor;
        sc.stolen_cursor += size;
        virt = (void*)phys;
        for (u64 off = 0; off < size; off += 0x200000) {
            if (paging_map(phys + off, phys + off,
                           PAGE_PRESENT | PAGE_WRITABLE | PAGE_HUGE) != 0) {
                for (u64 k = 0; k < 0x200000 && (off + k) < size; k += 4096) {
                    paging_map(phys + off + k, phys + off + k,
                               PAGE_PRESENT | PAGE_WRITABLE);
                }
            }
        }
    } else {
        virt = kmalloc(size);
        if (!virt) return 0;
        phys = (u64)virt;
    }
    gem_objects[slot].handle = next_handle++;
    gem_objects[slot].phys_addr = phys;
    gem_objects[slot].virt_addr = virt;
    gem_objects[slot].size = size;
    gem_objects[slot].used = 1;
    memset(virt, 0, size);
    return gem_objects[slot].handle;
}

u64 i915_gem_create(u32 size) {
    u64 old = kcr3_enter();
    u64 r = i915_gem_create_impl(size);
    kcr3_exit(old);
    return r;
}

static void i915_gem_destroy_impl(u64 handle) {
    for (int i = 0; i < MAX_GEM_OBJECTS; i++) {
        if (gem_objects[i].used && gem_objects[i].handle == handle) {
            if (gem_objects[i].phys_addr < sc.stolen_base ||
                gem_objects[i].phys_addr >= sc.stolen_base + sc.stolen_size) {
                kfree(gem_objects[i].virt_addr);
            }
            gem_objects[i].used = 0;
            return;
        }
    }
}

void i915_gem_destroy(u64 handle) {
    u64 old = kcr3_enter();
    i915_gem_destroy_impl(handle);
    kcr3_exit(old);
}

void* i915_gem_map(u64 handle) {
    u64 old = kcr3_enter();
    void* r = NULL;
    for (int i = 0; i < MAX_GEM_OBJECTS; i++) {
        if (gem_objects[i].used && gem_objects[i].handle == handle) {
            r = gem_objects[i].virt_addr;
            break;
        }
    }
    kcr3_exit(old);
    return r;
}

int i915_present(void) {
    /* "present" means programming-capable/initialized. Stage 0/1 never programs.
     * Require the detected-device record too: initialized alone must never
     * route GEM allocation to the stolen/GTT path on a non-i915 machine.
     * Read sc under kernel CR3 (BSS-overlay hazard, see kcr3_enter decl). */
    u64 old = kcr3_enter();
    int r = (sc.initialized && sc.detected && sc.pci) ? 1 : 0;
    kcr3_exit(old);
    return r;
}


static u64 i915_bar_size_readonly(u32 bar_raw) {
    /* Read-only plausibility only: do not probe BAR size via PCI config writes.
     * Gen6 GTTMMADR (BAR0) is typically 4MB; BAR2 GTT aperture varies. */
    (void)bar_raw;
    return 0;
}

static void i915_record_pci_state(pci_dev_t* dev) {
    sc.pci = dev;
    sc.detected = 1;
    sc.vendor_id = dev->vendor_id;
    sc.device_id = dev->device_id;
    sc.revision = (u8)(pci_read_config(dev->bus, dev->slot, dev->func, 0x08) & 0xFFu);
    sc.bus = dev->bus;
    sc.slot = dev->slot;
    sc.func = dev->func;
    sc.bar0_raw = dev->bar[0];
    sc.bar2_raw = dev->bar[2];
    sc.mmio_phys = dev->bar[0] & 0xFFFFFFF0u;
    sc.bar0_size = I915_MMIO_SIZE; /* Gen6 assumption; not probed destructively */
    sc.bar2_size = i915_bar_size_readonly(dev->bar[2]);
    sc.subsystem_vendor = (u16)(pci_read_config(dev->bus, dev->slot, dev->func, 0x2C) & 0xFFFFu);
    sc.subsystem_device = (u16)((pci_read_config(dev->bus, dev->slot, dev->func, 0x2C) >> 16) & 0xFFFFu);
    sc.pci_command = pci_read_config(dev->bus, dev->slot, dev->func, 0x04) & 0xFFFFu;
}

static int i915_mmio_map(void) {
    if (!sc.detected || sc.mmio_mapped || !sc.mmio_phys) return sc.mmio_mapped ? 0 : -1;
    if ((sc.bar0_raw & 0x1u) != 0) {
        print("  i915: BAR0 is I/O space, refusing MMIO map\n");
        return -1;
    }
    /* Gen6 assumption: 4MB GTTMMADR, map first 2MB MMIO window. Writable only
     * when the read-only guard is disabled. */
    if (sc.bar0_size < I915_MMIO_MAP_SIZE) {
        print("  i915: BAR0 size implausible for Gen6 MMIO map\n");
        return -1;
    }
    int writable = !i915_mmio_readonly_enabled();
    for (u64 off = 0; off < I915_MMIO_MAP_SIZE; off += 0x1000) {
        u64 flags = PAGE_PRESENT | PAGE_PWT | PAGE_PCD;
        if (writable) flags |= PAGE_WRITABLE;
        if (paging_map(sc.mmio_phys + off, sc.mmio_phys + off, flags) != 0) {
            print("  i915: MMIO paging_map failed\n");
            sc.mmio_virt = NULL;
            sc.mmio_mapped = 0;
            return -1;
        }
    }
    sc.mmio_virt = (void*)(u64)sc.mmio_phys;
    sc.mmio_mapped = 1;
    sc.mmio_readonly = writable ? 0 : 1;
    sc.programming_enabled = 0;
    sc.initialized = 0;
    return 0;
}

static void i915_snapshot_display_state(void) {
    if (!sc.mmio_mapped) return;
    /* Read-only snapshot of active Gen6 display state. Avoid write-to-clear regs
     * (IIR/ISR/PIPESTAT etc.) and avoid registers with side effects. */
    sc.snap.pipeconf = i915_read32(PIPEACONF);
    sc.snap.pipesrc = i915_read32(PIPEASRC);
    sc.snap.dspcntr = i915_read32(DSPACNTR);
    sc.snap.dspstride = i915_read32(DSPASTRIDE);
    sc.snap.dspsurf = i915_read32(DSPASURF);
    sc.snap.dsplinoff = i915_read32(0x70184);   /* DSPALINOFF */
    sc.snap.dsptileoff = i915_read32(0x701A4);  /* DSPATILEOFF */
    sc.snap.dpll_a = i915_read32(0x06014);      /* DPLL_A */
    sc.snap.dpll_b = i915_read32(0x06018);      /* DPLL_B */
    sc.snap.fpa0 = i915_read32(0x06040);
    sc.snap.fpa1 = i915_read32(0x06044);
    sc.snap.fpb0 = i915_read32(0x06048);
    sc.snap.fpb1 = i915_read32(0x0604C);
    sc.snap.fdi_tx_ctl_a = i915_read32(0x60100); /* FDI_TX_CTL_A */
    sc.snap.fdi_rx_ctl_a = i915_read32(0xF000C); /* FDI_RX_CTL_A */
    sc.snap.pch_lvds = i915_read32(0xE1180);     /* PCH_LVDS */
    sc.snap.pp_status = i915_read32(PCH_PP_STATUS);
    sc.snap.pp_control = i915_read32(PCH_PP_CONTROL);
    sc.snap.pch_trans_conf_a = i915_read32(0xF0008); /* TRANSACONF */
    sc.snap.pch_dpll_a = i915_read32(0xC6014);
    sc.snap.pch_dpll_b = i915_read32(0xC6018);
    sc.snap.pch_dpll_sel = i915_read32(0xC7000);
    sc.snap.pfit_control = i915_read32(0x61230); /* PFIT_CONTROL (Gen6) */
    sc.snap.blc_pwm_cpu_ctl = i915_read32(0x48254);
    sc.snap.blc_pwm_pch_ctl1 = i915_read32(0xC8250);
    sc.snap.blc_pwm_pch_ctl2 = i915_read32(0xC8254);
    sc.snap.htotal_a = i915_read32(0x60000);
    sc.snap.hblank_a = i915_read32(0x60004);
    sc.snap.hsync_a  = i915_read32(0x60008);
    sc.snap.vtotal_a = i915_read32(0x6000C);
    sc.snap.vblank_a = i915_read32(0x60010);
    sc.snap.vsync_a  = i915_read32(0x60014);
    sc.snap.pch_trans_htotal_a = i915_read32(0xE0000);
    sc.snap.pch_trans_hblank_a = i915_read32(0xE0004);
    sc.snap.pch_trans_hsync_a  = i915_read32(0xE0008);
    sc.snap.pch_trans_vtotal_a = i915_read32(0xE000C);
    sc.snap.pch_trans_vblank_a = i915_read32(0xE0010);
    sc.snap.pch_trans_vsync_a  = i915_read32(0xE0014);
    sc.snapshot_valid = 1;
}

/* ---- Gen6 display init sequence ----
 * Order follows the Linux i915 display enable path:
 *   i9xx_enable_dpll()          -> DPLL VCO
 *   intel_enable_pipe()         -> PIPEACONF
 *   intel_enable_primary_plane()-> DSPACNTR
 *   intel_pps_on()              -> panel power + backlight (intel_pps_regs.h)
 * Only runs when the read-only MMIO guard is disabled; otherwise it is a
 * no-op so the driver stays read-only on untested hardware.
 */
static int i915_experimental_modeset_enabled(void);
static int i915_read_edid(void);

static int i915_wait_reg(u32 reg, u32 mask, u32 val, u32 timeout_iters) {
    while (timeout_iters--) {
        if ((i915_read32(reg) & mask) == val) return 0;
        __asm__ volatile("pause");
    }
    return -1;
}

static int i915_program_display(void) {
    if (i915_mmio_readonly_enabled()) return -1;
    if (!sc.mmio_mapped || !sc.mmio_virt) return -1;
    if (!i915_experimental_modeset_enabled()) return -1;
    return 0;
}

static int i915_panel_power_on(void) {
    u32 pp = i915_read32(PCH_PP_CONTROL);
    pp = (pp & ~PANEL_UNLOCK_MASK) | PANEL_UNLOCK_REGS;
    pp &= ~PANEL_POWER_RESET;
    pp |= PANEL_POWER_ON;
    i915_write32_force(PCH_PP_CONTROL, pp);
    if (i915_wait_reg(PCH_PP_STATUS, PP_ON | PP_SEQUENCE_STATE_MASK,
                      PP_ON | PP_SEQ_STATE_ON_IDLE, 1000000) != 0) return -1;
    pp |= EDP_BLC_ENABLE;
    i915_write32_force(PCH_PP_CONTROL, pp);
    return 0;
}

static int i915_panel_power_off(void) {
    u32 pp = i915_read32(PCH_PP_CONTROL);
    pp = (pp & ~PANEL_UNLOCK_MASK) | PANEL_UNLOCK_REGS;
    pp &= ~(EDP_BLC_ENABLE | PANEL_POWER_ON);
    pp |= PANEL_POWER_RESET;
    i915_write32_force(PCH_PP_CONTROL, pp);
    return i915_wait_reg(PCH_PP_STATUS, PP_ON, 0, 1000000);
}

static int i915_display_enable_seq(void) {
    if (i915_program_display() != 0) return -1;
    int rc = 0;
    u32 dpll = i915_read32(DPLL_A);
    if (!(dpll & DPLL_VCO_ENABLE)) {
        i915_write32_force(DPLL_A, dpll | DPLL_VCO_ENABLE);
        if (i915_wait_reg(DPLL_A, DPLL_VCO_ENABLE, DPLL_VCO_ENABLE, 10000) != 0) rc = -1;
    }
    u32 pipe = i915_read32(PIPEACONF);
    if (!(pipe & PIPE_ENABLE)) i915_write32_force(PIPEACONF, pipe | PIPE_ENABLE);
    u32 plane = i915_read32(DSPACNTR);
    if (!(plane & PLANE_ENABLE)) i915_write32_force(DSPACNTR, plane | PLANE_ENABLE);
    if (i915_panel_power_on() != 0) rc = -1;
    if (rc == 0) sc.initialized = 1;
    return rc;
}

static int i915_display_disable_seq(void) {
    if (i915_program_display() != 0) return -1;
    i915_write32_force(DSPACNTR, i915_read32(DSPACNTR) & ~PLANE_ENABLE);
    i915_write32_force(PIPEACONF, i915_read32(PIPEACONF) & ~PIPE_ENABLE);
    int rc = i915_panel_power_off();
    i915_write32_force(DPLL_A, i915_read32(DPLL_A) & ~DPLL_VCO_ENABLE);
    sc.initialized = 0;
    return rc;
}

void i915_dump_raw(void);

int i915_init(pci_dev_t* dev) {
    if (!dev || dev->vendor_id != INTEL_VENDOR) return -1;
    if (dev->class_code != 0x03) return -1;

    memset(&sc, 0, sizeof(sc));
    i915_record_pci_state(dev);

    print("  i915: detected Gen6-safe probe");
    print(" dev=");
    printhex(sc.device_id);
    print(" rev=");
    printhex(sc.revision);
    print(" bar0=");
    printhex(sc.mmio_phys);
    print(" cmd=");
    printhex(sc.pci_command);
    print("\n");
    print("  i915: BAR0 size assumed 4MB (2MB MMIO+2MB GGTT), read-only plausibility only\n");

    /* Map MMIO; writability depends on CONFIG_I915_MMIO_READONLY. */
    if (i915_mmio_map() == 0) {
        i915_snapshot_display_state();
        i915_dump_raw();
#ifdef CONFIG_I915_MODESET
        if (!sc.mmio_readonly) (void)i915_read_edid();
#endif
        i915_read_gmch_info();
        i915_read_stolen_info();
        if (sc.mmio_readonly) {
            print("  i915: MMIO mapped read-only, snapshot captured, programming disabled\n");
        } else {
            print("  i915: MMIO mapped writable, programming enabled by config\n");
        }
        print("  i915: gtt="); printhex(sc.gtt_size);
        print(" stolen="); printhex(sc.stolen_base);
        print("-"); printhex(sc.stolen_base + sc.stolen_size);
        print("\n");
        if (!sc.mmio_readonly) {
            if (i915_display_enable_seq() == 0) print("  i915: display enable sequence applied\n");
            else print("  i915: display enable sequence failed or timed out\n");
        }
    } else {
        print("  i915: MMIO map unavailable, staying in safe probe mode\n");
    }
    /* Do not clear sc.initialized here: i915_display_enable_seq() set it on
     * success, and i915_present() (GEM backing, modeset gating) keys off it. */
    sc.programming_enabled = 0;
    return 0;
}

static u32 i915_pipe_hactive(void) {
    u32 src = sc.snapshot_valid ? sc.snap.pipesrc : i915_read32(PIPEASRC);
    return (src >> 16) + 1;
}

static u32 i915_pipe_vactive(void) {
    u32 src = sc.snapshot_valid ? sc.snap.pipesrc : i915_read32(PIPEASRC);
    return (src & 0xFFFF) + 1;
}

void i915_dump_raw(void) {
    if (!sc.mmio_mapped) return;
    print("  i915: raw A conf="); printhex(i915_read32(0x70008));
    print(" htot="); printhex(i915_read32(0x60000));
    print(" vtot="); printhex(i915_read32(0x6000C));
    print(" src="); printhex(i915_read32(0x6001C));
    print(" B conf="); printhex(i915_read32(0x71008));
    print(" htot="); printhex(i915_read32(0x61000));
    print(" vtot="); printhex(i915_read32(0x6100C));
    print(" src="); printhex(i915_read32(0x6101C));
    print(" pfit="); printhex(i915_read32(0x61230));
    print("\n");
}

int i915_bios_pipe_size(u32* out_width, u32* out_height) {
    if (!sc.mmio_mapped) return -1;
    u32 w = 0;
    u32 h = 0;
    /* The visible size is the pipe source (active area), not HTOTAL/VTOTAL:
     * the totals include blanking and overstate the panel by ~150x36 pixels,
     * which makes the text grid larger than the visible area.  Prefer
     * PIPEASRC/PIPEBSRC when the pipe is enabled, and keep the totals only
     * as a last resort. */
    u32 conf_a = i915_read32(PIPEACONF);
    u32 conf_b = i915_read32(0x71008); /* PIPEBCONF */
    if (conf_a & PIPE_ENABLE) {
        u32 src = i915_read32(0x6001C); /* PIPEASRC */
        w = (src >> 16) + 1;
        h = (src & 0xFFFFu) + 1;
    }
    if ((w < 320 || w > 4096 || h < 200 || h > 4096) && (conf_b & PIPE_ENABLE)) {
        u32 src = i915_read32(0x6101C); /* PIPEBSRC */
        w = (src >> 16) + 1;
        h = (src & 0xFFFFu) + 1;
    }
    if (w < 320 || w > 4096 || h < 200 || h > 4096) {
        if (conf_a & PIPE_ENABLE) {
            w = (i915_read32(0x60000) & 0xFFFFu) + 1; /* HTOTAL_A */
            h = (i915_read32(0x6000C) & 0xFFFFu) + 1; /* VTOTAL_A */
        } else if (conf_b & PIPE_ENABLE) {
            w = (i915_read32(0x61000) & 0xFFFFu) + 1; /* HTOTAL_B */
            h = (i915_read32(0x6100C) & 0xFFFFu) + 1; /* VTOTAL_B */
        }
    }
    if (w < 320 || w > 4096 || h < 200 || h > 4096) return -1;
    if (out_width) *out_width = w;
    if (out_height) *out_height = h;
    return 0;
}

int i915_bios_fb_enable(u64 fb_phys, u64 fb_size, u32 pitch, u32 bpp,
                        u32* out_width, u32* out_height, u32* out_stride) {
    (void)bpp;
    (void)fb_phys; (void)fb_size;
    /* Read-only stage: never reprogram plane/GGTT. Require MMIO snapshot/map. */
    if (!sc.mmio_mapped) return -1;
    u32 hactive = i915_pipe_hactive();
    u32 vactive = i915_pipe_vactive();
    u32 w = hactive ? hactive : 1024;
    u32 h = vactive ? vactive : 768;
    if (w < 320 || w > 4096) w = 1024;
    if (h < 200 || h > 4096) h = 768;
    u32 stride = pitch ? pitch : ((w * 4 + 63) & ~63u);
    u32 cur_stride = sc.snapshot_valid ? sc.snap.dspstride : i915_read32(DSPASTRIDE);
    if (cur_stride >= (w * 4) && cur_stride <= 16384) stride = cur_stride;
    if (out_width) *out_width = w;
    if (out_height) *out_height = h;
    if (out_stride) *out_stride = stride;
    return 0;
}

static int i915_experimental_modeset_enabled(void) {
#ifdef CONFIG_I915_HW_BRINGUP
    return 1;
#else
    return 0;
#endif
}


/* ---- Gen6 full modeset (config-gated, default off) ----
 * Reprograms the pipe from the BIOS snapshot through our own sequence:
 * plane/pipe/transcoder/FDI off, PLL FP+DPLL rewrite, FDI link training
 * (simplified Linux ilk_fdi_link_train), snapshot timings to CPU and PCH
 * transcoders, then transcoder/pipe/panel/plane on. The snapshot values
 * are rewritten verbatim in v1; the Wand PLL planner (find_best_dpll over
 * ilk dual-LVDS limits) validates the decoded dividers against the BIOS
 * dot clock. Every step prints readbacks for hardware bringup logs. */
#define G6_TRANS_CONF_A     0xF0008
#define G6_TRANS_ENABLE     (1u << 31)
#define G6_TRANS_STATE      (1u << 30)
#define G6_FDI_TX_CTL_A     0x60100
#define G6_FDI_TX_ENABLE    (1u << 31)
#define G6_FDI_TRAIN_MASK   (3u << 28)
#define G6_FDI_TRAIN_PAT1   (0u << 28)
#define G6_FDI_TRAIN_PAT2   (1u << 28)
#define G6_FDI_TRAIN_NONE   (3u << 28)
#define G6_FDI_RX_CTL_A     0xF000C
#define G6_FDI_RX_ENABLE    (1u << 31)
#define G6_FDI_RX_TRAIN_MASK_CPT (3u << 8)
#define G6_FDI_RX_PAT1_CPT  (0u << 8)
#define G6_FDI_RX_PAT2_CPT  (1u << 8)
#define G6_FDI_RX_NORMAL_CPT (3u << 8)
#define G6_FDI_RX_IIR_A     0xF0014
#define G6_FDI_RX_BIT_LOCK  (1u << 8)
#define G6_FDI_RX_SYMBOL_LOCK (1u << 9)
#define G6_FDI_RX_TUSIZE1_A 0xF0030
#define G6_PIPE_DATA_M1_A   0x60030
#define G6_PCH_LVDS_A       0xE1180
#define G6_LVDS_PORT_EN     (1u << 31)
#define G6_DPLL_LOCKED      (1u << 30)

static void i915_delay_spin(u32 iters) {
    for (volatile u32 i = 0; i < iters; i++) __asm__ volatile("pause");
}


/* GMBus EDID read (hardware index mode, Linux intel_gmbus.c pattern).
 * Tries GMBUS ports (PANEL=3 first) until the Wand parser accepts block 0. */
#define GMBUS0_REG     0xC5100
#define GMBUS1_REG     0xC5104
#define GMBUS2_REG     0xC5108
#define GMBUS3_REG     0xC510C
#define GMBUS4_REG     0xC5110
#define GMBUS_SW_RDY   (1u << 30)
#define GMBUS_CYCLE_INDEX (2u << 25)
#define GMBUS_HW_RDY   (1u << 11)
#define GMBUS_SATOER   (1u << 10)
#define GMBUS_HW_RDY_EN (1u << 0)
#define GMBUS_HW_WAIT_EN (1u << 1)
#define GMBUS_IDLE_EN  (1u << 2)

static int i915_gmbus_read_block(u32 port, u32 index, u8* buf, u32 len) {
    i915_write32_force(GMBUS4_REG, GMBUS_HW_RDY_EN | GMBUS_HW_WAIT_EN | GMBUS_IDLE_EN);
    i915_write32_force(GMBUS0_REG, (port << 10)); /* 100kHz */
    (void)i915_read32(GMBUS0_REG);
    i915_write32_force(GMBUS1_REG,
        GMBUS_CYCLE_INDEX | (index << 8) | (len << 16) |
        (0x50u << 1) | 1u /* SLAVE_READ */ | GMBUS_SW_RDY);
    u32 got = 0;
    while (got < len) {
        if (i915_wait_reg(GMBUS2_REG, GMBUS_HW_RDY, GMBUS_HW_RDY, 50000) != 0) return -1;
        if (i915_read32(GMBUS2_REG) & GMBUS_SATOER) return -1;
        u32 val = i915_read32(GMBUS3_REG);
        u32 chunk = len - got; if (chunk > 4) chunk = 4;
        for (u32 i = 0; i < chunk; i++) buf[got + i] = (u8)(val >> (8 * i));
        got += chunk;
    }
    /* stop cycle */
    i915_write32_force(GMBUS1_REG, (4u << 25) | GMBUS_SW_RDY);
    (void)i915_read32(GMBUS2_REG);
    return 0;
}

static int i915_read_edid(void) {
    static const u32 ports[6] = { 3, 2, 1, 4, 5, 6 };
    u8 edid[128];
    memset(edid, 0, sizeof(edid));
    for (int pi = 0; pi < 6; pi++) {
        if (i915_gmbus_read_block(ports[pi], 0, edid, 128) != 0) continue;
        i915_edid_mode_t m;
        if (i915_edid_parse_preferred(edid, 128, &m) != 0) {
            sc.edid_mode = m;
            sc.edid_valid = 1;
            print("i915: EDID port="); printhex(ports[pi]);
            print(" clock="); printhex(m.clock_khz);
            print(" mode="); printhex(m.hdisplay); print("x"); printhex(m.vdisplay);
            print(" htotal="); printhex(m.htotal); print(" vtotal="); printhex(m.vtotal);
            print("\n");
            return 0;
        }
    }
    print("i915: EDID read failed on all GMBUS ports\n");
    return -1;
}

static int i915_modeset_gen6_full(u64 fb_phys, u64 fb_size, u32 pitch) {
    if (!sc.mmio_mapped || !sc.mmio_virt || !sc.snapshot_valid) return -1;
    if (i915_mmio_readonly_enabled()) return -1;
    if (!(sc.snap.pipeconf & PIPE_ENABLE)) {
        print("i915: full modeset: BIOS pipe not enabled, refusing\n");
        return -1;
    }
    /* Decode BIOS PLL dividers via Wand and cross-check computed dot. */
    i915_dpll_t dec;
    i915_fp_decode(sc.snap.fpa0, sc.snap.dpll_a, &dec);
    print("i915: full modeset: BIOS FP n="); printhex(dec.n);
    print(" m1="); printhex(dec.m1); print(" m2="); printhex(dec.m2);
    print(" p1="); printhex(dec.p1); print(" p2="); printhex(dec.p2);
    print("\n");

    if (!sc.gtt_virt) i915_setup_gtt();
    if (!sc.gtt_virt) return -1;
    u32 stride = pitch;
    if (stride == 0) stride = 4096;
    stride = (stride + 63u) & ~63u;
    if (stride > 16384u) return -1;
    u32 gtt_offset = i915_gtt_bind(fb_phys, fb_size, 0);
    if (gtt_offset == 0xFFFFFFFFu) return -1;

    sc.programming_enabled = 1;
    int rc = 0;
    /* plane off */
    i915_write32_force(DSPACNTR, i915_read32(DSPACNTR) & ~PLANE_ENABLE);
    /* pipe off */
    i915_write32_force(PIPEACONF, i915_read32(PIPEACONF) & ~PIPE_ENABLE);
    if (i915_wait_reg(PIPEACONF, (1u << 30), 0, 100000) != 0) {
        print("i915: full modeset: pipe disable timeout (continuing)\n");
    }
    /* PCH transcoder off */
    i915_write32_force(G6_TRANS_CONF_A, i915_read32(G6_TRANS_CONF_A) & ~G6_TRANS_ENABLE);
    if (i915_wait_reg(G6_TRANS_CONF_A, G6_TRANS_STATE, 0, 100000) != 0) {
        print("i915: full modeset: trans disable timeout (continuing)\n");
    }
    /* FDI off */
    i915_write32_force(G6_FDI_TX_CTL_A, i915_read32(G6_FDI_TX_CTL_A) & ~G6_FDI_TX_ENABLE);
    i915_write32_force(G6_FDI_RX_CTL_A, i915_read32(G6_FDI_RX_CTL_A) & ~G6_FDI_RX_ENABLE);
    /* DPLL off. Program computed PLL dividers when the Wand planner finds
     * a close match to the BIOS dot clock (refclk identified by best fit
     * to htotal*vtotal*60); otherwise fall back to snapshot-verbatim. */
    i915_write32_force(DPLL_A, i915_read32(DPLL_A) & ~DPLL_VCO_ENABLE);
    {
        u32 fp0_w = sc.snap.fpa0, fp1_w = sc.snap.fpa1;
        u32 dpll_w = sc.snap.dpll_a | DPLL_VCO_ENABLE;
        u32 htotal = (sc.snap.htotal_a >> 16) + 1;
        u32 vtotal = (sc.snap.vtotal_a >> 16) + 1;
        u32 dot_guess = htotal * vtotal * 60;
        u32 dot_target = sc.edid_valid ? sc.edid_mode.clock_khz : dot_guess;
        static const u32 refclks[3] = { 96000, 120000, 100000 };
        u32 best_ref = 0, best_dot = 0, best_err = 0xFFFFFFFFu;
        for (int ri = 0; ri < 3; ri++) {
            i915_dpll_t cand;
            u32 d = i915_dot_for_refclk(sc.snap.fpa0, sc.snap.dpll_a, refclks[ri], &cand);
            u32 e = d > dot_target ? d - dot_target : dot_target - d;
            if (e < best_err) { best_err = e; best_ref = refclks[ri]; best_dot = d; }
        }
        if (best_ref && best_dot) {
            i915_dpll_limit_t lim;
            i915_limits_dual_lvds(&lim);
            i915_dpll_t best;
            if (i915_find_best_dpll(&lim, dot_target, best_ref, 7, &best) != 0) {
                u32 derr = best.dot > dot_target ? best.dot - dot_target : dot_target - best.dot;
                u32 use_ssc = ((sc.snap.dpll_a >> 13) & 3) == 3 ? 1 : 0;
                if (derr <= dot_target / 200) {
                    u32 fp = i915_compute_fp(&best);
                    if (i915_needs_cb_tune(&best, 20)) fp |= (3u << 22);
                    fp0_w = fp;
                    fp1_w = fp;
                    dpll_w = i915_compute_dpll_reg(&best, 1, use_ssc, 20);
                    print("i915: full modeset: computed PLL ref=");
                    printhex(best_ref);
                    print(" dot="); printhex(best.dot);
                    print(" bios_dot="); printhex(best_dot);
                    print(" fp="); printhex(fp);
                    print("\n");
                } else {
                    print("i915: full modeset: computed dot mismatch, using snapshot PLL\n");
                }
            }
        }
        i915_write32_force(0x6040, fp0_w); /* FPA0 */
        i915_write32_force(0x6044, fp1_w); /* FPA1 */
        i915_write32_force(DPLL_A, dpll_w);
    }
    if (i915_wait_reg(DPLL_A, G6_DPLL_LOCKED, G6_DPLL_LOCKED, 100000) != 0) {
        print("i915: full modeset: DPLL not locked (continuing)\n");
        rc = -1;
        if (!sc.modeset_fail) sc.modeset_fail = "dpll-lock";
    }
    /* Timings: EDID-packed when EDID was read, else snapshot verbatim. */
    if (sc.edid_valid) {
        const i915_edid_mode_t* m = &sc.edid_mode;
        u32 ht = (((m->htotal - 1) << 16) | ((m->hdisplay - 1) & 0xFFFF));
        u32 hb = (((m->htotal - 1) << 16) | ((m->hdisplay - 1) & 0xFFFF));
        u32 hs = (((m->hsync_end - 1) << 16) | ((m->hsync_start - 1) & 0xFFFF));
        u32 vt = (((m->vtotal - 1) << 16) | ((m->vdisplay - 1) & 0xFFFF));
        u32 vb = (((m->vtotal - 1) << 16) | ((m->vdisplay - 1) & 0xFFFF));
        u32 vs = (((m->vsync_end - 1) << 16) | ((m->vsync_start - 1) & 0xFFFF));
        i915_write32_force(0x60000, ht);
        i915_write32_force(0x60004, hb);
        i915_write32_force(0x60008, hs);
        i915_write32_force(0x6000C, vt);
        i915_write32_force(0x60010, vb);
        i915_write32_force(0x60014, vs);
        i915_write32_force(0x6001C, (((m->vdisplay - 1) << 16) | ((m->hdisplay - 1) & 0xFFFF)));
        i915_write32_force(0xE0000, ht);
        i915_write32_force(0xE0004, hb);
        i915_write32_force(0xE0008, hs);
        i915_write32_force(0xE000C, vt);
        i915_write32_force(0xE0010, vb);
        i915_write32_force(0xE0014, vs);
    } else {
    i915_write32_force(0x60000, sc.snap.htotal_a);
    i915_write32_force(0x60004, sc.snap.hblank_a);
    i915_write32_force(0x60008, sc.snap.hsync_a);
    i915_write32_force(0x6000C, sc.snap.vtotal_a);
    i915_write32_force(0x60010, sc.snap.vblank_a);
    i915_write32_force(0x60014, sc.snap.vsync_a);
    i915_write32_force(0x6001C, sc.snap.pipesrc);
    i915_write32_force(0xE0000, sc.snap.pch_trans_htotal_a);
    i915_write32_force(0xE0004, sc.snap.pch_trans_hblank_a);
    i915_write32_force(0xE0008, sc.snap.pch_trans_hsync_a);
    i915_write32_force(0xE000C, sc.snap.pch_trans_vtotal_a);
    i915_write32_force(0xE0010, sc.snap.pch_trans_vblank_a);
    i915_write32_force(0xE0014, sc.snap.pch_trans_vsync_a);
    }
    /* FDI link training (simplified ilk sequence) */
    i915_write32_force(G6_FDI_RX_TUSIZE1_A, i915_read32(G6_PIPE_DATA_M1_A) & 0x3FFu);
    {
        u32 tx = sc.snap.fdi_tx_ctl_a;
        tx &= ~G6_FDI_TRAIN_MASK; tx |= G6_FDI_TRAIN_PAT1 | G6_FDI_TX_ENABLE;
        i915_write32_force(G6_FDI_TX_CTL_A, tx);
        u32 rx = sc.snap.fdi_rx_ctl_a;
        rx &= ~G6_FDI_RX_TRAIN_MASK_CPT; rx |= G6_FDI_RX_PAT1_CPT | G6_FDI_RX_ENABLE;
        i915_write32_force(G6_FDI_RX_CTL_A, rx);
        (void)i915_read32(G6_FDI_RX_CTL_A);
        i915_delay_spin(20000);
        if (i915_wait_reg(G6_FDI_RX_IIR_A, G6_FDI_RX_BIT_LOCK, G6_FDI_RX_BIT_LOCK, 50000) != 0) {
            print("i915: full modeset: FDI train1 bit-lock timeout\n");
            rc = -1;
            if (!sc.modeset_fail) sc.modeset_fail = "fdi-train1";
        }
        tx &= ~G6_FDI_TRAIN_MASK; tx |= G6_FDI_TRAIN_PAT2;
        i915_write32_force(G6_FDI_TX_CTL_A, tx);
        rx &= ~G6_FDI_RX_TRAIN_MASK_CPT; rx |= G6_FDI_RX_PAT2_CPT;
        i915_write32_force(G6_FDI_RX_CTL_A, rx);
        (void)i915_read32(G6_FDI_RX_CTL_A);
        i915_delay_spin(20000);
        if (i915_wait_reg(G6_FDI_RX_IIR_A, G6_FDI_RX_SYMBOL_LOCK, G6_FDI_RX_SYMBOL_LOCK, 50000) != 0) {
            print("i915: full modeset: FDI train2 symbol-lock timeout\n");
            rc = -1;
            if (!sc.modeset_fail) sc.modeset_fail = "fdi-train2";
        }
        tx &= ~G6_FDI_TRAIN_MASK; tx |= G6_FDI_TRAIN_NONE;
        i915_write32_force(G6_FDI_TX_CTL_A, tx);
        rx &= ~G6_FDI_RX_TRAIN_MASK_CPT; rx |= G6_FDI_RX_NORMAL_CPT;
        i915_write32_force(G6_FDI_RX_CTL_A, rx);
    }
    /* LVDS port on (snapshot value + enable) */
    i915_write32_force(G6_PCH_LVDS_A, sc.snap.pch_lvds | G6_LVDS_PORT_EN);
    /* Panel power on */
    if (i915_panel_power_on() != 0) {
        print("i915: full modeset: panel power on timeout\n");
        rc = -1;
        if (!sc.modeset_fail) sc.modeset_fail = "panel-power";
    }
    /* Transcoder on */
    i915_write32_force(G6_TRANS_CONF_A, sc.snap.pch_trans_conf_a | G6_TRANS_ENABLE);
    if (i915_wait_reg(G6_TRANS_CONF_A, G6_TRANS_STATE, G6_TRANS_STATE, 100000) != 0) {
        print("i915: full modeset: trans enable timeout\n");
        rc = -1;
        if (!sc.modeset_fail) sc.modeset_fail = "trans-enable";
    }
    /* Pipe on */
    i915_write32_force(PIPEACONF, sc.snap.pipeconf | PIPE_ENABLE);
    (void)i915_read32(PIPEACONF);
    /* Backlight: restore snapshot PWM values with enable bits set
     * (CPU ctl2 enable bit31, PCH ctl2 enable bit31 | polarity bit29). */
    i915_write32_force(0x48254, sc.snap.blc_pwm_cpu_ctl);
    i915_write32_force(0xC8250, sc.snap.blc_pwm_pch_ctl1);
    i915_write32_force(0xC8254, sc.snap.blc_pwm_pch_ctl2 | (1u << 31) | (1u << 29));
    /* Plane: stride/surf + enable with BIOS control format bits */
    i915_write32_force(DSPASTRIDE, stride);
    i915_write32_force(0x70184, 0);
    i915_write32_force(0x701A4, 0);
    i915_write32_force(DSPASURF, gtt_offset);
    i915_write32_force(DSPACNTR, sc.snap.dspcntr | PLANE_ENABLE);
    (void)i915_read32(DSPASURF);
    __asm__ volatile("mfence" ::: "memory");
    print("i915: full modeset: pipeconf=");
    printhex(i915_read32(PIPEACONF));
    print(" dspcntr="); printhex(i915_read32(DSPACNTR));
    print(" dpll_a="); printhex(i915_read32(DPLL_A));
    print(" rc="); printhex((u64)(u32)rc); print("\n");
    sc.modeset_rc = rc;
    sc.programming_enabled = 0;
    sc.initialized = 1;
    return rc;
}

const char* i915_modeset_fail_reason(void) {
    if (sc.modeset_fail) return sc.modeset_fail;
    return (sc.modeset_rc == 0 && sc.initialized) ? "ok" : "unknown";
}

static int i915_modeset_impl(u64 fb_phys, u64 fb_size, const drm_display_mode_t* mode,
                 u32 bpp, u32 pitch) {
    (void)mode; (void)bpp;
    if (!sc.detected || !sc.mmio_mapped) return -1;
    if (!fb_phys || !fb_size) return -1;
    if (!i915_experimental_modeset_enabled()) return -1;

#ifdef CONFIG_I915_MODESET
    if (i915_modeset_gen6_full(fb_phys, fb_size, pitch) == 0) return 0;
    print("i915: full modeset failed, falling back to BIOS scanout swap\n");
#endif
    /* Conservative BIOS-mode scanout swap: keep existing pipe/timing, only
     * bind the framebuffer into GGTT and update plane surface/stride.
     * This is the lowest-risk path for T420/Gen6 bringup. Full modeset is
     * intentionally not attempted here. */
    if (!sc.gtt_virt) i915_setup_gtt();
    if (!sc.gtt_virt) return -1;

    u32 stride = pitch;
    if (stride == 0) stride = 4096;
    stride = (stride + 63u) & ~63u;
    if (stride > 16384u) return -1;

    u32 gtt_offset = 0;
    if (i915_gtt_bind(fb_phys, fb_size, gtt_offset) == 0xFFFFFFFFu) return -1;

    sc.programming_enabled = 1;
    i915_write32_force(DSPASTRIDE, stride);
    i915_write32_force(0x70184, 0); /* DSPALINOFF */
    i915_write32_force(0x701A4, 0); /* DSPATILEOFF */
    i915_write32_force(DSPASURF, gtt_offset);
    (void)i915_read32(DSPASURF); /* posting read */
    __asm__ volatile("mfence" ::: "memory");
    sc.programming_enabled = 0;

    print("i915: experimental BIOS scanout swap applied\n");
    return 0;
}

int i915_modeset(u64 fb_phys, u64 fb_size, const drm_display_mode_t* mode,
                 u32 bpp, u32 pitch) {
    /* sc/GTT accesses must not alias a static binary's VA overlay. */
    u64 old = kcr3_enter();
    int r = i915_modeset_impl(fb_phys, fb_size, mode, bpp, pitch);
    kcr3_exit(old);
    return r;
}

u64 i915_gem_phys(u64 handle) {
    u64 old = kcr3_enter();
    u64 r = 0;
    for (int i = 0; i < MAX_GEM_OBJECTS; i++) {
        if (gem_objects[i].used && gem_objects[i].handle == handle) {
            r = gem_objects[i].phys_addr;
            break;
        }
    }
    kcr3_exit(old);
    return r;
}

int i915_get_diag(char *out, int max) {
    if (!out || max <= 0) return -1;
    if (!sc.detected) return snprintf(out, (u32)max, "i915: not detected\n");

    int n = snprintf(out, (u32)max,
        "i915: det=%d prog=%d mmio_map=%d ro=%d init=%d dev=%x:%x rev=%x ss=%x:%x\n"
        "i915: bar0=%x bar2=%x mmio_phys=%x bar0_size=%llx cmd=%x mem=%d\n",
        sc.detected, sc.programming_enabled, sc.mmio_mapped, sc.mmio_readonly, sc.initialized,
        sc.vendor_id, sc.device_id, sc.revision, sc.subsystem_vendor, sc.subsystem_device,
        sc.bar0_raw, sc.bar2_raw, sc.mmio_phys,
        (unsigned long long)sc.bar0_size, sc.pci_command,
        (sc.pci_command & 0x2) ? 1 : 0);
    if (n < 0 || n >= max) return n;

    int g = snprintf(out + n, (u32)(max - n),
        "i915: gtt_size=%llx stolen_base=%llx stolen_size=%llx cursor=%llx\n",
        (unsigned long long)sc.gtt_size, (unsigned long long)sc.stolen_base,
        (unsigned long long)sc.stolen_size, (unsigned long long)sc.stolen_cursor);
    if (g > 0) n += g;
    if (!sc.mmio_mapped || !sc.snapshot_valid) {
        int m = snprintf(out + n, (u32)(max - n),
            "i915: snapshot unavailable (CONFIG_I915_MMIO_READONLY=%d)\n",
            i915_mmio_readonly_enabled());
        if (m > 0) n += m;
        return n;
    }

    int m = snprintf(out + n, (u32)(max - n),
        "i915: pipesrc=%x active=%ux%u pipeconf=%x dspcntr=%x dspstride=%u dspsurf=%x linoff=%x tileoff=%x\n"
        "i915: htotal=%x hblank=%x hsync=%x vtotal=%x vblank=%x vsync=%x\n"
        "i915: dpll_a=%x dpll_b=%x fpa0=%x fpa1=%x fpb0=%x fpb1=%x\n"
        "i915: fdi_tx_a=%x fdi_rx_a=%x transa=%x pch_dpll_a=%x pch_dpll_b=%x pch_dpll_sel=%x\n"
        "i915: pch_lvds=%x pp_ctl=%x pp_stat=%x pfit=%x blc_cpu=%x blc_pch1=%x blc_pch2=%x\n",
        sc.snap.pipesrc, (sc.snap.pipesrc >> 16) + 1, (sc.snap.pipesrc & 0xFFFF) + 1,
        sc.snap.pipeconf, sc.snap.dspcntr, sc.snap.dspstride, sc.snap.dspsurf,
        sc.snap.dsplinoff, sc.snap.dsptileoff,
        sc.snap.htotal_a, sc.snap.hblank_a, sc.snap.hsync_a,
        sc.snap.vtotal_a, sc.snap.vblank_a, sc.snap.vsync_a,
        sc.snap.dpll_a, sc.snap.dpll_b, sc.snap.fpa0, sc.snap.fpa1, sc.snap.fpb0, sc.snap.fpb1,
        sc.snap.fdi_tx_ctl_a, sc.snap.fdi_rx_ctl_a, sc.snap.pch_trans_conf_a,
        sc.snap.pch_dpll_a, sc.snap.pch_dpll_b, sc.snap.pch_dpll_sel,
        sc.snap.pch_lvds, sc.snap.pp_control, sc.snap.pp_status,
        sc.snap.pfit_control, sc.snap.blc_pwm_cpu_ctl, sc.snap.blc_pwm_pch_ctl1, sc.snap.blc_pwm_pch_ctl2);
    if (m > 0) n += m;
    return n;
}

PCI_DRIVER(i915, 0x8086, PCI_ANY_ID, 0x03, i915_init);


#else
#include "../../../include/types.h"
#include "drm.h"
#include "../pci/pci.h"
int i915_present(void){return 0;}
int i915_mmio_readonly_enabled(void){return 0;}
int i915_get_diag(char*out,int max){(void)out;(void)max;return 0;}
int i915_bios_pipe_size(u32*w,u32*h){if(w)*w=1024;if(h)*h=768;return 0;}
int i915_bios_fb_enable(u64 a,u64 b,u32 c,u32 d,u32*w,u32*h,u32*s){(void)a;(void)b;(void)c;(void)d;if(w)*w=1024;if(h)*h=768;if(s)*s=4096;return -1;}
int i915_modeset(u64 a,u64 b,const drm_display_mode_t*m,u32 c,u32 d){(void)a;(void)b;(void)m;(void)c;(void)d;return -1;}
u64 i915_gem_create(u32 s){(void)s;return 0;}
void i915_gem_destroy(u64 h){(void)h;}
void* i915_gem_map(u64 h){(void)h;return 0;}
u64 i915_gem_phys(u64 h){(void)h;return 0;}
int i915_init(void* d){(void)d;return -1;}
#endif
