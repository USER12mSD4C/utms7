#include "../../../include/config.h"
#ifdef CONFIG_USB_XHCI
#include "xhci.h"
#include "usb_internal.h"
#include "../../../include/io.h"
#include "../../../include/print.h"
#include "../../../include/string.h"
#include "../../core/memory.h"
#include "../../arch/x86_64/paging.h"
#include "../pci/pci.h"
#include "../input/keyboard.h"
#include "../input/mouse.h"

extern void usb_hid_handle_kbd_report(u8 *prev, int *has_prev, const u8 *rep);
extern void usb_hid_handle_mouse_report(const u8 *rep, u32 len);
extern int usb_storage_attach(u8 slot_id, u8 iface, u8 ep_in, u16 mps_in, u8 ep_out, u16 mps_out);

#define XHCI_CAPLENGTH  0x00
#define XHCI_HCSPARAMS1 0x04
#define XHCI_HCCPARAMS1 0x10
#define XHCI_DBOFF      0x14
#define XHCI_RTSOFF     0x18

#define XHCI_USBCMD     0x00
#define XHCI_USBSTS     0x04
#define XHCI_PAGESIZE   0x08
#define XHCI_CRCR       0x18
#define XHCI_DCBAAP     0x30
#define XHCI_CONFIG     0x38
#define XHCI_PORTSC(p)  (0x400 + ((u32)(p)-1)*0x10)

#define USBCMD_RS   (1u<<0)
#define USBCMD_HCRST (1u<<1)
#define USBCMD_INTE (1u<<2)
#define USBSTS_HCH  (1u<<0)
#define USBSTS_CNR  (1u<<11)

#define PORTSC_CCS  (1u<<0)
#define PORTSC_PED  (1u<<1)
#define PORTSC_PR   (1u<<4)
#define PORTSC_PP   (1u<<9)
#define PORTSC_CSC  (1u<<17)
#define PORTSC_PRC  (1u<<21)
#define PORTSC_WRC  (1u<<19)
#define PORTSC_PEC  (1u<<22)
#define PORTSC_OCC  (1u<<20)
#define PORTSC_PLC  (1u<<22)
#define PORTSC_CHANGE (PORTSC_CSC|PORTSC_PEC|PORTSC_WRC|PORTSC_OCC|PORTSC_PRC|(1u<<18)|(1u<<17))

#define TRB_NORMAL 1
#define TRB_SETUP  2
#define TRB_DATA   3
#define TRB_STATUS 4
#define TRB_LINK   6
#define TRB_ENABLE_SLOT 9
#define TRB_ADDR_DEV 11
#define TRB_CONFIG_EP 12
#define TRB_EVAL_CTX 13
#define TRB_TRANSFER 32
#define TRB_CMD_CMPL 33
#define TRB_PORT_STS 34

#define TRB_CYCLE (1u<<0)
#define TRB_ENT   (1u<<1)
#define TRB_ISP   (1u<<2)
#define TRB_IOC   (1u<<5)
#define TRB_IDT   (1u<<6)
#define TRB_DIR_IN (1u<<16)
#define TRB_TRT_OUT (2u<<16)
#define TRB_TRT_IN  (3u<<16)

typedef struct { u64 param; u32 status; u32 control; } __attribute__((packed)) trb_t;
typedef struct { u32 seg_addr_lo; u32 seg_addr_hi; u32 seg_size; u32 rsvd; } __attribute__((packed)) erst_entry_t;

#define DEV_NONE 0
#define DEV_KBD  1
#define DEV_MOUSE 2
#define DEV_MS   3

typedef struct {
    int active;
    u8 slot_id;
    u8 port;
    u8 speed;
    u8 dev_type;
    u8 intr_ep;
    u8 intr_dci;
    u16 intr_mps;
    u8 interval;
    trb_t *ep0_ring;
    u64 ep0_ring_phys;
    u32 ep0_idx;
    u8 ep0_cycle;
    trb_t *intr_ring;
    u64 intr_ring_phys;
    u32 intr_idx;
    u8 intr_cycle;
    u8 *input_ctx;
    u64 input_ctx_phys;
    u8 *dev_ctx;
    u64 dev_ctx_phys;
    u8 prev_report[8];
    int has_prev;
} xhci_dev_t;

typedef struct {
    int used;
    u8 bus, slot, func;
    volatile u8 *mmio;
    volatile u8 *op;
    volatile u32 *db;
    volatile u8 *rt;
    u32 ctx_size;
    u8 max_slots;
    u8 max_ports;
    u64 *dcbaa;
    u64 dcbaa_phys;
    trb_t *cmd_ring;
    u64 cmd_ring_phys;
    u32 cmd_idx;
    u8 cmd_cycle;
    trb_t *evt_ring;
    u64 evt_ring_phys;
    u32 evt_idx;
    u8 evt_cycle;
    erst_entry_t *erst;
    u64 erst_phys;
    xhci_dev_t devs[16];
} xhci_ctrl_t;

static xhci_ctrl_t g_ctrls[USB_MAX_CTRL];
static int g_xhci_count = 0;

static inline u32 rd32(volatile void *p){ return *(volatile u32*)p; }
static inline void wr32(volatile void *p, u32 v){ *(volatile u32*)p = v; }
static inline u64 rd64(volatile void *p){ u64 lo=*(volatile u32*)p; u64 hi=*(volatile u32*)((volatile u8*)p+4); return (hi<<32)|lo; }
static inline void wr64(volatile void *p, u64 v){ *(volatile u32*)p=(u32)v; *(volatile u32*)((volatile u8*)p+4)=(u32)(v>>32); }

static void *dma_alloc(u64 *phys, u64 bytes) {
    u64 sz = (bytes + 4095) & ~4095ULL;
    void *p = kmalloc_aligned(sz, 4096);
    if (!p) return NULL;
    memset(p, 0, sz);
    *phys = (u64)p;
    return p;
}
static void spin(u32 n){ for(volatile u32 i=0;i<n;i++) __asm__ volatile("pause"); }

static void ring_doorbell(xhci_ctrl_t *c, u8 slot, u8 target){ wr32((volatile u8*)c->db + (u32)slot*4, target); }

static void trb_set(trb_t *t, u64 param, u32 status, u32 control, u8 cycle) {
    t->param = param; t->status = status; t->control = (control & ~1u) | (cycle?1u:0u);
}

static void ring_enqueue(trb_t *ring, u32 *idx, u8 *cycle, u64 param, u32 status, u32 control, u32 cap) {
    u32 i = *idx;
    trb_set(&ring[i], param, status, control, *cycle);
    i++;
    if (i >= cap - 1) {
        trb_set(&ring[i], (u64)&ring[0], 0, (TRB_LINK<<10) | (1u<<1), *cycle); /* toggle */
        i = 0;
        *cycle ^= 1;
    }
    *idx = i;
}

static int evt_poll(xhci_ctrl_t *c, trb_t *out, u32 loops) {
    for (u32 n=0;n<loops;n++) {
        trb_t *ev = &c->evt_ring[c->evt_idx];
        if (((ev->control & 1) ? 1 : 0) != (c->evt_cycle ? 1 : 0)) { spin(500); continue; }
        *out = *ev;
        c->evt_idx++;
        if (c->evt_idx >= 256) { c->evt_idx = 0; c->evt_cycle ^= 1; }
        volatile u8 *ir = c->rt + 0x20;
        u64 erdp = c->evt_ring_phys + (u64)c->evt_idx*sizeof(trb_t);
        wr64(ir + 0x18, erdp | (1u<<3));
        return 0;
    }
    return -1;
}

static int cmd_submit(xhci_ctrl_t *c, u64 param, u32 status, u32 control, trb_t *ev) {
    ring_enqueue(c->cmd_ring, &c->cmd_idx, &c->cmd_cycle, param, status, control, 256);
    ring_doorbell(c, 0, 0);
    for (int tries=0; tries<8; tries++) {
        if (evt_poll(c, ev, 200000) != 0) return -1;
        u32 type = (ev->control >> 10) & 0x3F;
        if (type == TRB_CMD_CMPL) {
            u32 cc = (ev->status >> 24) & 0xFF;
            return cc == 1 ? 0 : -(int)cc;
        }
        /* skip other events */
    }
    return -1;
}

static u32 *ctx_ptr(u8 *ctx, u32 ctx_size, u32 idx) { return (u32*)(ctx + (u64)idx * ctx_size); }
static void ctx_zero(u8 *ctx, u32 ctx_size, u32 n) { memset(ctx, 0, (u64)n * ctx_size); }

static int ctrl_xfer(xhci_ctrl_t *c, xhci_dev_t *d, usb_setup_pkt_t *setup, void *data, u16 len, int dir_in) {
    trb_t *ring = d->ep0_ring; u32 *idx=&d->ep0_idx; u8 *cyc=&d->ep0_cycle;
    u64 sparam = 0; memcpy(&sparam, setup, 8);
    u32 trt = (len == 0) ? 0 : (dir_in ? TRB_TRT_IN : TRB_TRT_OUT);
    ring_enqueue(ring, idx, cyc, sparam, 8, (TRB_SETUP<<10) | TRB_IDT | trt, 256);
    if (len && data) {
        ring_enqueue(ring, idx, cyc, (u64)data, len, (TRB_DATA<<10) | (dir_in ? TRB_DIR_IN : 0), 256);
    }
    ring_enqueue(ring, idx, cyc, 0, 0, (TRB_STATUS<<10) | TRB_IOC | ((dir_in || len==0) ? 0 : TRB_DIR_IN), 256);
    ring_doorbell(c, d->slot_id, 1);
    for (int i=0; i<16; i++) {
        trb_t ev;
        if (evt_poll(c, &ev, 300000) != 0) return -1;
        u32 type = (ev.control >> 10) & 0x3F;
        if (type == TRB_TRANSFER) {
            u32 cc = (ev.status >> 24) & 0xFF;
            if (cc == 1 || cc == 13) return 0;
            return -cc;
        }
        /* port status etc - ignore */
    }
    return -1;
}

static int xhci_wait(u32 (*read_fn)(void*), void*arg, u32 mask, u32 val, u32 loops) {
    (void)read_fn; (void)arg; (void)mask; (void)val; (void)loops; return -1;
}

static int xhci_reset(xhci_ctrl_t *c) {
    u32 cmd = rd32(c->op + XHCI_USBCMD);
    cmd &= ~USBCMD_RS;
    wr32(c->op + XHCI_USBCMD, cmd);
    for (int i=0;i<100000;i++) { if (rd32(c->op + XHCI_USBSTS) & USBSTS_HCH) break; spin(100); }
    if (!(rd32(c->op + XHCI_USBSTS) & USBSTS_HCH)) { print("[xhci] halt timeout\n"); return -1; }
    wr32(c->op + XHCI_USBCMD, rd32(c->op + XHCI_USBCMD) | USBCMD_HCRST);
    for (int i=0;i<100000;i++) {
        if (!(rd32(c->op + XHCI_USBCMD) & USBCMD_HCRST) && !(rd32(c->op + XHCI_USBSTS) & USBSTS_CNR)) return 0;
        spin(100);
    }
    print("[xhci] reset timeout\n");
    return -1;
}

static int xhci_setup_rings(xhci_ctrl_t *c) {
    c->dcbaa = dma_alloc(&c->dcbaa_phys, 256 * sizeof(u64));
    c->cmd_ring = dma_alloc(&c->cmd_ring_phys, 256 * sizeof(trb_t));
    c->evt_ring = dma_alloc(&c->evt_ring_phys, 256 * sizeof(trb_t));
    c->erst = dma_alloc(&c->erst_phys, sizeof(erst_entry_t));
    if (!c->dcbaa || !c->cmd_ring || !c->evt_ring || !c->erst) return -1;
    c->cmd_idx = 0; c->cmd_cycle = 1; c->evt_idx = 0; c->evt_cycle = 1;
    /* link TRB at end of cmd ring */
    trb_set(&c->cmd_ring[255], c->cmd_ring_phys, 0, (TRB_LINK<<10)|(1u<<1), 1);

    wr64(c->op + XHCI_DCBAAP, c->dcbaa_phys);
    u64 crcr = c->cmd_ring_phys | 1; /* RCS */
    wr64(c->op + XHCI_CRCR, crcr);

    c->erst[0].seg_addr_lo = (u32)c->evt_ring_phys;
    c->erst[0].seg_addr_hi = (u32)(c->evt_ring_phys >> 32);
    c->erst[0].seg_size = 256;
    volatile u8 *ir = c->rt + 0x20;
    wr32(ir + 0x08, 1); /* ERSTSZ */
    wr64(ir + 0x10, c->erst_phys);
    wr64(ir + 0x18, c->evt_ring_phys | (1u<<3));
    return 0;
}

static int port_reset(xhci_ctrl_t *c, u8 port) {
    volatile u8 *p = c->op + XHCI_PORTSC(port);
    u32 sc = rd32(p);
    if (!(sc & PORTSC_CCS)) return -1;
    /* power if needed */
    if (!(sc & PORTSC_PP)) { wr32(p, (sc | PORTSC_PP) & ~PORTSC_CHANGE); spin(20000); sc = rd32(p); }
    /* clear change bits */
    wr32(p, (sc & ~PORTSC_CHANGE) | PORTSC_CHANGE);
    sc = rd32(p);
    wr32(p, (sc & ~PORTSC_CHANGE) | PORTSC_PR);
    for (int i=0;i<200000;i++) { sc = rd32(p); if (sc & PORTSC_PRC) break; spin(100); }
    if (!(rd32(p) & PORTSC_PRC)) { print("[xhci] port reset timeout\n"); return -1; }
    wr32(p, (rd32(p) & ~PORTSC_CHANGE) | PORTSC_PRC | PORTSC_CSC | PORTSC_PEC | PORTSC_WRC | PORTSC_OCC);
    spin(5000);
    sc = rd32(p);
    if (!(sc & PORTSC_PED)) { print("[xhci] port not enabled\n"); return -1; }
    return 0;
}

static int xhci_address_device(xhci_ctrl_t *c, xhci_dev_t *d, u8 port) {
    trb_t ev;
    u8 slot_id = 0;
    if (cmd_submit(c, 0, 0, (TRB_ENABLE_SLOT<<10), &ev) != 0) { print("[xhci] enable slot failed\n"); return -1; }
    slot_id = (ev.control >> 24) & 0xFF;
    if (slot_id == 0 || slot_id > c->max_slots) return -1;
    d->slot_id = slot_id;
    d->port = port;
    d->input_ctx = dma_alloc(&d->input_ctx_phys, 33 * c->ctx_size);
    d->dev_ctx = dma_alloc(&d->dev_ctx_phys, 32 * c->ctx_size);
    d->ep0_ring = dma_alloc(&d->ep0_ring_phys, 256 * sizeof(trb_t));
    if (!d->input_ctx || !d->dev_ctx || !d->ep0_ring) return -1;
    d->ep0_idx = 0; d->ep0_cycle = 1;
    trb_set(&d->ep0_ring[255], d->ep0_ring_phys, 0, (TRB_LINK<<10)|(1u<<1), 1);
    c->dcbaa[slot_id] = d->dev_ctx_phys;

    u32 speed = (rd32(c->op + XHCI_PORTSC(port)) >> 10) & 0xF;
    d->speed = speed;
    u16 mps = 8;
    if (speed == 3 || speed == 4) mps = 64; /* SS */
    else mps = 64; /* HS default, will refine from desc */
    if (speed == 2) mps = 8; /* LS */
    if (speed == 1) mps = 64; /* FS */

    memset(d->input_ctx, 0, 33 * c->ctx_size);
    u32 *ic = (u32*)d->input_ctx;
    ic[1] = 3; /* add slot + ep0 */
    u32 *slot_ctx = ctx_ptr(d->input_ctx, c->ctx_size, 1);
    u32 *ep0_ctx = ctx_ptr(d->input_ctx, c->ctx_size, 2);
    slot_ctx[0] = (1u<<27) | ((u32)speed << 20);
    slot_ctx[1] = ((u32)port << 16);
    /* EP0: EP type control=4, CErr=3, MPS */
    ep0_ctx[1] = (3u<<1) | (4u<<3) | ((u32)mps<<16);
    u64 deq = d->ep0_ring_phys | 1;
    ep0_ctx[2] = (u32)deq;
    ep0_ctx[3] = (u32)(deq >> 32);
    ep0_ctx[4] = 8; /* avg TRB len */

    if (cmd_submit(c, d->input_ctx_phys, 0, (TRB_ADDR_DEV<<10) | ((u32)slot_id<<24), &ev) != 0) {
        print("[xhci] address device failed\n"); return -1;
    }
    d->active = 1;
    return 0;
}

static int get_descriptor(xhci_ctrl_t *c, xhci_dev_t *d, u8 type, u8 idx, void *buf, u16 len) {
    usb_setup_pkt_t s; memset(&s,0,sizeof(s));
    s.bmRequestType = 0x80; s.bRequest = USB_REQ_GET_DESCRIPTOR;
    s.wValue = ((u16)type<<8) | idx; s.wIndex = 0; s.wLength = len;
    return ctrl_xfer(c,d,&s,buf,len,1);
}

static int set_configuration(xhci_ctrl_t *c, xhci_dev_t *d, u8 cfg) {
    usb_setup_pkt_t s; memset(&s,0,sizeof(s));
    s.bmRequestType = 0x00; s.bRequest = USB_REQ_SET_CONFIGURATION;
    s.wValue = cfg; s.wIndex = 0; s.wLength = 0;
    return ctrl_xfer(c,d,&s,NULL,0,0);
}

static int set_protocol_boot(xhci_ctrl_t *c, xhci_dev_t *d, u8 iface) {
    usb_setup_pkt_t s; memset(&s,0,sizeof(s));
    s.bmRequestType = 0x21; s.bRequest = USB_REQ_SET_PROTOCOL;
    s.wValue = 0; /* boot protocol */ s.wIndex = iface; s.wLength = 0;
    return ctrl_xfer(c,d,&s,NULL,0,0);
}

static int set_idle(xhci_ctrl_t *c, xhci_dev_t *d, u8 iface) {
    usb_setup_pkt_t s; memset(&s,0,sizeof(s));
    s.bmRequestType = 0x21; s.bRequest = USB_REQ_SET_IDLE;
    s.wValue = 0; s.wIndex = iface; s.wLength = 0;
    return ctrl_xfer(c,d,&s,NULL,0,0);
}

static trb_t *bulk_rings[USB_MAX_CTRL][16][32];
static u64 bulk_ring_phys_s[USB_MAX_CTRL][16][32];
static u32 bulk_idx_s[USB_MAX_CTRL][16][32];
static u8 bulk_cyc_s[USB_MAX_CTRL][16][32];

static int configure_ep(xhci_ctrl_t *c, xhci_dev_t *d, u8 ep_addr, u8 ep_type, u16 mps, u8 interval) {
    u8 ep_num = ep_addr & 0x0F;
    u8 dir_in = (ep_addr & 0x80) ? 1 : 0;
    u8 dci = ep_num * 2 + (dir_in ? 1 : 0);
    d->intr_dci = dci;
    d->intr_mps = mps;
    d->intr_ep = ep_addr;
    d->interval = interval;

    d->intr_ring = dma_alloc(&d->intr_ring_phys, 256 * sizeof(trb_t));
    if (!d->intr_ring) return -1;
    d->intr_idx = 0; d->intr_cycle = 1;
    trb_set(&d->intr_ring[255], d->intr_ring_phys, 0, (TRB_LINK<<10)|(1u<<1), 1);

    memset(d->input_ctx, 0, 33 * c->ctx_size);
    u32 *ic = (u32*)d->input_ctx;
    ic[1] = 1 | (1u << dci); /* add slot, add ep */
    u32 *slot_ctx = ctx_ptr(d->input_ctx, c->ctx_size, 1);
    u32 *dev_slot = ctx_ptr(d->dev_ctx, c->ctx_size, 0);
    slot_ctx[0] = dev_slot[0];
    slot_ctx[1] = dev_slot[1];
    slot_ctx[2] = dev_slot[2];
    slot_ctx[3] = dev_slot[3];
    slot_ctx[0] &= ~(0x1Fu << 27);
    slot_ctx[0] |= ((u32)dci << 27);

    u32 *ep_ctx = ctx_ptr(d->input_ctx, c->ctx_size, dci + 1);
    u32 ep_type_val = dir_in ? 7 : 3; /* interrupt IN=7, OUT=3 */
    u8 ival = interval;
    if (d->speed >= 3) { }
    else if (d->speed == 2) { }
    else { if (ival < 3) ival = 3; }
    ep_ctx[0] = ((u32)ival << 16);
    ep_ctx[1] = (3u<<1) | (ep_type_val<<3) | ((u32)mps<<16);
    u64 deq = d->intr_ring_phys | 1;
    ep_ctx[2] = (u32)deq;
    ep_ctx[3] = (u32)(deq >> 32);
    ep_ctx[4] = mps;

    trb_t ev;
    if (cmd_submit(c, d->input_ctx_phys, 0, (TRB_CONFIG_EP<<10) | ((u32)d->slot_id<<24), &ev) != 0) {
        print("[xhci] configure endpoint failed\n"); return -1;
    }
    return 0;
}

static xhci_ctrl_t *find_ctrl_for_slot(u8 slot_id, xhci_dev_t **out) {
    for (int ci=0; ci<g_xhci_count; ci++) {
        xhci_ctrl_t *c = &g_ctrls[ci];
        if (!c->used) continue;
        for (int di=0; di<16; di++) {
            xhci_dev_t *d = &c->devs[di];
            if (d->active && d->slot_id == slot_id) { if(out)*out=d; return c; }
        }
    }
    return NULL;
}

int xhci_configure_bulk_ep(u8 slot_id, u8 ep_addr, u16 mps, u8 ep_type_in) {
    xhci_dev_t *d = NULL;
    xhci_ctrl_t *c = find_ctrl_for_slot(slot_id, &d);
    if (!c || !d) { print("[xhci] bulk ep no dev\n"); return -1; }
    u8 ep_num = ep_addr & 0x0F;
    u8 dir_in = (ep_addr & 0x80) ? 1 : 0;
    u8 dci = ep_num * 2 + (dir_in ? 1 : 0);
    u64 ring_phys = 0;
    trb_t *ring = dma_alloc(&ring_phys, 256 * sizeof(trb_t));
    if (!ring) { print("[xhci] bulk ring alloc fail\n"); return -1; }
    memset(ring, 0, 256*sizeof(trb_t));
    trb_set(&ring[255], ring_phys, 0, (TRB_LINK<<10)|(1u<<1), 1);

    memset(d->input_ctx, 0, 33 * c->ctx_size);
    u32 *ic = (u32*)d->input_ctx;
    ic[1] = 1 | (1u << dci);
    u32 *slot_ctx = ctx_ptr(d->input_ctx, c->ctx_size, 1);
    u32 *dev_slot = ctx_ptr(d->dev_ctx, c->ctx_size, 0);
    slot_ctx[0] = dev_slot[0]; slot_ctx[1]=dev_slot[1]; slot_ctx[2]=dev_slot[2]; slot_ctx[3]=dev_slot[3];
    u32 cur_dci = (dev_slot[0] >> 27) & 0x1F;
    if (dci > cur_dci) { slot_ctx[0] &= ~(0x1Fu<<27); slot_ctx[0] |= ((u32)dci<<27); }

    u32 *ep_ctx = ctx_ptr(d->input_ctx, c->ctx_size, dci + 1);
    u32 ep_type_val = dir_in ? 6 : 2; /* Bulk IN=6 OUT=2 */
    (void)ep_type_in;
    ep_ctx[1] = (3u<<1) | (ep_type_val<<3) | ((u32)mps<<16);
    ep_ctx[2] = (u32)(ring_phys | 1);
    ep_ctx[3] = (u32)(ring_phys >> 32);
    ep_ctx[4] = mps;

    int ci = (int)(c - g_ctrls);
    int di = (int)(d - c->devs);
    bulk_rings[ci][di][dci] = ring;
    bulk_ring_phys_s[ci][di][dci] = ring_phys;
    bulk_idx_s[ci][di][dci] = 0;
    bulk_cyc_s[ci][di][dci] = 1;
    trb_t ev;
    if (cmd_submit(c, d->input_ctx_phys, 0, (TRB_CONFIG_EP<<10) | ((u32)d->slot_id<<24), &ev) != 0) {
        print("[xhci] configure bulk ep failed\n"); return -1;
    }
    return 0;
}

int xhci_bulk_transfer(u8 slot_id, u8 dci, u64 buf_phys, u32 len, int dir_in) {
    xhci_dev_t *d = NULL;
    xhci_ctrl_t *c = find_ctrl_for_slot(slot_id, &d);
    if (!c || !d) return -1;
    int ci = (int)(c - g_ctrls);
    int di = (int)(d - c->devs);
    trb_t *ring = bulk_rings[ci][di][dci];
    if (!ring) return -1;
    ring_enqueue(ring, &bulk_idx_s[ci][di][dci], &bulk_cyc_s[ci][di][dci], buf_phys, len, (TRB_NORMAL<<10) | TRB_IOC | (dir_in?TRB_DIR_IN:0), 256);
    ring_doorbell(c, slot_id, dci);
    for (int i=0; i<32; i++) {
        trb_t ev;
        if (evt_poll(c, &ev, 500000) != 0) return -1;
        u32 type = (ev.control >> 10) & 0x3F;
        if (type == TRB_TRANSFER) {
            u8 slot = (ev.control >> 24) & 0xFF;
            u8 edci = (ev.control >> 16) & 0x1F;
            u32 cc = (ev.status >> 24) & 0xFF;
            if (slot == slot_id && edci == dci) return (cc==1||cc==13) ? 0 : -(int)cc;
        }
    }
    return -1;
}

int xhci_ctrl_transfer_simple(u8 slot_id, u8 bm, u8 req, u16 wv, u16 wi, void *data, u16 len, int dir_in) {
    xhci_dev_t *d = NULL;
    xhci_ctrl_t *c = find_ctrl_for_slot(slot_id, &d);
    if (!c || !d) return -1;
    usb_setup_pkt_t s; memset(&s,0,sizeof(s));
    s.bmRequestType=bm; s.bRequest=req; s.wValue=wv; s.wIndex=wi; s.wLength=len;
    return ctrl_xfer(c,d,&s,data,len,dir_in);
}

/* HID report handling is in usb_hid.c */

static int enumerate_device(xhci_ctrl_t *c, u8 port) {
    xhci_dev_t *d = NULL;
    for (int i=0;i<16;i++) if (!c->devs[i].active) { d=&c->devs[i]; memset(d,0,sizeof(*d)); break; }
    if (!d) { print("[xhci] no free dev slot\n"); return -1; }

    if (port_reset(c, port) != 0) return -1;
    if (xhci_address_device(c, d, port) != 0) return -1;

    u8 buf[256]; memset(buf,0,sizeof(buf));
    usb_device_desc_t *dd = (usb_device_desc_t*)buf;
    if (get_descriptor(c,d,USB_DESC_DEVICE,0,dd,18) != 0) { print("[xhci] get dev desc failed\n"); return -1; }
    u8 mps0 = dd->bMaxPacketSize0;
    if (mps0 == 0) mps0 = 8;
    /* update EP0 MPS */
    u32 *ep0 = ctx_ptr(d->input_ctx, c->ctx_size, 2); /* EP0 in input ctx not valid now; use eval ctx */
    memset(d->input_ctx, 0, 33 * c->ctx_size);
    ((u32*)d->input_ctx)[1] = (1u<<1); /* add EP0 context */
    u32 *ep0c = ctx_ptr(d->input_ctx, c->ctx_size, 2);
    u32 *dev_ep0 = ctx_ptr(d->dev_ctx, c->ctx_size, 1);
    memcpy(ep0c, dev_ep0, c->ctx_size);
    ep0c[1] = (ep0c[1] & ~(0xFFFFu<<16)) | ((u32)mps0<<16);
    trb_t ev;
    cmd_submit(c, d->input_ctx_phys, 0, (TRB_EVAL_CTX<<10) | ((u32)d->slot_id<<24), &ev);

    memset(buf,0,sizeof(buf));
    if (get_descriptor(c,d,USB_DESC_CONFIG,0,buf,9) != 0) { print("[xhci] get cfg desc failed\n"); return -1; }
    usb_config_desc_t *cd = (usb_config_desc_t*)buf;
    u16 total = cd->wTotalLength;
    if (total > sizeof(buf)) total = sizeof(buf);
    u8 cfg_val = cd->bConfigurationValue;
    if (get_descriptor(c,d,USB_DESC_CONFIG,0,buf,total) != 0) { print("[xhci] get full cfg failed\n"); return -1; }
    cd = (usb_config_desc_t*)buf;

    /* parse interfaces/endpoints */
    u8 *p = buf + cd->bLength;
    u8 *end = buf + total;
    usb_if_desc_t *kbd_if = NULL; usb_ep_desc_t *kbd_ep = NULL;
    usb_if_desc_t *ms_if = NULL; usb_ep_desc_t *ms_ep = NULL;
    usb_if_desc_t *cur_if = NULL;
    while (p < end) {
        u8 len = p[0]; u8 type = p[1];
        if (len < 2) break;
        if (type == USB_DESC_INTERFACE && len >= sizeof(usb_if_desc_t)) {
            cur_if = (usb_if_desc_t*)p;
        } else if (type == USB_DESC_ENDPOINT && len >= sizeof(usb_ep_desc_t) && cur_if) {
            usb_ep_desc_t *ep = (usb_ep_desc_t*)p;
            if ((ep->bmAttributes & 3) == 3 && (ep->bEndpointAddress & 0x80)) { /* interrupt IN */
                if (cur_if->bInterfaceClass == USB_CLASS_HID && cur_if->bInterfaceSubClass == USB_SUBCLASS_BOOT) {
                    if (cur_if->bInterfaceProtocol == USB_PROTO_KEYBOARD && !kbd_ep) { kbd_if = cur_if; kbd_ep = ep; }
                    else if (cur_if->bInterfaceProtocol == USB_PROTO_MOUSE && !ms_ep) { ms_if = cur_if; ms_ep = ep; }
                }
            }
        }
        p += len;
    }

    if (set_configuration(c,d,cfg_val) != 0) { print("[xhci] set config failed\n"); return -1; }

    if (kbd_if && kbd_ep) {
        print("[usb] HID boot keyboard on port "); printnum(port); print("\n");
        set_protocol_boot(c,d,kbd_if->bInterfaceNumber);
        set_idle(c,d,kbd_if->bInterfaceNumber);
        if (configure_ep(c,d,kbd_ep->bEndpointAddress,3,kbd_ep->wMaxPacketSize,kbd_ep->bInterval)==0) {
            d->dev_type = DEV_KBD;
        }
    } else if (ms_if && ms_ep) {
        print("[usb] HID boot mouse on port "); printnum(port); print("\n");
        set_protocol_boot(c,d,ms_if->bInterfaceNumber);
        set_idle(c,d,ms_if->bInterfaceNumber);
        if (configure_ep(c,d,ms_ep->bEndpointAddress,3,ms_ep->wMaxPacketSize,ms_ep->bInterval)==0) {
            d->dev_type = DEV_MOUSE;
        }
    } else {
        /* check for mass storage */
        usb_if_desc_t *msd_if = NULL; usb_ep_desc_t *msd_in=NULL, *msd_out=NULL;
        p = buf + cd->bLength; cur_if = NULL;
        while (p < end) {
            u8 len2=p[0], type2=p[1]; if (len2<2) break;
            if (type2==USB_DESC_INTERFACE && len2>=sizeof(usb_if_desc_t)) cur_if=(usb_if_desc_t*)p;
            else if (type2==USB_DESC_ENDPOINT && len2>=sizeof(usb_ep_desc_t) && cur_if) {
                usb_ep_desc_t *ep=(usb_ep_desc_t*)p;
                if (cur_if->bInterfaceClass==USB_CLASS_MASS_STORAGE && cur_if->bInterfaceSubClass==0x06 && cur_if->bInterfaceProtocol==0x50) {
                    msd_if = cur_if;
                    if ((ep->bmAttributes&3)==2) {
                        if (ep->bEndpointAddress&0x80) msd_in=ep; else msd_out=ep;
                    }
                }
            }
            p+=len2;
        }
        if (msd_if && msd_in && msd_out) {
            print("[usb] Mass storage on port "); printnum(port); print("\n");
            d->dev_type = DEV_MS;
#ifdef CONFIG_USB_STORAGE
            if (usb_storage_attach(d->slot_id, msd_if->bInterfaceNumber,
                                   msd_in->bEndpointAddress, msd_in->wMaxPacketSize,
                                   msd_out->bEndpointAddress, msd_out->wMaxPacketSize) == 0) {
                print("[usb] mass storage ready\n");
            } else {
                print("[usb] mass storage attach failed\n");
            }
#else
            print("[usb] mass storage support disabled\n");
#endif
        } else {
            print("[usb] device on port "); printnum(port); print(" class="); printhex(dd->bDeviceClass); print(" (unsupported)\n");
        }
    }
    return (d->dev_type != DEV_NONE) ? 1 : 0;
}

/* xhci_poll_kbd removed - unified polling in xhci_poll */

/* Simple polling approach: schedule interrupt IN TRB and poll for completion */
static u8 intr_bufs[USB_MAX_CTRL][16][8] __attribute__((aligned(64)));
static int intr_armed[USB_MAX_CTRL][16];

static void arm_intr(xhci_ctrl_t *c, int dev_idx) {
    xhci_dev_t *d = &c->devs[dev_idx];
    if (!d->active || (d->dev_type != DEV_KBD && d->dev_type != DEV_MOUSE)) return;
    u8 *buf = intr_bufs[c - g_ctrls][dev_idx];
    memset(buf, 0, 8);
    ring_enqueue(d->intr_ring, &d->intr_idx, &d->intr_cycle, (u64)buf, 8, (TRB_NORMAL<<10) | TRB_IOC | TRB_ISP, 256);
    ring_doorbell(c, d->slot_id, d->intr_dci);
    intr_armed[c - g_ctrls][dev_idx] = 1;
}

int xhci_poll(void) {
    int got = 0;
    /* State may be garbage if boot-time init never ran (or BSS was
     * stomped): clamp and validate before dereferencing rings, or a
     * wild evt_ring/evt_idx loads from a non-canonical address and
     * #GPs in tick context, misattributed to the interrupted task. */
    int nctrl = g_xhci_count;
    if (nctrl < 0) nctrl = 0;
    if (nctrl > USB_MAX_CTRL) nctrl = USB_MAX_CTRL;
    for (int ci=0; ci<nctrl; ci++) {
        xhci_ctrl_t *c = &g_ctrls[ci];
        if (!c->used || !c->evt_ring) continue;
        if (c->evt_idx >= 256) { c->evt_idx = 0; c->evt_cycle ^= 1; }
        if (!c->rt) continue;
        for (int n=0; n<32; n++) {
            trb_t *evp = &c->evt_ring[c->evt_idx];
            if (((evp->control&1)?1:0) != (c->evt_cycle?1:0)) break;
            trb_t e = *evp;
            c->evt_idx++;
            if (c->evt_idx >= 256) { c->evt_idx = 0; c->evt_cycle ^= 1; }
            volatile u8 *ir = c->rt + 0x20;
            wr64(ir + 0x18, (c->evt_ring_phys + (u64)c->evt_idx*sizeof(trb_t)) | (1u<<3));
            u32 type = (e.control >> 10) & 0x3F;
            if (type == TRB_TRANSFER) {
                u8 slot = (e.control >> 24) & 0xFF;
                u8 dci = (e.control >> 16) & 0x1F;
                u32 cc = (e.status >> 24) & 0xFF;
                for (int di=0; di<16; di++) {
                    xhci_dev_t *d = &c->devs[di];
                    if (!d->active || d->slot_id != slot || d->intr_dci != dci) continue;
                    if (cc == 1 || cc == 13) {
                        if (d->dev_type == DEV_KBD) { usb_hid_handle_kbd_report(d->prev_report, &d->has_prev, intr_bufs[ci][di]); got = 1; }
                        else if (d->dev_type == DEV_MOUSE) { usb_hid_handle_mouse_report(intr_bufs[ci][di], 8); got = 1; }
                    }
                    intr_armed[ci][di] = 0;
                    arm_intr(c, di);
                }
            }
        }
        for (int di=0; di<16; di++) {
            if (c->devs[di].active && (c->devs[di].dev_type == DEV_KBD || c->devs[di].dev_type == DEV_MOUSE) && !intr_armed[ci][di]) arm_intr(c, di);
        }
    }
    return got;
}

int xhci_init_controller(u8 bus, u8 slot, u8 func, u8 progif) {
    (void)progif;
    if (g_xhci_count >= USB_MAX_CTRL) return -1;
    xhci_ctrl_t *c = &g_ctrls[g_xhci_count];
    memset(c, 0, sizeof(*c));
    c->bus = bus; c->slot = slot; c->func = func;

    u32 bar0 = pci_read_config(bus, slot, func, 0x10);
    u32 bar1 = pci_read_config(bus, slot, func, 0x14);
    u64 mmio_phys = ((u64)(bar1) << 32) | (bar0 & ~0xFULL);
    if (mmio_phys == 0) { print("[xhci] BAR0 is zero\n"); return -1; }

    /* enable bus mastering + mmio */
    u32 cmdreg = pci_read_config(bus, slot, func, 0x04);
    cmdreg |= (1u<<1) | (1u<<2); /* MEM + BUS MASTER */
    pci_write_config(bus, slot, func, 0x04, cmdreg);

    mmio_register(mmio_phys, 0x10000);
    for (u64 off = 0; off < 0x10000; off += 4096) {
        paging_map(mmio_phys + off, mmio_phys + off, PAGE_PRESENT | PAGE_WRITABLE);
    }
    c->mmio = (volatile u8*)mmio_phys;
    u32 caplen = rd32(c->mmio + XHCI_CAPLENGTH) & 0xFF;
    c->op = c->mmio + caplen;
    u32 hcs1 = rd32(c->mmio + XHCI_HCSPARAMS1);
    c->max_slots = hcs1 & 0xFF;
    c->max_ports = (hcs1 >> 24) & 0xFF;
    u32 hcc1 = rd32(c->mmio + XHCI_HCCPARAMS1);
    c->ctx_size = (hcc1 & (1u<<2)) ? 64 : 32;
    u32 dboff = rd32(c->mmio + XHCI_DBOFF) & ~0x3u;
    u32 rtsoff = rd32(c->mmio + XHCI_RTSOFF) & ~0x1Fu;
    c->db = (volatile u32*)(c->mmio + dboff);
    c->rt = c->mmio + rtsoff;

    print("[xhci] mmio="); printhex((u32)(mmio_phys>>32)); printhex((u32)mmio_phys);
    print(" ports="); printnum(c->max_ports); print(" slots="); printnum(c->max_slots);
    print(" ctx="); printnum(c->ctx_size); print("\n");

    if (xhci_reset(c) != 0) return -1;
    if (xhci_setup_rings(c) != 0) { print("[xhci] ring setup failed\n"); return -1; }
    wr32(c->op + XHCI_CONFIG, c->max_slots);

    /* start controller */
    wr32(c->op + XHCI_USBCMD, rd32(c->op + XHCI_USBCMD) | USBCMD_RS);
    for (int i=0;i<100000;i++) { if (!(rd32(c->op + XHCI_USBSTS) & USBSTS_HCH)) break; spin(100); }
    if (rd32(c->op + XHCI_USBSTS) & USBSTS_HCH) { print("[xhci] failed to start\n"); return -1; }

    c->used = 1;
    g_xhci_count++;

    /* enumerate ports */
    int found_any = 0;
    int found_hid = 0;
    for (u8 p=1; p<=c->max_ports && p<=16; p++) {
        u32 sc = rd32(c->op + XHCI_PORTSC(p));
        if (!(sc & PORTSC_CCS)) continue;
        print("[xhci] port "); printnum(p); print(" connected\n");
        int r = enumerate_device(c, p);
        if (r > 0) { found_any = 1; }
        /* check device type */
        for (int di=0; di<16; di++) if (c->devs[di].active && (c->devs[di].dev_type==DEV_KBD||c->devs[di].dev_type==DEV_MOUSE)) found_hid=1;
        for (int di=0; di<16; di++) if (c->devs[di].active && c->devs[di].dev_type==DEV_MS) found_any=1;
    }
    if (found_any) {
        if (found_hid) print("[xhci] USB HID ready\n");
        print("USBSMOKE PASS\n");
    } else {
        print("USBSMOKE FAIL no-device\n");
    }
    return 0;
}

#else
#include "xhci.h"
int xhci_init_controller(u8 b,u8 s,u8 f,u8 p){(void)b;(void)s;(void)f;(void)p;return -1;}
int xhci_poll(void){return 0;}
#endif
