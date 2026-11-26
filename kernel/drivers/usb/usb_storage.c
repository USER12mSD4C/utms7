#include "../../../include/types.h"
#include "../../../include/config.h"

#ifdef CONFIG_USB_STORAGE

#include "../../../include/print.h"
extern void print_char(char c);
#include "../../../include/string.h"
#include "../../core/memory.h"
#include "../../arch/x86_64/paging.h"
#include "usb_internal.h"
#include "xhci.h"

/* Minimal USB Mass Storage - Bulk Only Transport / SCSI.
 * Supports bulk IN/OUT endpoints, CBW/CSW, TEST UNIT READY, READ CAPACITY(10),
 * READ(10), WRITE(10). Designed for QEMU usb-storage and simple flash devices.
 */

#define USBST_MAX 4
#define USBST_CBW_SIG 0x43425355u /* USBC */
#define USBST_CSW_SIG 0x53425355u /* USBS */
#define SCSI_TEST_UNIT_READY 0x00
#define SCSI_READ_CAPACITY10 0x25
#define SCSI_READ10          0x28
#define SCSI_WRITE10         0x2A

typedef struct {
    int used;
    u8 slot_id;
    u8 bulk_in_ep;
    u8 bulk_out_ep;
    u8 bulk_in_dci;
    u8 bulk_out_dci;
    u16 bulk_in_mps;
    u16 bulk_out_mps;
    u8 iface;
    u32 tag;
    u32 block_size;
    u32 block_count;
    u64 capacity_sectors;
} usbst_dev_t;

static usbst_dev_t g_usbst[USBST_MAX];
static int g_usbst_count = 0;
extern int usb_storage_register_disk(u64 idx, u64 sec, u64 model);

typedef struct { u32 sig; u32 tag; u32 data_len; u8 flags; u8 lun; u8 cb_len; u8 cb[16]; } __attribute__((packed)) cbw_t;
typedef struct { u32 sig; u32 tag; u32 residue; u8 status; } __attribute__((packed)) csw_t;

/* xHCI transfer helpers exposed from xhci.c */
extern int xhci_bulk_transfer(u8 slot_id, u8 dci, u64 buf_phys, u32 len, int dir_in);
extern int xhci_ctrl_transfer_simple(u8 slot_id, u8 bm, u8 req, u16 wv, u16 wi, void *data, u16 len, int dir_in);
extern int xhci_configure_bulk_ep(u8 slot_id, u8 ep_addr, u16 mps, u8 ep_type_in);

static int usbst_reset(u8 slot) {
    /* Bulk-Only Mass Storage Reset: bmRequestType=0x21, bRequest=0xFF, wValue=0, wIndex=iface */
    for (int i=0;i<g_usbst_count;i++) if (g_usbst[i].used && g_usbst[i].slot_id==slot)
        return xhci_ctrl_transfer_simple(slot, 0x21, 0xFF, 0, g_usbst[i].iface, 0, 0, 0);
    return -1;
}

static int usbst_xfer(usbst_dev_t *d, u8 *cb, u8 cb_len, void *data, u32 data_len, int dir_in) {
    cbw_t *cbw = (cbw_t*)kmalloc_aligned(64, 64);
    csw_t *csw = (csw_t*)kmalloc_aligned(64, 64);
    if (!cbw || !csw) return -1;
    memset(cbw, 0, sizeof(*cbw)); memset(csw, 0, sizeof(*csw));
    cbw->sig = USBST_CBW_SIG;
    cbw->tag = ++d->tag;
    cbw->data_len = data_len;
    cbw->flags = dir_in ? 0x80 : 0x00;
    cbw->lun = 0;
    cbw->cb_len = cb_len;
    memcpy(cbw->cb, cb, cb_len);

    int r = xhci_bulk_transfer(d->slot_id, d->bulk_out_dci, (u64)cbw, 31, 0);
    if (r != 0) { usbst_reset(d->slot_id); return -1; }
    if (data_len && data) {
        r = xhci_bulk_transfer(d->slot_id, dir_in ? d->bulk_in_dci : d->bulk_out_dci, (u64)data, data_len, dir_in);
        if (r != 0) { usbst_reset(d->slot_id); return -1; }
    }
    r = xhci_bulk_transfer(d->slot_id, d->bulk_in_dci, (u64)csw, 13, 1);
    if (r != 0) { usbst_reset(d->slot_id); return -1; }
    if (csw->sig != USBST_CSW_SIG || csw->tag != cbw->tag || csw->status != 0) return -1;
    return 0;
}

static int scsi_test_unit_ready(usbst_dev_t *d) {
    u8 cb[16]; memset(cb,0,sizeof(cb)); cb[0]=SCSI_TEST_UNIT_READY;
    return usbst_xfer(d, cb, 6, 0, 0, 1);
}

static int scsi_read_capacity(usbst_dev_t *d) {
    u8 cb[16]; memset(cb,0,sizeof(cb)); cb[0]=SCSI_READ_CAPACITY10;
    u8 *buf = (u8*)kmalloc_aligned(64,64);
    if (!buf) return -1;
    memset(buf,0,64);
    int r = usbst_xfer(d, cb, 10, buf, 8, 1);
    if (r != 0) return -1;
    u32 last_lba = ((u32)buf[0]<<24)|((u32)buf[1]<<16)|((u32)buf[2]<<8)|buf[3];
    u32 blk = ((u32)buf[4]<<24)|((u32)buf[5]<<16)|((u32)buf[6]<<8)|buf[7];
    if (blk == 0) blk = 512;
    d->block_size = blk;
    d->block_count = last_lba + 1;
    d->capacity_sectors = ((u64)d->block_count * blk) / 512;
    return 0;
}

int usb_storage_read(u64 idx, u32 lba, u32 count, u64 buf) {
    if (idx >= USBST_MAX) return -1;
    usbst_dev_t *d = &g_usbst[idx];
    if (!d->used) return -1;
    u8 *bounce = (u8*)kmalloc_aligned((u64)count*512, 64);
    if (!bounce) return -1;
    u32 done = 0;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 16) chunk = 16; /* keep transfers small/simple */
        u8 cb[16]; memset(cb,0,sizeof(cb)); cb[0]=SCSI_READ10;
        u32 l = lba + done;
        cb[2]=(l>>24)&0xFF; cb[3]=(l>>16)&0xFF; cb[4]=(l>>8)&0xFF; cb[5]=l&0xFF;
        cb[7]=(chunk>>8)&0xFF; cb[8]=chunk&0xFF;
        if (usbst_xfer(d, cb, 10, bounce + (u64)done*512, chunk*512, 1) != 0) return -1;
        done += chunk;
    }
    memcpy((void*)buf, bounce, (u64)count*512);
    return 0;
}

int usb_storage_write(u64 idx, u32 lba, u32 count, u64 buf) {
    if (idx >= USBST_MAX) return -1;
    usbst_dev_t *d = &g_usbst[idx];
    if (!d->used) return -1;
    u8 *bounce = (u8*)kmalloc_aligned((u64)count*512, 64);
    if (!bounce) return -1;
    memcpy(bounce, (void*)buf, (u64)count*512);
    u32 done = 0;
    while (done < count) {
        u32 chunk = count - done;
        if (chunk > 16) chunk = 16;
        u8 cb[16]; memset(cb,0,sizeof(cb)); cb[0]=SCSI_WRITE10;
        u32 l = lba + done;
        cb[2]=(l>>24)&0xFF; cb[3]=(l>>16)&0xFF; cb[4]=(l>>8)&0xFF; cb[5]=l&0xFF;
        cb[7]=(chunk>>8)&0xFF; cb[8]=chunk&0xFF;
        if (usbst_xfer(d, cb, 10, bounce + (u64)done*512, chunk*512, 0) != 0) return -1;
        done += chunk;
    }
    return 0;
}

int usb_storage_attach(u8 slot_id, u8 iface, u8 ep_in, u16 mps_in, u8 ep_out, u16 mps_out) {
    if (g_usbst_count >= USBST_MAX) return -1;
    usbst_dev_t *d = &g_usbst[g_usbst_count];
    memset(d, 0, sizeof(*d));
    d->used = 1;
    d->slot_id = slot_id;
    d->iface = iface;
    d->bulk_in_ep = ep_in; d->bulk_in_mps = mps_in;
    d->bulk_out_ep = ep_out; d->bulk_out_mps = mps_out;
    d->bulk_in_dci = (ep_in & 0xF) * 2 + 1;
    d->bulk_out_dci = (ep_out & 0xF) * 2;
    if (xhci_configure_bulk_ep(slot_id, ep_in, mps_in, 1) != 0) { print("[usb-ms] in ep fail\n"); d->used=0; return -1; }
    if (xhci_configure_bulk_ep(slot_id, ep_out, mps_out, 0) != 0) { print("[usb-ms] out ep fail\n"); d->used=0; return -1; }

    for (int i=0;i<3;i++) {
        if (scsi_test_unit_ready(d) == 0) break;
        usbst_reset(slot_id);
    }
    if (scsi_read_capacity(d) != 0) { print("[usb-ms] READ CAPACITY failed\n"); d->used=0; return -1; }

    char model[41]; memset(model,0,sizeof(model));
    const char *name = "USB Mass Storage";
    for (int i=0;i<40 && name[i];i++) model[i]=name[i];
    int disk_idx = usb_storage_register_disk((u64)g_usbst_count, d->capacity_sectors, (u64)model);
    if (disk_idx < 0) { print("[usb-ms] no disk slot\n"); d->used=0; return -1; }
    print("[usb-ms] attached slot="); printnum(slot_id); print(" sectors="); printnum((u32)d->capacity_sectors);
    print(" as sd"); print_char('a'+disk_idx); print("\n");
    /* simple read smoke */
    u8 *probe = (u8*)kmalloc_aligned(512,64);
    if (probe) {
        memset(probe, 0, 512);
        if (usb_storage_read((u64)g_usbst_count, 0, 1, (u64)probe) == 0) {
            print("USBSTORSMOKE PASS\n");
        } else {
            print("USBSTORSMOKE FAIL read\n");
        }
    }
    g_usbst_count++;
    return 0;
}

#else

int usb_storage_read(u64 idx, u32 lba, u32 count, u64 buf) { (void)idx;(void)lba;(void)count;(void)buf; return -1; }
int usb_storage_write(u64 idx, u32 lba, u32 count, u64 buf) { (void)idx;(void)lba;(void)count;(void)buf; return -1; }
int usb_storage_attach(u8 slot_id, u8 iface, u8 ep_in, u16 mps_in, u8 ep_out, u16 mps_out) { (void)slot_id;(void)iface;(void)ep_in;(void)mps_in;(void)ep_out;(void)mps_out; return -1; }

#endif
