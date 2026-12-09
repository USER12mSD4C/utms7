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

    u8 write_buf[UNIX_BUF_SIZE];
    int write_pos;
    int write_len;

    /* SCM_RIGHTS messages queued with the data above (FIFO) */
    unix_fd_msg_t fd_msgs[UNIX_MAX_FD_MSGS];
    int fd_msg_head;
    int fd_msg_count;

    struct unix_socket *backlog[16];
    int backlog_count;
    int backlog_head;
    int backlog_tail;
} unix_socket_t;

int unix_init(void);
int unix_socket_create(void);
int unix_bind(int fd, const char *path);
int unix_listen(int fd, int backlog);
int unix_accept(int fd);
int unix_connect(int fd, const char *path);
int unix_send(int fd, const void *buf, int len);
int unix_recv(int fd, void *buf, int len);
int unix_send_fds(int fd, const void *buf, int len, const fd_entry_t *fds, int nfds);
int unix_recv_fds(int fd, void *buf, int len, fd_entry_t *fds, int *nfds);
int unix_close(int fd);
int unix_socketpair(int fds[2]);
/* Poll revents for a unix socket fd; EPOLLIN = 1, EPOLLOUT = 4. */
short unix_poll_fd(int fd, short events);

#endif
