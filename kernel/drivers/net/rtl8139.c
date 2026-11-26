#include "rtl8139.h"
#include "netdev.h"
#include "../../../include/io.h"
#include "../../../include/string.h"
#include "../../core/memory.h"
#include "../pci/pci.h"
#include "../gpu/drm.h"
#include "../../arch/x86_64/idt.h"

#define RTL8139_VENDOR 0x10EC
#define RTL8139_DEVICE 0x8139

#define RTL_IDR0      0x00
#define RTL_MAR0      0x08
#define RTL_TSD       0x10
#define RTL_TSAD      0x20
#define RTL_RBSTART   0x30
#define RTL_CMD       0x37
#define RTL_CAPR      0x38
#define RTL_CBR       0x3A
#define RTL_IMR       0x3C
#define RTL_ISR       0x3E
#define RTL_TCR       0x40
#define RTL_RCR       0x44
#define RTL_RXMISSED  0x4C
#define RTL_CONFIG1   0x52

#define RTL_CMD_RESET    0x10
#define RTL_CMD_RX_ENB   0x08
#define RTL_CMD_TX_ENB   0x04
#define RTL_CMD_RX_EMPTY 0x01

#define RTL_ISR_ROK      0x0001
#define RTL_ISR_RER      0x0002
#define RTL_ISR_TOK      0x0004
#define RTL_ISR_TER      0x0008
#define RTL_ISR_RXOVER   0x0010
#define RTL_ISR_RXUNDR   0x0020
#define RTL_ISR_FIFOOVER 0x0040
#define RTL_ISR_PCSTO    0x4000
#define RTL_ISR_PCIERR   0x8000

#define RTL_ISR_RX_ACK   (RTL_ISR_ROK | RTL_ISR_RXOVER | RTL_ISR_FIFOOVER)
#define RTL_ISR_ERR      (RTL_ISR_RER | RTL_ISR_RXOVER | RTL_ISR_RXUNDR | RTL_ISR_FIFOOVER | RTL_ISR_PCSTO | RTL_ISR_PCIERR)
#define RTL_IMR_RUN      (RTL_ISR_ROK | RTL_ISR_ERR)

#define RTL_TSD_OWN       0x2000U
#define RTL_TSD_TOK       0x8000U
#define RTL_TSD_SIZE_MASK 0x1FFFU

#define RTL_RX_STAT_OK    0x0001U

#define RTL_RCR_AAP       0x00000001U
#define RTL_RCR_APM       0x00000002U
#define RTL_RCR_AM        0x00000004U
#define RTL_RCR_AB        0x00000008U
#define RTL_RCR_NOWRAP    0x00000080U
#define RTL_RCR_DMA_MAX   (7U << 8)
#define RTL_RCR_FIFO_NONE (7U << 13)
#define RTL_RCR_BASE      (RTL_RCR_NOWRAP | RTL_RCR_DMA_MAX | RTL_RCR_FIFO_NONE | RTL_RCR_AB | RTL_RCR_AM | RTL_RCR_APM)

#define RTL_TCR_IFG96     (3U << 24)
#define RTL_TCR_DMA_BURST (6U << 8)
#define RTL_TCR_RETRY     (8U << 4)
#define RTL_TCR_VALUE     (RTL_TCR_IFG96 | RTL_TCR_DMA_BURST | RTL_TCR_RETRY)

#define RTL_RX_RING_LEN  8192U
#define RTL_RX_PAD       16U
#define RTL_RX_WRAP_PAD  2048U
#define RTL_RX_TOTAL     (RTL_RX_RING_LEN + RTL_RX_PAD + RTL_RX_WRAP_PAD)
#define RTL_RX_RING_MASK (RTL_RX_RING_LEN - 1U)
#define RTL_RX_MAX_SIZE  1518U

#define RTL_MAX_FRAME    1514U
#define RTL_MIN_FRAME    60U
#define TX_BUF_SIZE      1536
#define RTL_TX_DESC      4

#define RTL_TX_TIMEOUT   20000
#define RTL_RESET_TIMEOUT 100000
#define RTL_RX_BUDGET    32
#define RTL_IRQ_UNHANDLED_MAX 4096

typedef struct {
    u16 iobase;
    u8 mac[6];
    u8 *rxbuf;
    u8 *txbuf[RTL_TX_DESC];
    u32 rx_phys;
    u32 tx_phys[RTL_TX_DESC];
    u32 cur_rx;
    int tx_idx;
    int attached;
    int registered;
    int irq;
    int irq_disabled;
    int unhandled;
    u32 rx_mode;
    net_device_t netdev;
} rtl8139_softc_t;

static rtl8139_softc_t *sc = NULL;
static u8 rtl_rx_scratch[TX_BUF_SIZE] __attribute__((aligned(64)));

static inline unsigned long rtl_irq_save(void) {
    unsigned long flags;
    __asm__ volatile ("pushfq\n\tpopq %0\n\tcli" : "=r"(flags) : : "memory", "cc");
    return flags;
}

static inline void rtl_irq_restore(unsigned long flags) {
    __asm__ volatile ("pushq %0\n\tpopfq" : : "r"(flags) : "memory", "cc");
}

static inline void rtl_write8(u16 reg, u8 v) { outb((u16)(sc->iobase + reg), v); }
static inline u8 rtl_read8(u16 reg) { return inb((u16)(sc->iobase + reg)); }
static inline void rtl_write16(u16 reg, u16 v) { outw((u16)(sc->iobase + reg), v); }
static inline u16 rtl_read16(u16 reg) { return inw((u16)(sc->iobase + reg)); }
static inline void rtl_write32(u16 reg, u32 v) { outl((u16)(sc->iobase + reg), v); }
static inline u32 rtl_read32(u16 reg) { return inl((u16)(sc->iobase + reg)); }

static void rtl_rx_resync(void) {
    sc->cur_rx = (u32)rtl_read16(RTL_CBR);
    rtl_write16(RTL_CAPR, (u16)(sc->cur_rx - 16U));
}

static void rtl_apply_rx_mode(void) {
    rtl_write32(RTL_RCR, sc->rx_mode);
    rtl_read32(RTL_RCR);
}

static int rtl8139_netdev_send(net_device_t *dev, const u8 *data, u16 len) {
    unsigned long flags;
    u32 status;
    u32 txlen;
    int idx;
    int timeout;

    (void)dev;

    if (!sc || !sc->attached || !data || len == 0 || len > RTL_MAX_FRAME) {
        return -1;
    }

    flags = rtl_irq_save();

    idx = sc->tx_idx;
    timeout = RTL_TX_TIMEOUT;
    status = rtl_read32(RTL_TSD + idx * 4);

    while (!(status & RTL_TSD_OWN) && timeout-- > 0) {
        __asm__ volatile ("pause");
        status = rtl_read32(RTL_TSD + idx * 4);
    }

    if (timeout <= 0) {
        rtl_irq_restore(flags);
        return -1;
    }

    txlen = (len < RTL_MIN_FRAME) ? RTL_MIN_FRAME : (u32)len;

    memcpy(sc->txbuf[idx], data, len);
    if (txlen > len) {
        memset(sc->txbuf[idx] + len, 0, txlen - len);
    }

    rtl_write32(RTL_TSAD + idx * 4, sc->tx_phys[idx]);
    rtl_write32(RTL_TSD + idx * 4, txlen & RTL_TSD_SIZE_MASK);

    sc->tx_idx = (idx + 1) & (RTL_TX_DESC - 1);

    rtl_irq_restore(flags);
    return (int)len;
}

static int rtl8139_netdev_recv(net_device_t *dev, u8 *buffer, u16 max_len) {
    u32 status;
    u32 off;
    u32 rx_size;
    u32 frame_len;
    u16 copy_len;

    (void)dev;

    if (!sc || !sc->attached || !sc->rxbuf || !buffer || max_len == 0) {
        return 0;
    }

    if (rtl_read8(RTL_CMD) & RTL_CMD_RX_EMPTY) {
        return 0;
    }

    off = sc->cur_rx & RTL_RX_RING_MASK;
    __asm__ volatile ("" : : : "memory");
    memcpy(&status, sc->rxbuf + off, 4);

    if (!(status & RTL_RX_STAT_OK)) {
        return 0;
    }

    rx_size = status >> 16;

    if (rx_size == 0xFFF0U) {
        return 0;
    }

    if (rx_size < 4U || rx_size > RTL_RX_MAX_SIZE) {
        rtl_rx_resync();
        sc->netdev.rx_errors++;
        return 0;
    }

    frame_len = rx_size - 4U;
    copy_len = (frame_len > (u32)max_len) ? max_len : (u16)frame_len;

    memcpy(buffer, sc->rxbuf + off + 4U, copy_len);

    sc->cur_rx = (sc->cur_rx + rx_size + 4U + 3U) & ~3U;
    rtl_write16(RTL_CAPR, (u16)(sc->cur_rx - 16U));

    return (int)copy_len;
}

static int rtl8139_recv_locked(net_device_t *dev, u8 *buffer, u16 max_len) {
    unsigned long flags;
    int len;

    flags = rtl_irq_save();
    len = rtl8139_netdev_recv(dev, buffer, max_len);
    rtl_irq_restore(flags);
    return len;
}

static void rtl8139_set_promisc(net_device_t *dev, int enable) {
    unsigned long flags;

    (void)dev;

    if (!sc || !sc->attached) {
        return;
    }

    flags = rtl_irq_save();

    if (enable) {
        sc->rx_mode = RTL_RCR_BASE | RTL_RCR_AAP;
        sc->netdev.flags |= NETDEV_FLAG_PROMISC;
    } else {
        sc->rx_mode = RTL_RCR_BASE;
        sc->netdev.flags &= ~NETDEV_FLAG_PROMISC;
    }

    rtl_apply_rx_mode();
    rtl_irq_restore(flags);
}

void rtl8139_handle_irq(void) {
    u16 isr;
    int budget;

    if (!sc || !sc->attached) {
        return;
    }

    isr = rtl_read16(RTL_ISR);

    if (isr == 0xFFFFU) {
        rtl_write16(RTL_IMR, 0);
        if (sc->irq >= 0) {
            irq_mask(sc->irq);
        }
        sc->irq_disabled = 1;
        return;
    }

    if (isr == 0) {
        if (++sc->unhandled >= RTL_IRQ_UNHANDLED_MAX) {
            rtl_write16(RTL_IMR, 0);
            if (sc->irq >= 0) {
                irq_mask(sc->irq);
            }
            sc->irq_disabled = 1;
        }
        return;
    }

    sc->unhandled = 0;
    rtl_write16(RTL_ISR, isr);

    if (isr & RTL_ISR_RX_ACK) {
        budget = RTL_RX_BUDGET;
        while (budget-- > 0) {
            int len = rtl8139_netdev_recv(&sc->netdev, rtl_rx_scratch, (u16)sizeof(rtl_rx_scratch));
            if (len <= 0) {
                break;
            }
            netdev_receive(&sc->netdev, rtl_rx_scratch, (u16)len);
        }
    }

    if (isr & RTL_ISR_ERR) {
        rtl_write32(RTL_RXMISSED, 0);
    }

    if (isr & (RTL_ISR_RXOVER | RTL_ISR_FIFOOVER)) {
        rtl_rx_resync();
    }
}

static void rtl8139_irq_handler(void) {
    rtl8139_handle_irq();
}

int rtl8139_init(pci_dev_t *pci) {
    u32 cmd;
    u64 phys;
    int timeout;
    int i;
    int irq_line;

    if (!pci) {
        return -1;
    }

    if (pci->vendor_id != RTL8139_VENDOR || pci->device_id != RTL8139_DEVICE) {
        return -1;
    }

    if (sc) {
        return -1;
    }

    sc = (rtl8139_softc_t *)kmalloc(sizeof(rtl8139_softc_t));
    if (!sc) {
        return -1;
    }

    memset(sc, 0, sizeof(rtl8139_softc_t));

    sc->iobase = (u16)(pci->bar[0] & 0xFFFCU);
    sc->irq = -1;
    sc->rx_mode = RTL_RCR_BASE;

    print("  RTL8139: IO base=");
    printhex(sc->iobase);
    print("\n");

    cmd = pci_read_config(pci->bus, pci->slot, pci->func, 0x04);
    cmd |= 0x07U;
    pci_write_config(pci->bus, pci->slot, pci->func, 0x04, cmd);

    rtl_write8(RTL_CONFIG1, 0x00);
    rtl_write8(RTL_CMD, RTL_CMD_RESET);

    timeout = RTL_RESET_TIMEOUT;
    while ((rtl_read8(RTL_CMD) & RTL_CMD_RESET) && timeout-- > 0) {
        __asm__ volatile ("pause");
    }

    if (timeout <= 0) {
        goto fail;
    }

    for (i = 0; i < 6; i++) {
        sc->mac[i] = rtl_read8(RTL_IDR0 + i);
    }

    print("  RTL8139: MAC ");
    for (i = 0; i < 6; i++) {
        if (i) {
            print(":");
        }
        printhex(sc->mac[i]);
    }
    print("\n");

    sc->rxbuf = (u8 *)kmalloc_aligned(RTL_RX_TOTAL, 4096);
    if (!sc->rxbuf) {
        goto fail;
    }

    memset(sc->rxbuf, 0, RTL_RX_TOTAL);
    phys = (u64)sc->rxbuf;
    if (phys > 0xFFFFFFFFULL) {
        goto fail;
    }
    sc->rx_phys = (u32)phys;

    for (i = 0; i < RTL_TX_DESC; i++) {
        sc->txbuf[i] = (u8 *)kmalloc_aligned(TX_BUF_SIZE, 4096);
        if (!sc->txbuf[i]) {
            goto fail;
        }
        memset(sc->txbuf[i], 0, TX_BUF_SIZE);
        phys = (u64)sc->txbuf[i];
        if (phys > 0xFFFFFFFFULL) {
            goto fail;
        }
        sc->tx_phys[i] = (u32)phys;
    }

    rtl_write8(RTL_CMD, 0x00);
    rtl_write32(RTL_RBSTART, sc->rx_phys);

    sc->cur_rx = 0;
    rtl_write16(RTL_CAPR, (u16)(sc->cur_rx - 16U));

    for (i = 0; i < RTL_TX_DESC; i++) {
        rtl_write32(RTL_TSAD + i * 4, sc->tx_phys[i]);
        rtl_write32(RTL_TSD + i * 4, RTL_TSD_OWN);
    }

    rtl_write32(RTL_MAR0, 0xFFFFFFFFU);
    rtl_write32(RTL_MAR0 + 4, 0xFFFFFFFFU);

    rtl_apply_rx_mode();
    rtl_write32(RTL_TCR, RTL_TCR_VALUE);
    rtl_write32(RTL_RXMISSED, 0);

    rtl_write16(RTL_IMR, 0);
    rtl_write16(RTL_ISR, 0xFFFFU);
    rtl_write8(RTL_CMD, RTL_CMD_RX_ENB | RTL_CMD_TX_ENB);

    strcpy(sc->netdev.name, "eth0");
    memcpy(sc->netdev.mac, sc->mac, 6);
    sc->netdev.mtu = 1500;
    sc->netdev.priv = sc;
    sc->netdev.send = rtl8139_netdev_send;
    sc->netdev.recv = rtl8139_recv_locked;
    sc->netdev.set_promisc = rtl8139_set_promisc;
    sc->netdev.flags = 0;

    if (netdev_register(&sc->netdev) != 0) {
        goto fail;
    }
    sc->registered = 1;

    sc->netdev.flags = NETDEV_FLAG_UP | NETDEV_FLAG_RUNNING;
    sc->attached = 1;

    print("  RTL8139: OK\n");

    irq_line = (int)(pci_read_config(pci->bus, pci->slot, pci->func, 0x3C) & 0xFF);

    print("  RTL8139: irq_line=");
    printnum((u64)irq_line);
    print("\n");

    if (irq_line >= 3 && irq_line <= 15 && irq_line != 2) {
        sc->irq = irq_line;
        irq_mask(irq_line);
        idt_register_irq(irq_line, rtl8139_irq_handler);
        rtl_write16(RTL_ISR, 0xFFFFU);
        rtl_write16(RTL_IMR, RTL_IMR_RUN);
        print("  RTL8139: handler set\n");
        irq_unmask(irq_line);
        print("  RTL8139: irq unmasked\n");
    } else {
        print("  RTL8139: no usable IRQ line\n");
    }

    return 0;

fail:
    rtl_write16(RTL_IMR, 0);
    rtl_write8(RTL_CMD, 0x00);

    if (sc->irq >= 0) {
        irq_mask(sc->irq);
        idt_register_irq(sc->irq, NULL);
    }

    sc->attached = 0;

    if (sc->registered) {
        netdev_unregister(&sc->netdev);
        sc->registered = 0;
    }

    for (i = 0; i < RTL_TX_DESC; i++) {
        if (sc->txbuf[i]) {
            kfree_aligned(sc->txbuf[i]);
            sc->txbuf[i] = NULL;
        }
    }

    if (sc->rxbuf) {
        kfree_aligned(sc->rxbuf);
        sc->rxbuf = NULL;
    }

    kfree(sc);
    sc = NULL;
    return -1;
}

void rtl8139_dump_regs(void) {
    if (!sc) {
        print("RTL8139: not attached\n");
        return;
    }

    print("RTL8139 registers:\n");
    print("  CMD: 0x");
    printhex(rtl_read8(RTL_CMD));
    print("\n  ISR: 0x");
    printhex(rtl_read16(RTL_ISR));
    print("\n  IMR: 0x");
    printhex(rtl_read16(RTL_IMR));
    print("\n  CAPR: 0x");
    printhex(rtl_read16(RTL_CAPR));
    print("\n  CBR: 0x");
    printhex(rtl_read16(RTL_CBR));
    print("\n  RCR: 0x");
    printhex(rtl_read32(RTL_RCR));
    print("\n  cur_rx: ");
    printnum(sc->cur_rx);
    print("\n  unhandled: ");
    printnum((u64)sc->unhandled);
    print("\n  irq_disabled: ");
    printnum((u64)sc->irq_disabled);
    print("\n");

    for (int i = 0; i < RTL_TX_DESC; i++) {
        print("  TSD");
        printnum((u64)i);
        print(": 0x");
        printhex(rtl_read32(RTL_TSD + i * 4));
        print("\n");
    }
}

void rtl8139_send(u8 *data, u16 len) {
    if (sc) {
        rtl8139_netdev_send(&sc->netdev, data, len);
    }
}

int rtl8139_recv(u8 *buffer, u16 max_len) {
    if (!sc) {
        return 0;
    }
    return rtl8139_recv_locked(&sc->netdev, buffer, max_len);
}

void rtl8139_get_mac(u8 *mac) {
    if (sc && sc->attached) {
        memcpy(mac, sc->mac, 6);
        return;
    }
    mac[0] = 0x52;
    mac[1] = 0x54;
    mac[2] = 0x00;
    mac[3] = 0x12;
    mac[4] = 0x34;
    mac[5] = 0x56;
}

int rtl8139_present(void) {
    return (sc && sc->attached);
}

PCI_DRIVER(rtl8139, 0x10EC, 0x8139, 0x02, rtl8139_init);
