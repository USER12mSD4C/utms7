#include "unix.h"

/* Same value as O_NONBLOCK in syscall.c: honor non-blocking fds. */
#define UNIX_O_NONBLOCK 0x800
#include "sched.h"
#include "memory.h"
#include "vfs.h"
#include "../../include/string.h"

#define MAX_UNIX_SOCKETS 64

static unix_socket_t sockets[MAX_UNIX_SOCKETS];
static int next_socket_id = 1;

int unix_init(void) {
    memset(sockets, 0, sizeof(sockets));
    return 0;
}

static unix_socket_t *find_socket_by_path(const char *path) {
    for (int i = 0; i < MAX_UNIX_SOCKETS; i++) {
        if (sockets[i].id != 0 && !sockets[i].closed && sockets[i].path[0] != '\0') {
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

int unix_socket_create(void) {
    unix_socket_t *sock = alloc_socket();
    if (!sock) return -1;

    process_t *p = sched_current();
    if (!p) return -1;

    int fd = -1;
    for (int i = 0; i < MAX_FDS; i++) {
        if (!p->fds[i].used) { fd = i; break; }
    }
    if (fd == -1) return -1;

    p->fds[fd].used = 1;
    p->fds[fd].type = FD_TYPE_UNIX;
    p->fds[fd].flags = 2; /* O_RDWR */
    p->fds[fd].data.unix_sock = sock;
    return fd;
}

int unix_bind(int fd, const char *path) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    if (find_socket_by_path(path)) return -1;

    strncpy(sock->path, path, UNIX_MAX_PATH - 1);
    sock->path[UNIX_MAX_PATH - 1] = '\0';
    /* Materialize the socket path in the VFS so chmod/stat/connect can see
     * it, like Linux's socket inode.  The node is removed when the socket
     * closes. */
    vfs_node_t* node = vfs_open(path, 1|64, 0777); /* O_WRONLY|O_CREAT */
    if (node) vfs_close(node);
    return 0;
}

int unix_listen(int fd, int backlog) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;
    if (sock->path[0] == '\0') return -1;

    sock->listening = 1;
    sock->backlog_count = 0;
    sock->backlog_head = 0;
    sock->backlog_tail = 0;
    return 0;
}

int unix_accept(int fd) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->listening) return -1;

    while (sock->backlog_count == 0) {
        if (sock->closed) return -1;
        if (p->fds[fd].flags & UNIX_O_NONBLOCK) return -11; /* EAGAIN */
        sched_block_on(sock);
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
        return -1;
    }

    p->fds[new_fd].used = 1;
    p->fds[new_fd].type = FD_TYPE_UNIX;
    p->fds[new_fd].flags = 2; /* O_RDWR */
    p->fds[new_fd].data.unix_sock = new_sock;

    return new_fd;
}

int unix_connect(int fd, const char *path) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    /* Abstract addresses ("\0name") share the name namespace with path
     * sockets here: match on the effective name so clients trying
     * "@/tmp/.X11-unix/X0" reach a server bound to "/tmp/.X11-unix/X0". */
    if (path[0] == '\0') path = path + 1;
    unix_socket_t *server = find_socket_by_path(path);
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

    server->backlog[server->backlog_tail] = new_sock;
    server->backlog_tail = (server->backlog_tail + 1) % 16;
    server->backlog_count++;

    sched_wakeup(server);
    return 0;
}

int unix_send(int fd, const void *buf, int len) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed || !sock->connected) return -1;

    unix_socket_t *peer = sock->peer;
    if (!peer || peer->closed) return -1;

    int written = 0;
    const u8 *data = (const u8 *)buf;

    while (written < len) {
        while (peer->write_len >= UNIX_BUF_SIZE) {
            if (peer->closed || sock->closed) return written > 0 ? written : -1;
            if (p->fds[fd].flags & UNIX_O_NONBLOCK) return written > 0 ? written : -11;
            sched_block_on(peer);
        }

        int space = UNIX_BUF_SIZE - peer->write_len;
        int to_copy = len - written;
        if (to_copy > space) to_copy = space;

        for (int i = 0; i < to_copy; i++) {
            int idx = (peer->write_pos + peer->write_len + i) % UNIX_BUF_SIZE;
            peer->write_buf[idx] = data[written + i];
        }
        peer->write_len += to_copy;
        written += to_copy;

        sched_wakeup(peer);
    }

    return written;
}

int unix_recv(int fd, void *buf, int len) {    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock || sock->closed) return -1;

    while (sock->write_len == 0) {
        if (sock->closed || (sock->peer && sock->peer->closed)) return 0;
        if (p->fds[fd].flags & UNIX_O_NONBLOCK) return -11; /* EAGAIN */
        sched_block_on(sock);
    }

    int read_count = 0;
    u8 *data = (u8 *)buf;

    while (read_count < len && sock->write_len > 0) {
        data[read_count] = sock->write_buf[sock->write_pos];
        sock->write_pos = (sock->write_pos + 1) % UNIX_BUF_SIZE;
        sock->write_len--;
        read_count++;
    }

    if (sock->peer && sock->write_len < UNIX_BUF_SIZE) {
        sched_wakeup(sock->peer);
    }

    return read_count;
}

/* SCM_RIGHTS: queue fds with the data. The queue owns one reference per fd
 * entry; the receiver takes ownership when it installs them. */
int unix_send_fds(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds) {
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

    int res = unix_send(fd, buf, len);
    if (res < 0 && slot >= 0) {
        /* roll back the queued fds if the data could not be sent */
        peer->fd_msgs[slot].nfds = 0;
        peer->fd_msg_count--;
    }
    return res;
}

int unix_recv_fds(int fd, void *buf, int len, fd_entry_t *fds, int *nfds) {
    process_t *p = sched_current();
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return -1;
    if (p->fds[fd].type != FD_TYPE_UNIX) return -1;

    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return -1;
    if (nfds) *nfds = 0;

    int res = unix_recv(fd, buf, len);
    if (res >= 0 && sock->fd_msg_count > 0 && fds && nfds) {
        unix_fd_msg_t *m = &sock->fd_msgs[sock->fd_msg_head];
        sock->fd_msg_head = (sock->fd_msg_head + 1) % UNIX_MAX_FD_MSGS;
        sock->fd_msg_count--;
        *nfds = m->nfds;
        for (int i = 0; i < m->nfds; i++) fds[i] = m->fds[i];
        m->nfds = 0;
    }
    return res;
}

int unix_socketpair(int fds[2]) {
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
    p->fds[fd0].used=1; p->fds[fd0].type=FD_TYPE_UNIX; p->fds[fd0].data.unix_sock=a;
    p->fds[fd1].used=1; p->fds[fd1].type=FD_TYPE_UNIX; p->fds[fd1].data.unix_sock=b;
    fds[0]=fd0; fds[1]=fd1;
    return 0;
}

short unix_poll_fd(int fd, short events) {
    process_t *p = sched_current();
    short re = 0;
    if (!p || fd < 0 || fd >= MAX_FDS || !p->fds[fd].used) return 0;
    if (p->fds[fd].type != FD_TYPE_UNIX) return 0;
    unix_socket_t *sock = (unix_socket_t *)p->fds[fd].data.unix_sock;
    if (!sock) return 0;
    if (events & 1) {
        if (sock->listening) { if (sock->backlog_count > 0) re |= 1; }
        else if (sock->write_len > 0) re |= 1;             /* buffered data */
        else if (!sock->peer || sock->peer->closed) re |= 1; /* EOF/hangup */
    }
    if ((events & 4) && !sock->listening && !sock->closed) re |= 4;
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

    p->fds[fd].used = 0;
    p->fds[fd].data.unix_sock = NULL;
    return 0;
}
