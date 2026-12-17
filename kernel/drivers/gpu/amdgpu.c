#include "../../../include/config.h"
#ifdef CONFIG_AMDGPU
/*
 * AMDGPU skeleton (Polaris10/RX570 first).
 * Wand owns identification/decision tables; C is a thin, guarded shim.
 * Default: safe PCI identity + read-only MMIO snapshot. No modeset.
 * Risky paths (firmware/GMC/rings) compile only behind explicit config guards.
 */
#include "amdgpu.h"
#include "amdgpu_detect.h"
#include "amdgpu_regs.h"
#include "../../core/memory.h"
#include "../../arch/x86_64/paging.h"
#include "../../../include/print.h"
#include "../../../include/string.h"

#ifndef PAGE_PCD
#define PAGE_PCD 0x10
#endif
#ifndef PAGE_PWT
#define PAGE_PWT 0x08
#endif

static amdgpu_device_t g_adev;

static u32 amdgpu_mmio_read32(const amdgpu_device_t *adev, u32 reg) {
    if (!adev || !adev->mmio || reg + 4 > adev->mmio_size) return 0;
    return *(volatile u32 *)(adev->mmio + reg);
}

static void amdgpu_mmio_map(u64 phys, u64 size) {
    u64 p = phys & ~0xFFFULL;
    u64 end = (phys + size + 0xFFFULL) & ~0xFFFULL;
    for (u64 a = p; a < end; a += 0x1000) {
        paging_map(a, a, PAGE_PRESENT | PAGE_WRITABLE | PAGE_PWT | PAGE_PCD);
    }
}

static u64 amdgpu_pci_bar_addr(pci_dev_t *pci, int bar) {
    if (!pci || bar < 0 || bar > 5) return 0;
    u32 raw = pci->bar[bar];
    u64 addr = raw & 0xFFFFFFF0u;
    /* 64-bit memory BARs only (bit2 is an address bit on I/O BARs), and the
     * high dword must not be read past bar[5]. */
    if (!(raw & 0x1u) && (raw & 0x4u) && bar < 5) {
        addr |= ((u64)pci->bar[bar + 1] << 32);
    }
    return addr;
}

static u64 amdgpu_pci_bar_size(pci_dev_t *pci, int bar) {
    /* Probe BAR size: write all-ones, read back, restore. Standard PCI mechanism.
     * This is a PCI config-space probe, not a GPU MMIO register write. */
    u8 bus = pci->bus, slot = pci->slot, func = pci->func;
    u8 off = (u8)(0x10 + bar * 4);
    u32 orig = pci_read_config(bus, slot, func, off);
    pci_write_config(bus, slot, func, off, 0xFFFFFFFFu);
    u32 sized = pci_read_config(bus, slot, func, off);
    pci_write_config(bus, slot, func, off, orig);
    if ((orig & 0x1) != 0) {
        u32 mask = sized & 0xFFFFFFFCu;
        if (mask == 0) return 0;
        return (u64)(~mask + 1u);
    }
    u32 mask = sized & 0xFFFFFFF0u;
    if (mask == 0) return 0;
    u64 size = (u64)(~mask + 1u);
    if ((orig & 0x4) != 0 && bar < 5) {
        u8 off_hi = (u8)(off + 4);
        u32 orig_hi = pci_read_config(bus, slot, func, off_hi);
        pci_write_config(bus, slot, func, off_hi, 0xFFFFFFFFu);
        u32 sized_hi = pci_read_config(bus, slot, func, off_hi);
        pci_write_config(bus, slot, func, off_hi, orig_hi);
        u64 mask64 = ((u64)sized_hi << 32) | mask;
        size = (~mask64 + 1ULL);
    }
    return size;
}

static void amdgpu_capture_bars(amdgpu_device_t *adev, pci_dev_t *pci) {
    int high_half = 0;
    for (int i = 0; i < 6; i++) {
        u32 raw = pci->bar[i];
        adev->bars[i] = raw;
        if (high_half) {
            /* High dword of the previous 64-bit BAR: not a separate BAR.
             * The 64-bit size probe in the previous iteration already sized
             * the pair; probing this slot standalone would write all-ones
             * to the high dword and mis-decode it as its own BAR. */
            adev->bar_is_io[i] = 0;
            adev->bar_is_64[i] = 0;
            adev->bar_is_prefetch[i] = 0;
            adev->bar_phys[i] = 0;
            adev->bar_size[i] = 0;
            high_half = 0;
            continue;
        }
        adev->bar_is_io[i] = (raw & 0x1u) ? 1u : 0u;
        adev->bar_is_64[i] = (!adev->bar_is_io[i] && (raw & 0x4u)) ? 1u : 0u;
        adev->bar_is_prefetch[i] = (!adev->bar_is_io[i] && (raw & 0x8u)) ? 1u : 0u;
        if (adev->bar_is_io[i]) {
            adev->bar_phys[i] = (u64)(raw & 0xFFFFFFFCu);
            adev->bar_size[i] = amdgpu_pci_bar_size(pci, i);
        } else if (adev->bar_is_64[i]) {
            adev->bar_phys[i] = amdgpu_pci_bar_addr(pci, i);
            adev->bar_size[i] = amdgpu_pci_bar_size(pci, i);
        } else {
            adev->bar_phys[i] = (u64)(raw & 0xFFFFFFF0u);
            adev->bar_size[i] = amdgpu_pci_bar_size(pci, i);
        }
        if (adev->bar_is_64[i] && i < 5) high_half = 1;
    }
}

static const char *amdgpu_asic_name(u32 kind) {
    if (kind == 10) return "Polaris10";
    if (kind == 11) return "Polaris11";
    if (kind == 12) return "Polaris12";
    if (kind == 20) return "VegaAPU";
    return "unknown";
}

/* g_adev BSS sits in the VA range a static ET_EXEC binary overlays in
 * its AS; read it under kernel CR3 (see i915.c kcr3 note). */
extern u64 kcr3_enter(void);
extern void kcr3_exit(u64 old);
int amdgpu_present(void) {
    u64 old = kcr3_enter();
    int r = g_adev.attached != 0;
    kcr3_exit(old);
    return r;
}
const amdgpu_device_t *amdgpu_get_device(void) {
    u64 old = kcr3_enter();
    const amdgpu_device_t *r = g_adev.attached ? &g_adev : NULL;
    kcr3_exit(old);
    return r;
}

static int amdgpu_experimental_enabled(void) {
#ifdef CONFIG_AMDGPU_HW_BRINGUP
    return 1;
#else
    return 0;
#endif
}

void amdgpu_dump_info(void) {
    if (!g_adev.attached) { print("amdgpu: not attached\n"); return; }
    print("amdgpu: did=0x"); printhex(g_adev.did);
    print(" asic="); print(amdgpu_asic_name(g_adev.asic_kind));
    print(" mmio=0x"); printhex(g_adev.mmio_phys);
    print(" fb=0x"); printhex(g_adev.fb_phys);
    print(" reg0=0x"); printhex(g_adev.reg0);
    print("\n");
}

int amdgpu_get_diag(char *out, int max) {
    if (!out || max <= 0) return -1;
    if (!g_adev.attached) return snprintf(out, (u32)max, "amdgpu: not attached\n");
    int n = snprintf(out, (u32)max,
        "amdgpu: attached did=%x rid=%x ssid=%08x asic=%s rx570=%llu\n"
        "amdgpu: bdf=%02x:%02x.%x pci_cmd=%x mmio=%llx+%llx fb=%llx+%llx\n"
        "amdgpu: reg0=%x reg4=%x grbm=%x grbm2=%x mc_ramcfg=%x memsize_mb=%u\n"
        "amdgpu: mc_seq_misc0=%x mc_fb_loc=%x mc_fb_off=%x\n"
        "amdgpu: features=0x%x fw=%u rings=%u gmc=%u vram=%llu\n",
        g_adev.did, g_adev.rid, g_adev.pci_ssid, amdgpu_asic_name(g_adev.asic_kind),
        (unsigned long long)amdgpu_is_rx570(g_adev.did),
        g_adev.pci ? g_adev.pci->bus : 0,
        g_adev.pci ? g_adev.pci->slot : 0,
        g_adev.pci ? g_adev.pci->func : 0,
        g_adev.pci_cmd,
        (unsigned long long)g_adev.mmio_phys,
        (unsigned long long)g_adev.mmio_size,
        (unsigned long long)g_adev.fb_phys,
        (unsigned long long)g_adev.fb_size,
        g_adev.reg0, g_adev.reg4, g_adev.grbm_status, g_adev.grbm_status2,
        g_adev.mc_arb_ramcfg, g_adev.config_memsize_mb,
        g_adev.mc_seq_misc0, g_adev.mc_vm_fb_location, g_adev.mc_vm_fb_offset,
        g_adev.features, g_adev.ucode_count, g_adev.ring_count,
        g_adev.gmc.initialized,
        (unsigned long long)g_adev.gmc.vram_size);
    if (n < 0) return n;
    int total = n;
#ifdef CONFIG_AMDGPU_DIAG
    if (total < max) {
        int m = snprintf(out + total, (u32)(max - total),
            "amdgpu: diag probe=%d fw=%d gmc=%d gem_vram=%d sdma=%d compute=%d\n",
#ifdef CONFIG_AMDGPU_PROBE
            1,
#else
            0,
#endif
#ifdef CONFIG_AMDGPU_FIRMWARE
            1,
#else
            0,
#endif
#ifdef CONFIG_AMDGPU_GMC
            1,
#else
            0,
#endif
#ifdef CONFIG_AMDGPU_GEM_VRAM
            1,
#else
            0,
#endif
#ifdef CONFIG_AMDGPU_SDMA
            1,
#else
            0,
#endif
#ifdef CONFIG_AMDGPU_COMPUTE
            1
#else
            0
#endif
        );
        if (m > 0) total += m;
    }
    for (u32 i = 0; i < g_adev.ucode_count && total < max; i++) {
        const amdgpu_ucode_t *u = &g_adev.ucode[i];
        int m = snprintf(out + total, (u32)(max - total),
            "amdgpu: ucode[%u] %s req=%u loaded=%u valid=%u size=%llu ver=%u\n",
            i, u->name[0] ? u->name : "?", u->required, u->loaded, u->valid,
            (unsigned long long)u->size, u->ucode_version);
        if (m > 0) total += m;
    }
#endif
    return total;
}

static void amdgpu_fill_firmware_manifest(amdgpu_device_t *adev) {
    /* Manifest only; no loading here. Actual load behind CONFIG_AMDGPU_FIRMWARE. */
    static const char *names[] = {
        "amdgpu/polaris10_mc.bin",
        "amdgpu/polaris10_smc.bin",
        "amdgpu/polaris10_pfp_2.bin",
        "amdgpu/polaris10_me_2.bin",
        "amdgpu/polaris10_ce_2.bin",
        "amdgpu/polaris10_mec_2.bin",
        "amdgpu/polaris10_mec2_2.bin",
        "amdgpu/polaris10_rlc.bin",
        "amdgpu/polaris10_sdma.bin",
        "amdgpu/polaris10_sdma1.bin",
    };
    adev->ucode_count = 0;
    for (u32 i = 0; i < (u32)(sizeof(names) / sizeof(names[0])) && i < AMDGPU_UCODE_MAX; i++) {
        amdgpu_ucode_t *u = &adev->ucode[i];
        memset(u, 0, sizeof(*u));
        strncpy(u->name, names[i], AMDGPU_FW_NAME_MAX - 1);
        u->required = 1;
        u->fw_type = i + 1;
        adev->ucode_count++;
    }
}

int amdgpu_init(pci_dev_t *pci) {
    if (!pci) return -1;
#ifdef CONFIG_AMDGPU_PROBE
    if (amdgpu_is_supported(pci->vendor_id, pci->device_id) == 0) return -1;
#else
    (void)pci;
    return -1;
#endif
    if (g_adev.attached) return -1;

    memset(&g_adev, 0, sizeof(g_adev));
    g_adev.pci = pci;
    g_adev.did = pci->device_id;
    g_adev.rid = (u32)(pci_read_config(pci->bus, pci->slot, pci->func, 0x08) & 0xFFu);
    g_adev.pci_ssid = pci_read_config(pci->bus, pci->slot, pci->func, 0x2C);
    g_adev.asic_kind = (u32)amdgpu_asic_kind(pci->device_id);
    amdgpu_capture_bars(&g_adev, pci);
    print("[AMDGPU] probe did=0x"); printhex(pci->device_id);
    print(" rid=0x"); printhex(g_adev.rid);
    print(" ssid=0x"); printhex(g_adev.pci_ssid);
    if (pci->device_id == 0x67DF) print(" RX570/580");
    print("\n");
    g_adev.features = 0;
#ifdef CONFIG_AMDGPU_PROBE
    g_adev.features |= (u32)amdgpu_feature_probe();
#endif
#ifdef CONFIG_AMDGPU_DIAG
    g_adev.features |= (u32)amdgpu_feature_diag();
#endif
#ifdef CONFIG_AMDGPU_FIRMWARE
    g_adev.features |= (u32)amdgpu_feature_firmware();
#endif
#ifdef CONFIG_AMDGPU_GMC
    g_adev.features |= (u32)amdgpu_feature_gmc();
#endif
#ifdef CONFIG_AMDGPU_GEM_VRAM
    g_adev.features |= (u32)amdgpu_feature_gem_vram();
#endif
#ifdef CONFIG_AMDGPU_SDMA
    g_adev.features |= (u32)amdgpu_feature_sdma();
#endif
#ifdef CONFIG_AMDGPU_COMPUTE
    g_adev.features |= (u32)amdgpu_feature_compute();
#endif

    /* Enable MMIO/BusMaster decode for identity reads. This is a PCI config
     * write (not GPU MMIO). No other MMIO writes are performed by Stage 0/1. */
    u32 cmd = pci_read_config(pci->bus, pci->slot, pci->func, 0x04);
    g_adev.pci_cmd = cmd;
    print("[AMDGPU] pci cmd(before)=0x"); printhex(cmd); print("\n");
    cmd |= 0x06; /* MEM + BUS master; keep IO bit as-is */
    pci_write_config(pci->bus, pci->slot, pci->func, 0x04, cmd);
    g_adev.pci_cmd = pci_read_config(pci->bus, pci->slot, pci->func, 0x04);
    print("[AMDGPU] pci cmd(after)=0x"); printhex(g_adev.pci_cmd); print("\n");

    int mmio_bar = (int)amdgpu_mmio_bar(g_adev.did);
    int fb_bar = (int)amdgpu_fb_bar(g_adev.did);
    g_adev.mmio_phys = amdgpu_pci_bar_addr(pci, mmio_bar);
    g_adev.fb_phys = amdgpu_pci_bar_addr(pci, fb_bar);
    g_adev.fb_size = amdgpu_pci_bar_size(pci, fb_bar);
    u64 bar_mmio_size = amdgpu_pci_bar_size(pci, mmio_bar);
    g_adev.mmio_size = amdgpu_mmio_map_size();
    if (bar_mmio_size != 0 && bar_mmio_size < g_adev.mmio_size)
        g_adev.mmio_size = bar_mmio_size;

    if (g_adev.mmio_phys == 0) {
        print("amdgpu: mmio BAR missing\n");
        return -1;
    }

    amdgpu_mmio_map(g_adev.mmio_phys, g_adev.mmio_size);
    g_adev.mmio = (volatile u8 *)g_adev.mmio_phys;

    /* Conservative read-only identity snapshot. All offsets are MMIO dword
     * indices from Linux 7.2.1 gmc/oss headers and are within the 256KB map. */
    g_adev.reg0 = amdgpu_mmio_read32(&g_adev, 0x0);
    g_adev.reg4 = amdgpu_mmio_read32(&g_adev, 0x4);
    g_adev.grbm_status = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRBM_STATUS * 4);
    g_adev.grbm_status2 = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRBM_STATUS2 * 4);
    g_adev.mc_arb_ramcfg = amdgpu_mmio_read32(&g_adev, AMDGPU_MMC_ARB_RAMCFG * 4);
    g_adev.config_memsize_mb = amdgpu_mmio_read32(&g_adev, AMDGPU_MMCONFIG_MEMSIZE * 4);
    g_adev.vram_size = amdgpu_vram_size_mb(g_adev.config_memsize_mb) * 1024ULL * 1024ULL;
    {
        u32 chmap = amdgpu_mmio_read32(&g_adev, 0x801 * 4); /* MC_SHARED_CHMAP */
        g_adev.vram_width = (u32)amdgpu_vram_width(g_adev.mc_arb_ramcfg, chmap);
    }
    g_adev.mc_seq_misc0 = amdgpu_mmio_read32(&g_adev, AMDGPU_MMMC_SEQ_MISC0 * 4);
    g_adev.mc_vm_fb_location = amdgpu_mmio_read32(&g_adev, AMDGPU_MMMC_VM_FB_LOCATION * 4);
    g_adev.mc_vm_fb_offset = amdgpu_mmio_read32(&g_adev, AMDGPU_MMMC_VM_FB_OFFSET * 4);
    g_adev.vram_start = amdgpu_fb_base(g_adev.mc_vm_fb_location);
    g_adev.fb_offset = amdgpu_fb_offset(g_adev.mc_vm_fb_offset);
    {
        amdgpu_gmc_aperture_t ap;
        if (amdgpu_gmc_aperture(g_adev.vram_start, g_adev.vram_size, &ap) == 0) {
            g_adev.vram_end = ap.vram_end;
            g_adev.aper_low = ap.aper_low;
            g_adev.aper_high = ap.aper_high;
            g_adev.gmc.vram_size = g_adev.vram_size;
            g_adev.gmc.fb_start = g_adev.vram_start;
            g_adev.gmc.fb_end = ap.vram_end;
        }
    }
    g_adev.grph_control = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_CONTROL * 4);
    g_adev.grph_addr_lo = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS * 4);
    g_adev.grph_addr_hi = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS_HIGH * 4);
    g_adev.grph_pitch = amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_PITCH * 4);
    g_adev.crtc_h_total = amdgpu_mmio_read32(&g_adev, 0x1b80 * 4); /* CRTC_H_TOTAL */
    g_adev.crtc_v_total = amdgpu_mmio_read32(&g_adev, 0x1b87 * 4); /* CRTC_V_TOTAL */
    g_adev.crtc_control = amdgpu_mmio_read32(&g_adev, 0x1b9c * 4); /* CRTC_CONTROL */

    amdgpu_fill_firmware_manifest(&g_adev);

#ifdef CONFIG_AMDGPU_FIRMWARE
    (void)amdgpu_fw_load_all(&g_adev);
#endif
#ifdef CONFIG_AMDGPU_GMC
    /* GMC init is intentionally staged; skeleton only in this pass. */
#endif
#ifdef CONFIG_AMDGPU_COMPUTE
    (void)amdgpu_compute_init(&g_adev);
#endif

    g_adev.attached = 1;

    print("amdgpu: attached did=0x"); printhex(g_adev.did);
    if (amdgpu_is_rx570(g_adev.did)) print(" (RX570)");
    print(" asic="); print(amdgpu_asic_name(g_adev.asic_kind));
    print(" mmio_bar="); printnum((u64)mmio_bar);
    print(" mmio=0x"); printhex(g_adev.mmio_phys);
    print(" fb=0x"); printhex(g_adev.fb_phys);
    print(" reg0=0x"); printhex(g_adev.reg0);
    print(" vram_mb="); printhex(amdgpu_vram_size_mb(g_adev.config_memsize_mb));
    print(" vram_w="); printhex(g_adev.vram_width);
    print(" fb_base=0x"); printhex(g_adev.vram_start);
    print(" fb_off=0x"); printhex(g_adev.fb_offset);
    print(" vram_end=0x"); printhex(g_adev.vram_end);
    print(" aper=0x"); printhex(g_adev.aper_low); print("-"); printhex(g_adev.aper_high);
    print(" crtc_ht="); printhex(g_adev.crtc_h_total);
    print(" crtc_vt="); printhex(g_adev.crtc_v_total);
    print(" crtc_ctl="); printhex(g_adev.crtc_control);
    print("\n");
    return 0;
}


static void amdgpu_mmio_write32(const amdgpu_device_t *adev, u32 reg_byte_off, u32 val) {
    if (!adev || !adev->mmio || reg_byte_off + 4 > adev->mmio_size) return;
    *(volatile u32 *)(adev->mmio + reg_byte_off) = val;
}

/* DCE11 BIOS-scanout swap: keep BIOS display timing/configuration, point
 * CRTC0 primary plane at our framebuffer (GPU VA via Wand planner).
 * Mirrors the i915 BIOS swap path. Gated by CONFIG_AMDGPU_MODESET. */
int amdgpu_modeset(u64 fb_phys, u64 fb_size, u32 pitch, u32 width, u32 height) {
#ifndef CONFIG_AMDGPU_MODESET
    (void)fb_phys; (void)fb_size; (void)pitch; (void)width; (void)height;
    return -1;
#else
    if (!g_adev.attached || !g_adev.mmio) return -1;
    if (!fb_phys || !fb_size || pitch == 0 || width == 0 || height == 0) return -1;
    if (fb_phys < g_adev.fb_phys || fb_phys + fb_size > g_adev.fb_phys + g_adev.fb_size) {
        print("amdgpu: modeset fb outside BAR0 aperture\n");
        return -1;
    }
    amdgpu_scanout_plan_t plan;
    u64 is_apu = (g_adev.asic_kind == 20) ? 1 : 0;
    amdgpu_dce11_scanout_plan(is_apu, g_adev.fb_phys, fb_phys, pitch, width, height, &plan);
    print("amdgpu: modeset gpu_va=");
    printhex(((u64)plan.addr_hi << 32) | plan.addr_lo);
    print(" pitch_dwords="); printhex(plan.pitch_dwords);
    print(" bios_addr=");
    printhex(((u64)g_adev.grph_addr_hi << 32) | g_adev.grph_addr_lo);
    print(" bios_pitch="); printhex(g_adev.grph_pitch);
    print("\n");

    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS_HIGH * 4, plan.addr_hi);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS * 4, plan.addr_lo);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_PITCH * 4, plan.pitch_dwords);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_X_START * 4, 0);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_Y_START * 4, 0);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_X_END * 4, plan.x_end);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_Y_END * 4, plan.y_end);
    /* Preserve BIOS GRPH_CONTROL (format/swap/depth) verbatim, then latch. */
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMGRPH_CONTROL * 4, g_adev.grph_control);
    amdgpu_mmio_write32(&g_adev, AMDGPU_MMDCP0_GRPH_UPDATE * 4,
                        amdgpu_mmio_read32(&g_adev, AMDGPU_MMDCP0_GRPH_UPDATE * 4) | GRPH_UPDATE_LOCK);
    (void)amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS * 4);
    print("amdgpu: BIOS scanout swap applied addr=");
    printhex(amdgpu_mmio_read32(&g_adev, AMDGPU_MMGRPH_PRIMARY_SURFACE_ADDRESS * 4));
    print("\n");
    return 0;
#endif
}

PCI_DRIVER(amdgpu_polaris10, 0x1002, PCI_ANY_ID, 0x03, amdgpu_init);

#else
#include "../../../include/types.h"
int amdgpu_present(void){return 0;}
const void *amdgpu_get_device(void){return (void*)0;}
int amdgpu_get_diag(char*out,int max){(void)out;(void)max;return 0;}
void amdgpu_dump_info(void){}
int amdgpu_init(void*d){(void)d;return -1;}
int amdgpu_modeset(u64 a,u64 b,u32 c,u32 d,u32 e){(void)a;(void)b;(void)c;(void)d;(void)e;return -1;}
#endif
