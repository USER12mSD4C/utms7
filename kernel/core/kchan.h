#ifndef KCHAN_H
#define KCHAN_H

#include "../include/types.h"
#include "sched.h"

/*
 * Minimal kernel channel primitive - groundwork for userspace service
 * extraction (first target: DRM).  A channel is a bidirectional pair of
 * endpoints; each endpoint is referenced by a process fd (FD_TYPE_KCHAN).
 *
 * Messages are small, fixed-max-size records copied between kernel buffers.
 * Large data stays in shared memory/file descriptors until a dedicated
 * capability/SHM object is added.
 */

#define KCHAN_MSG_MAX    256
#define KCHAN_RING_SLOTS 16

typedef struct {
    u16 len;
    u8  data[KCHAN_MSG_MAX];
} kchan_msg_t;

typedef struct kchan_endpoint {
    int refcount;
    int closed;
    struct kchan_endpoint *peer;
    kchan_msg_t ring[KCHAN_RING_SLOTS];
    u32 head;
    u32 tail;
    u32 count;
} kchan_endpoint_t;

int kchan_create_pair(int fds[2]);
int kchan_send(int fd, const void *buf, u32 len);
int kchan_recv(int fd, void *buf, u32 len);
int kchan_close_fd(process_t *p, int fd);
int kchan_poll_fd(process_t *p, int fd, short events, short *revents);
int kchan_can_read(kchan_endpoint_t *ep);
int kchan_can_write(kchan_endpoint_t *ep);

#endif
