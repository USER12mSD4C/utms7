#ifndef UNIX_H
#define UNIX_H

#include "../include/types.h"
#include "sched.h"

#define UNIX_MAX_PATH 108
#define UNIX_BUF_SIZE 4096
#define UNIX_MAX_FD_MSGS 16
#define UNIX_MAX_FDS_PER_MSG 4

typedef struct {
    int nfds;
    fd_entry_t fds[UNIX_MAX_FDS_PER_MSG];
} unix_fd_msg_t;

typedef struct unix_socket {
    int id;
    int refs;
    char path[UNIX_MAX_PATH];
    int listening;
    int connected;
    int closed;

    struct unix_socket *peer;
    char peer_path[UNIX_MAX_PATH]; /* bound path of the peer (for getpeername) */
    int owner_pid;   /* process that created/accepted this socket (SO_PEERCRED) */
    int peer_pid;    /* creator pid of the peer socket */
    int sock_type;   /* SOCK_STREAM/SOCK_DGRAM as created */
    int shut_rd;
    int shut_wr;

    u8 write_buf[UNIX_BUF_SIZE];
    int write_pos;
    int write_len;
    u64 write_seq; /* bumped per send; epoll ET edge detection */

    /* SCM_RIGHTS messages queued with the data above (FIFO) */
    unix_fd_msg_t fd_msgs[UNIX_MAX_FD_MSGS];
    int fd_msg_head;
    int fd_msg_count;

    struct unix_socket *backlog[16];
    int backlog_count;
    int backlog_head;
    int backlog_tail;
    int abstract; /* bound in the abstract namespace ("\0name") vs FS path */
} unix_socket_t;

int unix_init(void);
int unix_socket_create(void);
int unix_bind(int fd, const char *path);
int unix_listen(int fd, int backlog);
int unix_accept(int fd);
/* accept4() flags: values match Linux SOCK_NONBLOCK/SOCK_CLOEXEC (== O_*). */
#define UNIX_SOCK_NONBLOCK 0x800
#define UNIX_SOCK_CLOEXEC  0x80000
int unix_accept_flags(int fd, int flags);
int unix_socket_create_flags(int flags);
int unix_socketpair_flags(int fds[2], int flags);
/* Copy the bound path (peer=0) or peer path (peer=1) into out (>=108 bytes);
 * returns its length, or -1.  Unnamed sockets yield length 0. */
int unix_sock_name(int fd, char *out, int peer);
int unix_shutdown(int fd, int how); /* how: 0=RD, 1=WR, 2=RDWR */
int unix_connect(int fd, const char *path);
/* Per-call socket flags (values match Linux x86_64 MSG_*). */
#define UNIX_MSG_DONTWAIT 0x40
#define UNIX_MSG_PEEK     0x02
int unix_send(int fd, const void *buf, int len);
int unix_recv(int fd, void *buf, int len);
int unix_send_flags(int fd, const void *buf, int len, int flags);
int unix_recv_flags(int fd, void *buf, int len, int flags);
int unix_send_fds(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds);
int unix_recv_fds(int fd, void *buf, int len, fd_entry_t *fds, int *nfds);
int unix_send_fds_flags(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds, int flags);
int unix_recv_fds_flags(int fd, void *buf, int len, fd_entry_t *fds, int *nfds, int flags);
int unix_close(int fd);
int unix_socketpair(int fds[2]);
/* Poll revents for a unix socket fd; EPOLLIN = 1, EPOLLOUT = 4. */
short unix_poll_fd(int fd, short events);

#endif
