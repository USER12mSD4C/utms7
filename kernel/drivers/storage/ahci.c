// File: drivers/ahci.c
#include "../../../include/ahci.h"
#include "../../arch/x86_64/paging.h"
#include "../pci/pci.h"
#include "../../../include/io.h"
#include "../../../include/string.h"
#include "../../../include/print.h"

extern u32 get_ticks(void);

#define AHCI_CAP        0x00
#define AHCI_GHC        0x04
#define AHCI_IS         0x08
#define AHCI_PI         0x0C

#define AHCI_PxCLB      0x00
#define AHCI_PxCLBU     0x04
#define AHCI_PxFB       0x08
#define AHCI_PxFBU      0x0C
#define AHCI_PxIS       0x10
#define AHCI_PxIE       0x14
#define AHCI_PxCMD      0x18
#define AHCI_PxTFD      0x20
#define AHCI_PxSIG      0x24
#define AHCI_PxSSTS     0x28
#define AHCI_PxCI       0x38
#define AHCI_PxSERR     0x30
#define AHCI_TFD_BSY    (1 << 7)
#define AHCI_TFD_DRDY   (1 << 6)

#define AHCI_GHC_AE     (1 << 31)
#define AHCI_PxCMD_ST   (1 << 0)
#define AHCI_PxCMD_FRE  (1 << 4)
#define AHCI_PxCMD_FR   (1 << 14)
#define AHCI_PxCMD_CR   (1 << 15)

#define SATA_SIG_ATA    0x00000101
#define FIS_TYPE_REG_H2D 0x27

typedef struct {
    u8  cfl:5, a:1, w:1, p:1;
    u8  r:1, b:1, c:1, rsv0:1, pmp:4;
    u16 prdtl;
    volatile u32 prdbc;
    u64 ctba;
    u32 rsv1[4];
} __attribute__((packed)) ahci_cmd_header_t;

typedef struct {
    u64 dba;
    u32 rsv0;
    u32 dbc:22, rsv1:9, i:1;
} __attribute__((packed)) ahci_prdt_entry_t;

typedef struct {
    u8 cfis[64];
    u8 acmd[16];
    u8 rsv[48];
    ahci_prdt_entry_t prdt_entry[8];
} __attribute__((packed)) ahci_cmd_table_t;

typedef struct {
    u8  fis_type;
    u8  pmport:4, rsv0:3, c:1;
    u8  command;
    u8  featurel;
    u8  lba0, lba1, lba2;
    u8  device;
    u8  lba3, lba4, lba5;
    u8  featureh;
    u8  countl, counth;
    u8  icc, control;
    u8  rsv1[4];
} __attribute__((packed)) fis_reg_h2d_t;

static volatile u8* ahci_base = NULL;
static u32 ahci_ports = 0;

__attribute__((aligned(1024))) static ahci_cmd_header_t cmd_list[32];
__attribute__((aligned(256))) static u8 fis_buf[256];
__attribute__((aligned(128))) static ahci_cmd_table_t cmd_table[32];
__attribute__((aligned(16))) static u8 identify_buf[512];

static u64 virt_to_phys(void* ptr) {
    u64 addr = (u64)ptr;
    if (addr >= 0xFFFFFFFF80000000ULL) {
        return addr - 0xFFFFFFFF80000000ULL + 0x100000;
    }
    return addr;
}

/* Poll SxSSTS until the link is active (DET=3, IPM=1) or timeout (ticks).
 * Empty ports (DET=0) give up after 300 ticks so boot does not stall
 * for seconds on every unpopulated port. */
static int ahci_wait_link(int port, u32 timeout_ticks) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    u32 start = get_ticks();
    while (1) {
        u32 ssts = *(volatile u32*)(port_base + AHCI_PxSSTS);
        if ((ssts & 0xF) == 3 && ((ssts >> 8) & 0xF) == 1) return 0;
        u32 elapsed = (u32)(get_ticks() - start);
        if ((ssts & 0xF) == 0 && elapsed >= 300) return -1;
        if (elapsed >= timeout_ticks) return -1;
    }
}

/* Wait for !BSY (device not busy). DRDY is advisory: some controllers
 * (QEMU ich9) do not assert it before the first command, so requiring
 * it breaks IDENTIFY there. Returns raw TFD via out when non-null. */
static int ahci_wait_tfd(int port, u32 timeout_ticks, u32* out_tfd) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    u32 start = get_ticks();
    u32 tfd = 0;
    while (1) {
        tfd = *(volatile u32*)(port_base + AHCI_PxTFD);
        if ((tfd & AHCI_TFD_BSY) == 0) {
            if (out_tfd) *out_tfd = tfd;
            return 0;
        }
        if ((u32)(get_ticks() - start) >= timeout_ticks) {
            if (out_tfd) *out_tfd = tfd;
            return -1;
        }
    }
}

static void ahci_port_stop(int port) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    u32 cmd = *(volatile u32*)(port_base + AHCI_PxCMD);
    cmd &= ~AHCI_PxCMD_ST;
    *(volatile u32*)(port_base + AHCI_PxCMD) = cmd;
    while (*(volatile u32*)(port_base + AHCI_PxCMD) & AHCI_PxCMD_CR);

    cmd &= ~AHCI_PxCMD_FRE;
    *(volatile u32*)(port_base + AHCI_PxCMD) = cmd;
    while (*(volatile u32*)(port_base + AHCI_PxCMD) & AHCI_PxCMD_FR);
}

static void ahci_port_start(int port) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    while (*(volatile u32*)(port_base + AHCI_PxCMD) & AHCI_PxCMD_CR);
    u32 cmd = *(volatile u32*)(port_base + AHCI_PxCMD);
    cmd |= AHCI_PxCMD_FRE;
    cmd |= (1 << 2);
    cmd |= (1 << 1);
    cmd |= AHCI_PxCMD_ST;
    *(volatile u32*)(port_base + AHCI_PxCMD) = cmd;
}

static void ahci_port_init(int port) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    ahci_port_stop(port);

    u64 clb_phys = virt_to_phys(&cmd_list[0]);
    u64 fb_phys = virt_to_phys(&fis_buf[0]);
    u64 ctba_phys = virt_to_phys(&cmd_table[0]);

    *(volatile u32*)(port_base + AHCI_PxCLB) = (u32)clb_phys;
    *(volatile u32*)(port_base + AHCI_PxCLBU) = (u32)(clb_phys >> 32);
    *(volatile u32*)(port_base + AHCI_PxFB) = (u32)fb_phys;
    *(volatile u32*)(port_base + AHCI_PxFBU) = (u32)(fb_phys >> 32);

    *(volatile u32*)(port_base + AHCI_PxIS) = 0xFFFFFFFF;
    *(volatile u32*)(port_base + AHCI_PxIE) = 0;

    memset(&cmd_list[0], 0, sizeof(ahci_cmd_header_t));
    cmd_list[0].ctba = ctba_phys;
    memset(&fis_buf[0], 0, 256);
    memset(&cmd_table[0], 0, sizeof(ahci_cmd_table_t));

    /* Clear stale errors left by firmware before talking to the device. */
    *(volatile u32*)(port_base + AHCI_PxSERR) = 0xFFFFFFFFu;
    *(volatile u32*)(port_base + AHCI_PxIS) = 0xFFFFFFFFu;

    u32 sctl = *(volatile u32*)(port_base + 0x2C);
    sctl = (sctl & ~0xF) | 1;
    *(volatile u32*)(port_base + 0x2C) = sctl;

    for(volatile int i = 0; i < 100000; i++);

    sctl = sctl & ~0xF;
    *(volatile u32*)(port_base + 0x2C) = sctl;

    /* Real drives take up to ~1s to re-establish the link after COMRESET;
     * QEMU is instant, which masked the old too-short busy poll. */
    ahci_wait_link(port, 2000);

    *(volatile u32*)(port_base + AHCI_PxSERR) = 0xFFFFFFFFu;

    ahci_port_start(port);
}

static int ahci_send_cmd(int port, int is_write, u8 cmd_code, u64 lba, u32 count, void* buffer) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;

    memset(&cmd_list[0], 0, sizeof(ahci_cmd_header_t));
    cmd_list[0].cfl = sizeof(fis_reg_h2d_t) / 4;
    cmd_list[0].w = is_write;
    cmd_list[0].prdtl = 1;
    cmd_list[0].ctba = virt_to_phys(&cmd_table[0]);

    memset(&cmd_table[0], 0, sizeof(ahci_cmd_table_t));

    fis_reg_h2d_t* cmdfis = (fis_reg_h2d_t*)(&cmd_table[0].cfis);
    cmdfis->fis_type = FIS_TYPE_REG_H2D;
    cmdfis->c = 1;
    cmdfis->command = cmd_code;

    cmdfis->lba0 = (u8)lba;
    cmdfis->lba1 = (u8)(lba >> 8);
    cmdfis->lba2 = (u8)(lba >> 16);
    cmdfis->device = 1 << 6;
    cmdfis->lba3 = (u8)(lba >> 24);
    cmdfis->lba4 = (u8)(lba >> 32);
    cmdfis->lba5 = (u8)(lba >> 40);

    cmdfis->countl = count & 0xFF;
    cmdfis->counth = (count >> 8) & 0xFF;

    cmd_table[0].prdt_entry[0].dba = virt_to_phys(buffer);
    cmd_table[0].prdt_entry[0].dbc = count * 512 - 1;
    cmd_table[0].prdt_entry[0].i = 1;

    *(volatile u32*)(port_base + AHCI_PxIS) = 0xFFFFFFFF;
    *(volatile u32*)(port_base + AHCI_PxCI) = 1;

    u32 deadline = get_ticks() + 5000;
    while (1) {
        u32 ci = *(volatile u32*)(port_base + AHCI_PxCI);
        u32 is = *(volatile u32*)(port_base + AHCI_PxIS);

        if ((ci & 1) == 0) {
            if (is & (1 << 30)) {
                u32 tfd = *(volatile u32*)(port_base + AHCI_PxTFD);
                return -1;
            }
            if (is & ((1 << 29) | (1 << 28) | (1 << 27) | (1 << 23))) {
                return -1;
            }
            return 0;
        }
        if (is & ((1 << 30) | (1 << 29) | (1 << 28) | (1 << 27) | (1 << 23))) {
            return -1;
        }
        if ((i32)(get_ticks() - deadline) >= 0) {
            return -1;
        }
    }
}

static void ahci_port_identify(int port) {
    volatile u8* port_base = ahci_base + 0x100 + port * 0x80;
    int res = -1;
    for (int attempt = 0; attempt < 3; attempt++) {
        memset(identify_buf, 0, 512);
        *(volatile u32*)(port_base + AHCI_PxSERR) = 0xFFFFFFFFu;
        *(volatile u32*)(port_base + AHCI_PxIS) = 0xFFFFFFFFu;
        u32 tfdv = 0;
        if (ahci_wait_tfd(port, 2000, &tfdv) != 0) {
            print("[ahci] port "); printnum((u64)port);
            print(" device-busy tfd=0x"); printhex(tfdv); print("\n");
            continue;
        }
        res = ahci_send_cmd(port, 0, 0xEC, 0, 1, identify_buf);
        if (res == 0) break;
        print("[ahci] identify port "); printnum((u64)port);
        print(" attempt "); printnum((u64)attempt); print(" failed\n");
    }
    if (res != 0) return;

    u16* data = (u16*)identify_buf;

    char model[41];
    for (int i = 0; i < 40; i+=2) {
        model[i] = data[27 + i/2] >> 8;
        model[i+1] = data[27 + i/2] & 0xFF;
    }
    model[40] = '\0';
    for (int i = 0; i < 40; i++) {
        if (model[i] < 32 || model[i] > 126) model[i] = ' ';
    }

    u64 sectors = 0;
    u64 lba48 = ((u64)data[100] | ((u64)data[101] << 16) |
                 ((u64)data[102] << 32) | ((u64)data[103] << 48));

    if (lba48 > 0 && lba48 < 0x10000000000ULL) {
        sectors = lba48;
    } else {
        sectors = (u64)data[60] | ((u64)data[61] << 16);
    }

    if (sectors == 0) sectors = 2097152;

    extern void ahci_register_disk(int, u64, const char*);
    ahci_register_disk(port, sectors, model);
    print("[ahci] port "); printnum((u64)port); print(" disk: ");
    print(model); print(" sectors="); printnum(sectors); print("\n");
}

int ahci_read(int port, u64 lba, u32 count, void* buffer) {
    return ahci_send_cmd(port, 0, 0x25, lba, count, buffer);
}

int ahci_write(int port, u64 lba, u32 count, void* buffer) {
    int res = ahci_send_cmd(port, 1, 0x35, lba, count, buffer);
    return res;
}

int ahci_init(void) {

    for (int bus = 0; bus < 256; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            for (int func = 0; func < 8; func++) {
                u32 id = pci_read_config(bus, slot, func, 0);
                if (id == 0xFFFFFFFF) {
                    if (func == 0) break;
                    continue;
                }

                u32 class_reg = pci_read_config(bus, slot, func, 8);
                u8 class = (class_reg >> 24) & 0xFF;
                u8 subclass = (class_reg >> 16) & 0xFF;
                u8 progif = (class_reg >> 8) & 0xFF;

                if (class == 0x01 && subclass == 0x06 && progif == 0x01) {

                    u32 bar5 = pci_read_config(bus, slot, func, 0x24);
                    u64 bar5_phys = (u64)(bar5 & ~0xF);

                    if (bar5_phys == 0) {
                        return -1;
                    }

                    u64 virt_addr = 0xFFFF900000000000ULL + bar5_phys;
                    for (u64 i = 0; i < 8192; i += 4096) {
                        paging_map(bar5_phys + i, virt_addr + i, PAGE_PRESENT | PAGE_WRITABLE);
                    }
                    ahci_base = (volatile u8*)virt_addr;

                    volatile u32* ghc = (volatile u32*)(ahci_base + AHCI_GHC);
                    *ghc &= ~2u; /* GHC.IE off: we poll, firmware IRQs only storm */
                    if (!(*ghc & AHCI_GHC_AE)) {
                        *ghc = *ghc | AHCI_GHC_AE;
                        u32 start = get_ticks();
                        while (!(*ghc & AHCI_GHC_AE) && (u32)(get_ticks() - start) < 1000) { }
                    }

                    ahci_ports = *(volatile u32*)(ahci_base + AHCI_PI);

                    print("[ahci] controller ports=0x"); printhex(ahci_ports); print("\n");
                    for (int i = 0; i < 32; i++) {
                        if (ahci_ports & (1 << i)) {
                            volatile u8* port_base = ahci_base + 0x100 + i * 0x80;
                            u32 ssts0 = *(volatile u32*)(port_base + AHCI_PxSSTS);
                            /* Bring the port up unconditionally (COMRESET inside
                             * port_init). Firmware may leave DET/IPM not-yet-active
                             * at boot on real hardware; gating on pre-init link
                             * state silently skipped the internal disk on T420. */
                            ahci_port_init(i);
                            u32 ssts = *(volatile u32*)(port_base + AHCI_PxSSTS);
                            u32 sig = *(volatile u32*)(port_base + AHCI_PxSIG);
                            print("[ahci] port "); printnum((u64)i);
                            print(" pre-det="); printnum((u64)(ssts0 & 0xF));
                            print(" det="); printnum((u64)(ssts & 0xF));
                            print(" ipm="); printnum((u64)((ssts >> 8) & 0xF));
                            print(" sig=0x"); printhex(sig); print("\n");
                            if (sig == SATA_SIG_ATA) {
                                ahci_port_identify(i);
                            }
                        }
                    }
                    return 0;
                }

                u32 header = pci_read_config(bus, slot, func, 12);
                if (func == 0 && !((header >> 16) & 0x80)) break;
            }
        }
    }
    return -1;
}

static const char __ahci_name[] __attribute__((section(".module_name"))) = "ahci";
static int (*__ahci_entry)(void) __attribute__((section(".module_entry"))) = ahci_init;
