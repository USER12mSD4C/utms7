#include "kchan.h"
#include "memory.h"
#include "syscall.h"
#include "../../include/string.h"

/*
 * Kernel channels: small bidirectional message queues.  This is intentionally
 * minimal - enough to move protocol boundaries (ioctl-like request/response)
 * out of monolithic syscall handlers later.  It is not a full capability
 * system; handles are process-local fds and ownership follows normal fd rules.
 */

static kchan_endpoint_t *kchan_ep_alloc(void) {
    kchan_endpoint_t *ep = (kchan_endpoint_t *)kmalloc(sizeof(kchan_endpoint_t));
    if (!ep) return NULL;
    memset(ep, 0, sizeof(*ep));
    ep->refcount = 1;
    return ep;
}

static void kchan_ep_release(kchan_endpoint_t *ep) {
    if (!ep) return;
    ep->refcount--;
    if (ep->refcount > 0) return;
    /* Detach peer so the other side sees closure. */
    if (ep->peer) {
        ep->peer->peer = NULL;
        sched_wakeup(ep->peer);
        sched_wakeup(ep);
        ep->peer = NULL;
    }
    kfree(ep);
}

int kchan_can_read(kchan_endpoint_t *ep) {
    if (!ep) return 0;
    if (ep->count > 0) return 1;
    if (ep->closed) return 1;
    if (!ep->peer || ep->peer->closed) return 1;
    return 0;
}

int kchan_can_write(kchan_endpoint_t *ep) {
    if (!ep) return 0;
    if (ep->closed) return 0;
    if (!ep->peer || ep->peer->closed) return 0;
    if (ep->peer->count < KCHAN_RING_SLOTS) return 1;
    return 0;
}

int kchan_create_pair(int fds_out[2]) {
    process_t *p = sched_current();
    if (!p || !fds_out) return -1;

    int fd0 = -1, fd1 = -1;
    for (int i = 3; i < VFS_MAX_FDS; i++) {
        if (!p->fds[i].used) {
            if (fd0 < 0) fd0 = i;
            else if (fd1 < 0) { fd1 = i; break; }
        }
    }
    if (fd0 < 0 || fd1 < 0) return -24;

    kchan_endpoint_t *a = kchan_ep_alloc();
    kchan_endpoint_t *b = kchan_ep_alloc();
    if (!a || !b) {
        if (a) kfree(a);
        if (b) kfree(b);
        return -12;
    }
    a->peer = b;
    b->peer = a;

    p->fds[fd0].used = 1;
    p->fds[fd0].type = FD_TYPE_KCHAN;
    p->fds[fd0].data.vnode = (vfs_node_t *)a;
    p->fds[fd0].pos = 0;
    p->fds[fd0].flags = 0;

    p->fds[fd1].used = 1;
    p->fds[fd1].type = FD_TYPE_KCHAN;
    p->fds[fd1].data.vnode = (vfs_node_t *)b;
    p->fds[fd1].pos = 0;
    p->fds[fd1].flags = 0;

    fds_out[0] = fd0;
    fds_out[1] = fd1;
    return 0;
}

int kchan_send(int fd, const void *ubuf, u32 len) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= VFS_MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_KCHAN) return -25;
    if (len > KCHAN_MSG_MAX) return -22;
    kchan_endpoint_t *ep = (kchan_endpoint_t *)p->fds[fd].data.vnode;
    if (!ep || ep->closed) return -32; /* EPIPE-ish */
    kchan_endpoint_t *peer = ep->peer;
    if (!peer || peer->closed) return -32;

    for (;;) {
        if (ep->closed || !ep->peer || ep->peer->closed) return -32;
        peer = ep->peer;
        if (peer->count < KCHAN_RING_SLOTS) break;
        sched_block_on(peer);
    }

    kchan_msg_t *m = &peer->ring[peer->tail];
    m->len = (u16)len;
    if (len > 0) {
        if (copy_from_user(m->data, ubuf, len) != 0) return -14;
    }
    peer->tail = (peer->tail + 1) % KCHAN_RING_SLOTS;
    peer->count++;
    sched_wakeup(peer);
    return (int)len;
}

int kchan_recv(int fd, void *ubuf, u32 len) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= VFS_MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_KCHAN) return -25;
    kchan_endpoint_t *ep = (kchan_endpoint_t *)p->fds[fd].data.vnode;
    if (!ep) return -9;

    for (;;) {
        if (ep->count > 0) break;
        if (ep->closed) return 0;
        if (!ep->peer || ep->peer->closed) return 0;
        sched_block_on(ep);
    }

    kchan_msg_t *m = &ep->ring[ep->head];
    u32 n = m->len;
    if (n > len) n = len;
    if (n > 0) {
        if (copy_to_user(ubuf, m->data, n) != 0) return -14;
    }
    ep->head = (ep->head + 1) % KCHAN_RING_SLOTS;
    ep->count--;
    sched_wakeup(ep);
    return (int)m->len; /* return actual message size; caller may truncate */
}

int kchan_close_fd(process_t *p, int fd) {
    if (!p || fd < 0 || fd >= VFS_MAX_FDS || !p->fds[fd].used) return -9;
    if (p->fds[fd].type != FD_TYPE_KCHAN) return -25;
    kchan_endpoint_t *ep = (kchan_endpoint_t *)p->fds[fd].data.vnode;
    p->fds[fd].used = 0;
    p->fds[fd].type = 0;
    p->fds[fd].data.vnode = NULL;
    p->fds[fd].pos = 0;
    p->fds[fd].flags = 0;
    if (ep) {
        ep->closed = 1;
        sched_wakeup(ep);
        if (ep->peer) sched_wakeup(ep->peer);
        kchan_ep_release(ep);
    }
    return 0;
}

int kchan_poll_fd(process_t *p, int fd, short events, short *revents) {
    if (!p || fd < 0 || fd >= VFS_MAX_FDS || !p->fds[fd].used) return 0;
    if (p->fds[fd].type != FD_TYPE_KCHAN) return 0;
    kchan_endpoint_t *ep = (kchan_endpoint_t *)p->fds[fd].data.vnode;
    if (!ep) return 0;
    short re = 0;
    if ((events & 1) && kchan_can_read(ep)) re |= 1;  /* POLLIN */
    if ((events & 4) && kchan_can_write(ep)) re |= 4; /* POLLOUT */
    if (!ep->peer || ep->peer->closed) re |= 0x10;     /* POLLHUP */
    if (revents) *revents = re;
    return re ? 1 : 0;
}
