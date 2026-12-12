#include "../../../include/config.h"
#ifdef CONFIG_NOUVEAU
/* Nouveau/Pascal skeleton (GTX 1050 Ti target). SAFE PROBE ONLY.
 * No hardware available for testing - do not modeset/accel.
 * Wand owns identification/decision logic; C is thin MMIO/PCI shim.
 */
#include "nouveau.h"
#include "nouveau_detect.h"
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

typedef struct {
    pci_dev_t *pci;
    u64 mmio_phys;
    volatile u8 *mmio;
    u64 mmio_size;
    u64 fb_phys;
    u32 did;
    u32 boot0;
    int attached;
} nouveau_sc_t;

static nouveau_sc_t sc;

static u32 nv_read32(u32 reg) {
    return *(volatile u32*)(sc.mmio + reg);
}

static void nv_map_bar(u64 phys, u64 size) {
    u64 p = phys & ~0xFFFULL;
    u64 end = (phys + size + 0xFFFULL) & ~0xFFFULL;
    for (u64 a = p; a < end; a += 0x1000) {
        paging_map(a, a, PAGE_PRESENT | PAGE_WRITABLE | PAGE_PWT | PAGE_PCD);
    }
}

static u64 pci_bar_addr(pci_dev_t *pci, int bar) {
    if (!pci || bar < 0 || bar > 5) return 0;
    u32 raw = pci->bar[bar];
    u64 addr = raw & 0xFFFFFFF0u;
    if (!(raw & 0x1u) && (raw & 0x4u) && bar < 5) {
        addr |= ((u64)pci->bar[bar + 1] << 32);
    }
    return addr;
}

int nouveau_present(void) { return sc.attached; }

int nouveau_get_diag(char *out, int max) {
    if (!out || max <= 0) return -1;
    if (!sc.attached) return snprintf(out, (u32)max, "nouveau: not attached\n");
    return snprintf(out, (u32)max,
        "nouveau: did=%x gp107=%llu gtx1050ti=%llu untested=1\n"
        "nouveau: mmio=%llx fb=%llx boot0=%x\n",
        sc.did,
        (unsigned long long)nouveau_is_gp107(sc.did),
        (unsigned long long)nouveau_is_gtx1050ti(sc.did),
        (unsigned long long)sc.mmio_phys,
        (unsigned long long)sc.fb_phys,
        sc.boot0);
}

int nouveau_init(pci_dev_t *pci) {
    if (!pci) return -1;
    if (nouveau_is_supported(pci->vendor_id, pci->device_id) == 0) {
        /* Identify-only: never touch MMIO on unsupported generations. */
        u64 fam = nouveau_family(pci->device_id);
        print("nouveau: unsupported NVIDIA did=0x"); printhex(pci->device_id);
        print(" family=");
        if (fam == 2) print("GP102 (GTX 1080 Ti class)");
        else if (fam == 3) print("GB203 (RTX 5070 Ti class)");
        else if (fam == 4) print("GB205 (RTX 5070 class)");
        else print("unknown");
        print(" - no driver path yet, skipping\n");
        return -1;
    }
    if (sc.attached) return -1;

    memset(&sc, 0, sizeof(sc));
    sc.pci = pci;
    sc.did = pci->device_id;

    u32 cmd = pci_read_config(pci->bus, pci->slot, pci->func, 0x04);
    cmd |= 0x07;
    pci_write_config(pci->bus, pci->slot, pci->func, 0x04, cmd);

    int mmio_bar = (int)nouveau_mmio_bar(sc.did);
    int fb_bar = (int)nouveau_fb_bar(sc.did);
    sc.mmio_phys = pci_bar_addr(pci, mmio_bar);
    sc.fb_phys = pci_bar_addr(pci, fb_bar);
    sc.mmio_size = 0x200000; /* conservative map, no modeset */

    if (sc.mmio_phys == 0) return -1;
    nv_map_bar(sc.mmio_phys, sc.mmio_size);
    sc.mmio = (volatile u8*)sc.mmio_phys;

    /* Safe identity read only - NO modeset/accel, no hardware to test. */
    sc.boot0 = nv_read32(0x0);
    sc.attached = 1;

    print("nouveau: detected did=0x"); printhex(sc.did);
    if (nouveau_is_gtx1050ti(sc.did)) print(" (GTX 1050 Ti, UNTESTED)");
    print(" mmio=0x"); printhex(sc.mmio_phys);
    print(" boot0=0x"); printhex(sc.boot0);
    print("\n");
    return 0;
}

PCI_DRIVER(nouveau_gp107, 0x10de, PCI_ANY_ID, 0x03, nouveau_init);

#else
#include "../../../include/types.h"
int nouveau_present(void){return 0;}
int nouveau_get_diag(char*out,int max){(void)out;(void)max;return 0;}
int nouveau_init(void*d){(void)d;return -1;}
#endif
