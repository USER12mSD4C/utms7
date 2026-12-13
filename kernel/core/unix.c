#include "unix.h"

/* Same value as O_NONBLOCK in syscall.c: honor non-blocking fds. */
#define UNIX_O_NONBLOCK 0x800
#include "sched.h"
#include "memory.h"
#include "vfs.h"
#include "../../include/string.h"

#define MAX_UNIX_SOCKETS 64

/* A signal that is neither blocked nor ignored interrupts a blocking
 * socket call with EINTR (-4); syscall_handler_c then delivers it (or
 * exits the process if it has no handler), exactly as after any other
 * syscall.  Without this check a blocked recv/accept/send loop never
 * notices the signal and the process hangs (or is killed late). */
static int unix_signal_pending(process_t *p) {
    int sig = p ? p->pending_signal : 0;
    if (sig <= 0 || sig >= 64) return 0;
    if (p->sig_mask & (1ULL << (sig - 1))) return 0;
    if (sig < 32 && p->sig_disp[sig] == 1) return 0; /* SIG_IGN */
    if (p->sig_flags[sig] & 0x10000000ULL) return 0; /* SA_RESTART */
    return 1;
}

static unix_socket_t sockets[MAX_UNIX_SOCKETS];
static int next_socket_id = 1;

int unix_init(void) {
    memset(sockets, 0, sizeof(sockets));
    return 0;
}

static unix_socket_t *find_socket_by_path(const char *path, int abstract) {
    for (int i = 0; i < MAX_UNIX_SOCKETS; i++) {
        if (sockets[i].id != 0 && !sockets[i].closed && sockets[i].path[0] != '\0'
            && sockets[i].abstract == abstract) {
            if (strcmp(sockets[i].path, path) == 0) return &sockets[i];
        }
    }
    return NULL;
}

static unix_socket_t *alloc_socket(void) {
    for (int i = 0; i < MAX_UNIX_SOCKETS; i++) {
        if (sockets[i].id == 0) {
            memset(&sockets[i], 0, sizeof(unix_socket_t));
            sockets[i].id = next_socket_id++;
            sockets[i].refs = 1;
            return &sockets[i];
        }
    }
    return NULL;
}

int unix_socket_create_flags(int flags) {
    unix_socket_t *sock = alloc_socket();
    if (!sock) return -1;

    process_t *p = sched_current();
    if (!p) { sock->id = 0; return -1; }

    int fd = -1;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!p->fds[i].used) { fd = i; break; }
    }
    if (fd == -1) { sock->id = 0; return -1; }

    p->fds[fd].used = 1;
    p->fds[fd].type = FD_TYPE_UNIX;
    /* O_RDWR plus any SOCK_NONBLOCK/SOCK_CLOEXEC requested via socket type. */
    p->fds[fd].flags = 2 | (flags & (UNIX_SOCK_NONBLOCK | UNIX_SOCK_CLOEXEC));
    p->fds[fd].data.unix_sock = sock;
    sock->owner_pid = p->pid;
    sock->peer_pid = 0;
    sock->sock_type = (flags & 0xf) ? (flags & 0xf) : 1;
    return fd;
}

int unix_socket_create(void) {
    return unix_socket_create_flags(0);
}

int unix_bind(int fd, const char *path) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    /* Abstract addresses ("\0name") live in their own namespace on Linux,
     * distinct from filesystem paths: Xorg binds BOTH "@/tmp/.X11-unix/X0"
     * and "/tmp/.X11-unix/X0" at startup. Storing the stripped abstract
     * name without the namespace flag made the FS bind fail as a duplicate
     * ("failed to bind listener"). Store the stripped name plus the flag;
     * duplicate checks only apply within the same namespace. */
    int abstract = (path[0] == '\0');
    if (abstract) path = path + 1;

    if (find_socket_by_path(path, abstract)) return -1;

    sock->abstract = abstract;
    strncpy(sock->path, path, UNIX_MAX_PATH - 1);
    sock->path[UNIX_MAX_PATH - 1] = '\0';
    /* Materialize the socket path in the VFS so chmod/stat/connect can see
     * it, like Linux's socket inode.  The node is removed when the socket
     * closes.  Abstract sockets have no filesystem node on Linux. */
    if (!abstract) {
        vfs_node_t* node = vfs_open(path, 1|64, 0777); /* O_WRONLY|O_CREAT */
        if (node) vfs_close(node);
    }
    return 0;
}

int unix_listen(int fd, int backlog) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;
    /* Linux allows listen() on abstract sockets too; do not reject by
     * path. (Abstract binds store the stripped name since the xd48 fix,
     * but an unbound socket must fail listen for the right reason: it is
     * simply not bound yet, which the listening flag alone represents.) */

    sock->listening = 1;
    sock->backlog_count = 0;
    sock->backlog_head = 0;
    sock->backlog_tail = 0;
    return 0;
}

int unix_accept_flags(int fd, int flags) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->listening) return -1;

    while (sock->backlog_count == 0) {
        if (sock->closed) return -1;
        if (unix_signal_pending(p)) return -4; /* EINTR */
        if ((p->fds[fd].flags & UNIX_O_NONBLOCK) || (flags & UNIX_SOCK_NONBLOCK)) return -11; /* EAGAIN */
        /* Bounded sleep: the block/wakeup handoff can race with the
         * sender, but the timer always wakes us to re-check. */
        sched_sleep(1);
    }

    unix_socket_t *new_sock = sock->backlog[sock->backlog_head];
    sock->backlog_head = (sock->backlog_head + 1) % 16;
    sock->backlog_count--;

    int new_fd = -1;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!p->fds[i].used) { new_fd = i; break; }
    }
    if (new_fd == -1) {
        new_sock->closed = 1;
        if (new_sock->peer) { new_sock->peer->peer = NULL; new_sock->peer = NULL; }
        new_sock->id = 0;   /* recycle slot */
        return -1;
    }

    new_sock->owner_pid = p->pid;   /* accepting process owns the server side */
    p->fds[new_fd].used = 1;
    p->fds[new_fd].type = FD_TYPE_UNIX;
    /* O_RDWR plus accept4() SOCK_NONBLOCK/SOCK_CLOEXEC for the new fd. */
    p->fds[new_fd].flags = 2 | (flags & (UNIX_SOCK_NONBLOCK | UNIX_SOCK_CLOEXEC));
    p->fds[new_fd].data.unix_sock = new_sock;

    return new_fd;
}

int unix_accept(int fd) {
    return unix_accept_flags(fd, 0);
}

int unix_connect(int fd, const char *path) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    /* Match within the address's own namespace first (Linux semantics:
     * abstract and filesystem names are distinct). Fall back to the other
     * namespace so clients still reach a server that bound only one kind
     * (e.g. libX11 trying "@/tmp/.X11-unix/X0" against an FS-only server). */
    int abstract = (path[0] == '\0');
    if (abstract) path = path + 1;
    unix_socket_t *server = find_socket_by_path(path, abstract);
    if (!server) server = find_socket_by_path(path, !abstract);
    if (!server || !server->listening) return -1;
    if (server->backlog_count >= 16) return -1;

    /* Linux semantics: connect completes as soon as the connection is
     * queued; accept later hands out the server-side socket.  Create the
     * server side now so data written before accept is buffered. */
    unix_socket_t *new_sock = alloc_socket();
    if (!new_sock) return -1;
    new_sock->connected = 1;
    new_sock->peer = sock;
    sock->peer = new_sock;
    sock->connected = 1;
    /* Remember the server address on the client side for getpeername();
     * the accepted socket's peer is the (unnamed) client. */
    strncpy(sock->peer_path, server->path, UNIX_MAX_PATH - 1);
    sock->peer_path[UNIX_MAX_PATH - 1] = '\0';
    new_sock->owner_pid = server->owner_pid;
    new_sock->peer_pid = sock->owner_pid;
    sock->peer_pid = server->owner_pid;
    if (!new_sock->sock_type) new_sock->sock_type = sock->sock_type ? sock->sock_type : 1;

    server->backlog[server->backlog_tail] = new_sock;
    server->backlog_tail = (server->backlog_tail + 1) % 16;
    server->backlog_count++;

    sched_wakeup(server);
    return 0;
}

int unix_send_flags(int fd, const void *buf, int len, int flags) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->connected) return -1;

    unix_socket_t *peer = sock->peer;
    if (!peer || peer->closed) return -1;
    if (sock->shut_wr || peer->shut_rd) return -32; /* EPIPE */

    int written = 0;
    const u8 *data = (const u8 *)buf;

    while (written < len) {
        while (peer->write_len >= UNIX_BUF_SIZE) {
            if (peer->closed || sock->closed || sock->peer != peer) return written > 0 ? written : -32; /* EPIPE: peer detached */
            if (peer->shut_rd) return written > 0 ? written : -32; /* EPIPE */
            if (unix_signal_pending(p)) return written > 0 ? written : -4; /* EINTR */
            if ((p->fds[fd].flags & UNIX_O_NONBLOCK) || (flags & UNIX_MSG_DONTWAIT)) return written > 0 ? written : -11;
            sched_sleep(1);
        }

        int space = UNIX_BUF_SIZE - peer->write_len;
        int to_copy = len - written;
        if (to_copy > space) to_copy = space;

        for (int i = 0; i < to_copy; i++) {
            int idx = (peer->write_pos + peer->write_len + i) % UNIX_BUF_SIZE;
            peer->write_buf[idx] = data[written + i];
        }
        peer->write_len += to_copy;
        peer->write_seq++;
        written += to_copy;

        sched_wakeup(peer);
    }

    return written;
}

int unix_send(int fd, const void *buf, int len) {
    return unix_send_flags(fd, buf, len, 0);
}

int unix_recv_flags(int fd, void *buf, int len, int flags) {    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    if (len <= 0) return 0;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    /* MSG_DONTWAIT must make a would-block recv fail with EAGAIN instead
     * of sleeping: libwayland's wl_connection_read() drains the socket
     * with recvmsg(MSG_DONTWAIT) until it sees EAGAIN, and blocking there
     * hangs every real Wayland client after the first batch. */
    int nonblock = (p->fds[fd].flags & UNIX_O_NONBLOCK) || (flags & UNIX_MSG_DONTWAIT);
    int peek = (flags & UNIX_MSG_PEEK) != 0;

    if (sock->shut_rd) return 0; /* EOF: we shut down our read side */
    while (sock->write_len == 0) {
        /* EOF conditions: own close, peer detached by its close
         * (unix_close nulls ->peer before recycling the slot), or peer
         * closed/shutdown-write. Without !peer, a detached peer makes
         * recv spin forever (reconnect-cycle wedge in wlcomp). */
        if (sock->closed || !sock->peer || sock->peer->closed || sock->peer->shut_wr) return 0;
        if (unix_signal_pending(p)) return -4; /* EINTR */
        if (nonblock) return -11; /* EAGAIN */
        sched_sleep(1);
    }

    int read_count = 0;
    u8 *data = (u8 *)buf;

    while (read_count < len && read_count < sock->write_len) {
        int idx = (sock->write_pos + read_count) % UNIX_BUF_SIZE;
        data[read_count] = sock->write_buf[idx];
        read_count++;
    }
    if (!peek) {
        sock->write_pos = (sock->write_pos + read_count) % UNIX_BUF_SIZE;
        sock->write_len -= read_count;
        if (sock->peer && sock->write_len < UNIX_BUF_SIZE) {
            sched_wakeup(sock->peer);
        }
    }

    return read_count;
}

int unix_recv(int fd, void *buf, int len) {
    return unix_recv_flags(fd, buf, len, 0);
}

/* SCM_RIGHTS: queue fds with the data. The queue owns one reference per fd
 * entry; the receiver takes ownership when it installs them. */
int unix_send_fds_flags(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds, int flags) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->connected || !sock->peer) return -1;
    unix_socket_t *peer = sock->peer;
    if (peer->closed) return -1;

    int slot = -1;
    if (nfds > 0) {
        if (nfds > UNIX_MAX_FDS_PER_MSG) return -22;
        if (peer->fd_msg_count >= UNIX_MAX_FD_MSGS) return -11; /* EAGAIN-ish */
        slot = (peer->fd_msg_head + peer->fd_msg_count) % UNIX_MAX_FD_MSGS;
        peer->fd_msgs[slot].nfds = nfds;
        for (int i = 0; i < nfds; i++) peer->fd_msgs[slot].fds[i] = fds[i];
        peer->fd_msg_count++;
        sched_wakeup(peer);
    }

    int res = unix_send_flags(fd, buf, len, flags);
    if (res < 0 && slot >= 0) {
        /* roll back the queued fds if the data could not be sent */
        peer->fd_msgs[slot].nfds = 0;
        peer->fd_msg_count--;
    }
    return res;
}

int unix_send_fds(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds) {
    return unix_send_fds_flags(fd, buf, len, fds, nfds, 0);
}

int unix_recv_fds_flags(int fd, void *buf, int len, fd_entry_t *fds, int *nfds, int flags) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return -1;
    if (nfds) *nfds = 0;

    int res = unix_recv_flags(fd, buf, len, flags);
    /* PEEK must not consume queued SCM_RIGHTS either. */
    if (res >= 0 && !(flags & UNIX_MSG_PEEK) && sock->fd_msg_count > 0 && fds && nfds) {
        unix_fd_msg_t *m = &sock->fd_msgs[sock->fd_msg_head];
        sock->fd_msg_head = (sock->fd_msg_head + 1) % UNIX_MAX_FD_MSGS;
        sock->fd_msg_count--;
        *nfds = m->nfds;
        for (int i = 0; i < m->nfds; i++) fds[i] = m->fds[i];
        m->nfds = 0;
    }
    return res;
}

int unix_recv_fds(int fd, void *buf, int len, fd_entry_t *fds, int *nfds) {
    return unix_recv_fds_flags(fd, buf, len, fds, nfds, 0);
}

int unix_socketpair_flags(int fds[2], int flags) {
    process_t *p = sched_current();
    if (!p) return -1;
    unix_socket_t *a = alloc_socket();
    unix_socket_t *b = alloc_socket();
    if (!a || !b) { if(a) a->id=0; if(b) b->id=0; return -1; }
    a->connected = 1; b->connected = 1;
    a->peer = b; b->peer = a;
    int fd0=-1, fd1=-1;
    for (int i=0;i<MAX_FDS;i++) if(!p->fds[i].used){ if(fd0<0) fd0=i; else { fd1=i; break; } }
    if (fd0<0 || fd1<0) { a->id=0; b->id=0; return -1; }
    /* Set flags explicitly: reusing a stale fd slot must not leak the
     * previous occupant's O_NONBLOCK/O_CLOEXEC into the new socket. */
    int fl = 2 | (flags & (UNIX_SOCK_NONBLOCK | UNIX_SOCK_CLOEXEC));
    p->fds[fd0].used=1; p->fds[fd0].type=FD_TYPE_UNIX; p->fds[fd0].flags=fl; p->fds[fd0].pos=0; p->fds[fd0].data.unix_sock=a;
    p->fds[fd1].used=1; p->fds[fd1].type=FD_TYPE_UNIX; p->fds[fd1].flags=fl; p->fds[fd1].pos=0; p->fds[fd1].data.unix_sock=b;
    a->owner_pid = p->pid; a->peer_pid = p->pid; a->sock_type = (flags & 0xf) ? (flags & 0xf) : 1;
    b->owner_pid = p->pid; b->peer_pid = p->pid; b->sock_type = a->sock_type;
    fds[0]=fd0; fds[1]=fd1;
    return 0;
}

int unix_socketpair(int fds[2]) {
    return unix_socketpair_flags(fds, 0);
}

int unix_sock_name(int fd, char *out, int peer) {
    process_t *p = sched_current();
    if (!p || !out || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return -1;
    const char *src = peer ? sock->peer_path : sock->path;
    /* Abstract addresses keep a leading NUL in storage; report the name
     * after it (filesystem paths, the X11/Wayland case, are unaffected). */
    if (src[0] == '\0' && src[1] != '\0') src++;
    int len = 0;
    while (src[len] && len < UNIX_MAX_PATH - 1) { out[len] = src[len]; len++; }
    out[len] = '\0';
    return len;
}

int unix_shutdown(int fd, int how) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;
    if (how < 0 || how > 2) return -22; /* EINVAL */
    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->connected) return -1;
    if (how == 0 || how == 2) sock->shut_rd = 1;
    if (how == 1 || how == 2) sock->shut_wr = 1;
    /* Wake the peer so its blocked recv sees EOF (WR) or its blocked
     * send fails with EPIPE (RD), and wake ourselves likewise. */
    sched_wakeup(sock);
    if (sock->peer) sched_wakeup(sock->peer);
    return 0;
}

short unix_poll_fd(int fd, short events) {
    process_t *p = sched_current();
    short re = 0;
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return 0;
    if (p->fds[fd].type != FD_TYPE_UNIX) return 0;
    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return 0;
    if ((events & 1) && !sock->shut_rd) {
        if (sock->listening) { if (sock->backlog_count > 0) re |= 1; }
        else if (sock->write_len > 0) re |= 1;             /* buffered data */
        else if (!sock->peer || sock->peer->closed || sock->peer->shut_wr) re |= 1|16; /* EOF: POLLIN|POLLHUP (Linux stream-socket semantics) */
    }
    if ((events & 4) && !sock->listening && !sock->closed && !sock->shut_wr &&
        !(sock->peer && sock->peer->shut_rd)) re |= 4;
    return re;
}

int unix_close(int fd) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return -1;

    sock->refs--;
    if (sock->refs > 0) {
        /* Another process/fd still holds this socket. */
        p->fds[fd].used = 0;
        p->fds[fd].data.unix_sock = NULL;
        return 0;
    }

    sock->closed = 1;
    if (sock->path[0] != '\0') { vfs_unlink(sock->path); sock->path[0] = '\0'; }
    sched_wakeup(sock);

    if (sock->peer) {
        sock->peer->peer = NULL;
        sched_wakeup(sock->peer);
        sock->peer = NULL;
    }

    /* Closing a listener drops its pending connections: detach each queued
     * socket from its client peer and recycle its slot. */
    if (sock->listening) {
        while (sock->backlog_count > 0) {
            unix_socket_t *ns = sock->backlog[sock->backlog_head];
            sock->backlog_head = (sock->backlog_head + 1) % 16;
            sock->backlog_count--;
            if (ns) {
                if (ns->peer) { ns->peer->peer = NULL; sched_wakeup(ns->peer); ns->peer = NULL; }
                ns->closed = 1;
                ns->id = 0;   /* recycle slot */
            }
        }
    }
    /* Remove this socket from any listener's backlog ring so its slot can
     * be recycled without leaving a dangling pointer in the queue. */
    for (int i = 0; i < MAX_UNIX_SOCKETS; i++) {
        unix_socket_t *ls = &sockets[i];
        if (ls->id == 0 || !ls->listening) continue;
        for (int k = 0; k < ls->backlog_count; k++) {
            int idx = (ls->backlog_head + k) % 16;
            if (ls->backlog[idx] == sock) {
                for (int j = k; j + 1 < ls->backlog_count; j++) {
                    ls->backlog[(ls->backlog_head + j) % 16] =
                        ls->backlog[(ls->backlog_head + j + 1) % 16];
                }
                ls->backlog_count--;
                break;
            }
        }
    }

    /* Drop fds still queued on a socket nobody can read anymore. */
    while (sock->fd_msg_count > 0) {
        unix_fd_msg_t *m = &sock->fd_msgs[sock->fd_msg_head];
        for (int i = 0; i < m->nfds; i++) {
            fd_entry_t *e = &m->fds[i];
            if ((e->type == FD_TYPE_FILE || e->type == FD_TYPE_DRM) && e->data.vnode) vfs_close(e->data.vnode);
            else if (e->type == FD_TYPE_UNIX && e->data.unix_sock) {
                unix_socket_t *s = (unix_socket_t *)e->data.unix_sock;
                if (s->refs > 0) s->refs--;
            }
        }
        m->nfds = 0;
        sock->fd_msg_head = (sock->fd_msg_head + 1) % UNIX_MAX_FD_MSGS;
        sock->fd_msg_count--;
    }

    /* Recycle the slot: alloc_socket() only reuses id==0 entries, and
     * without this every closed socket permanently leaks one of the 64
     * slots (Xorg's dbus retries alone exhaust the table in ~a minute). */
    sock->id = 0;
    p->fds[fd].used = 0;
    p->fds[fd].data.unix_sock = NULL;
    return 0;
}
