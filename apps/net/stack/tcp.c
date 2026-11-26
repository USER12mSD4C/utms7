#include "../../../lib/libc.h"
#include "tcp.h"
#include "ip.h"
#include "net.h"
#include "string.h"
#include "endian.h"
#include "netutil.h"
#include "../../../include/syscall.h"

#define MAX_SOCKETS 32
#define TCP_RETRANSMIT_MS 500

static tcp_socket_t sockets[MAX_SOCKETS];
static u16 next_port = 1024;
static u32 tcp_ticks = 0;

static void tcp_sleep_ms(int ms) {
    syscall(uSYS_sleep, ms, 0, 0, 0, 0, 0);
}

static u16 tcp_checksum(u32 src_ip, u32 dst_ip, tcp_hdr_t *tcp, int len) {
    return (u16)net_transport_checksum(src_ip, dst_ip, IP_PROTO_TCP, (u8*)tcp, (u32)len);
}

static int tcp_send_packet(tcp_socket_t *s, u8 flags, u8 *data, int len) {
    int tcp_len = sizeof(tcp_hdr_t) + len;
    u8 *pkt = malloc(tcp_len);
    if (!pkt) return -1;

    tcp_hdr_t *tcp = (tcp_hdr_t*)pkt;
    net_tcp_build_header((u8*)tcp, s->local_port, s->remote_port, s->snd_nxt, s->rcv_nxt, flags, s->rcv_wnd);

    if (len > 0 && data) {
        memcpy(pkt + sizeof(tcp_hdr_t), data, len);
    }

    tcp->checksum = tcp_checksum(s->local_ip, s->remote_ip, tcp, tcp_len);

    int res = ip_send_packet(s->remote_ip, IP_PROTO_TCP, pkt, tcp_len);

    if (res >= 0) {
        if (flags & TCP_FLAG_SYN) s->snd_nxt++;
        if (flags & TCP_FLAG_FIN) s->snd_nxt++;
        if (len > 0) s->snd_nxt += len;
        s->timestamp = tcp_ticks;
        s->retries = 0;
    }

    free(pkt);
    return res;
}

static tcp_socket_t* tcp_find_socket(int fd) {
    if (fd < 0 || fd >= MAX_SOCKETS) return NULL;
    if (!sockets[fd].used) return NULL;
    return &sockets[fd];
}

static tcp_socket_t* tcp_find_connection(u32 local_ip, u16 local_port,
                                          u32 remote_ip, u16 remote_port) {
    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (sockets[i].used &&
            sockets[i].local_ip == local_ip &&
            sockets[i].local_port == local_port &&
            sockets[i].remote_ip == remote_ip &&
            sockets[i].remote_port == remote_port) {
            return &sockets[i];
        }
    }
    return NULL;
}

static tcp_socket_t* tcp_find_listener(u16 port) {
    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (sockets[i].used &&
            sockets[i].state == TCP_LISTEN &&
            sockets[i].local_port == port) {
            return &sockets[i];
        }
    }
    return NULL;
}

void tcp_init(void) {
    for (int i = 0; i < MAX_SOCKETS; i++) {
        sockets[i].used = 0;
        sockets[i].rcv_buf = NULL;
        sockets[i].snd_buf = NULL;
    }
    printf("TCP initialized\n");
}

int tcp_socket(void) {
    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (!sockets[i].used) {
            memset(&sockets[i], 0, sizeof(tcp_socket_t));
            sockets[i].used = 1;
            sockets[i].fd = i;
            sockets[i].state = TCP_CLOSED;
            sockets[i].local_ip = net_get_ip();
            sockets[i].local_port = next_port++;
            sockets[i].rcv_wnd = TCP_WINDOW;
            sockets[i].rcv_buf_size = 65536;
            sockets[i].rcv_buf = malloc(sockets[i].rcv_buf_size);
            sockets[i].snd_buf_size = 65536;
            sockets[i].snd_buf = malloc(sockets[i].snd_buf_size);

            if (!sockets[i].rcv_buf || !sockets[i].snd_buf) {
                if (sockets[i].rcv_buf) free(sockets[i].rcv_buf);
                if (sockets[i].snd_buf) free(sockets[i].snd_buf);
                sockets[i].used = 0;
                return -1;
            }

            return i;
        }
    }
    return -1;
}

int tcp_bind(int fd, u16 port) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s || s->state != TCP_CLOSED) return -1;

    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (i != fd && sockets[i].used && sockets[i].local_port == port) {
            return -1;
        }
    }

    s->local_port = port;
    return 0;
}

int tcp_connect(int fd, u32 ip, u16 port) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s || s->state != TCP_CLOSED) return -1;

    s->remote_ip = ip;
    s->remote_port = port;
    s->state = TCP_SYN_SENT;
    s->snd_nxt = (u32)((u64)s);
    s->rcv_nxt = 0;
    s->retries = 0;
    s->timestamp = tcp_ticks;

    return tcp_send_packet(s, TCP_FLAG_SYN, NULL, 0);
}

int tcp_listen(int fd, int backlog) {
    (void)backlog;
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s || s->state != TCP_CLOSED) return -1;

    s->state = TCP_LISTEN;
    return 0;
}

int tcp_accept(int fd, u32 *client_ip, u16 *client_port) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s || s->state != TCP_LISTEN) return -1;

    int timeout = 10000;
    while (timeout-- > 0) {
        for (int i = 0; i < MAX_SOCKETS; i++) {
            if (sockets[i].used &&
                sockets[i].state == TCP_SYN_RCVD &&
                sockets[i].local_port == s->local_port) {

                int new_fd = tcp_socket();
                if (new_fd < 0) return -1;

                tcp_socket_t *new_s = &sockets[new_fd];
                new_s->local_ip = sockets[i].local_ip;
                new_s->local_port = sockets[i].local_port;
                new_s->remote_ip = sockets[i].remote_ip;
                new_s->remote_port = sockets[i].remote_port;
                new_s->snd_nxt = sockets[i].snd_nxt;
                new_s->rcv_nxt = sockets[i].rcv_nxt;
                new_s->state = TCP_ESTABLISHED;

                if (client_ip) *client_ip = new_s->remote_ip;
                if (client_port) *client_port = new_s->remote_port;

                sockets[i].used = 0;
                free(sockets[i].rcv_buf);
                free(sockets[i].snd_buf);

                return new_fd;
            }
        }
        tcp_sleep_ms(10);
    }

    return -1;
}

int tcp_send(int fd, const u8 *data, int len) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s || s->state != TCP_ESTABLISHED) return -1;

    int sent = 0;
    while (sent < len) {
        int chunk = len - sent;
        if (chunk > TCP_MSS) chunk = TCP_MSS;

        int res = tcp_send_packet(s, TCP_FLAG_PSH | TCP_FLAG_ACK,
                                   (u8*)data + sent, chunk);
        if (res < 0) return sent;

        sent += chunk;

        int timeout = 1000;
        while (timeout-- > 0) {
            if (s->snd_una >= s->snd_nxt) break;
            tcp_sleep_ms(10);
        }
    }

    return sent;
}

int tcp_recv(int fd, u8 *buf, int len) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s) return -1;

    if (s->state == TCP_CLOSE_WAIT && s->rcv_buf_count == 0) {
        return 0;
    }

    int timeout = 10000;
    while (s->rcv_buf_count == 0 && s->state == TCP_ESTABLISHED && timeout-- > 0) {
        tcp_sleep_ms(10);
    }

    if (s->rcv_buf_count == 0) return -1;

    int total = 0;
    while (s->rcv_buf_count > 0 && total < len) {
        int avail = s->rcv_buf_count;
        int copy = avail > (len - total) ? (len - total) : avail;

        if (s->rcv_buf_head + copy <= s->rcv_buf_size) {
            memcpy(buf + total, s->rcv_buf + s->rcv_buf_head, copy);
        } else {
            int first = s->rcv_buf_size - s->rcv_buf_head;
            memcpy(buf + total, s->rcv_buf + s->rcv_buf_head, first);
            memcpy(buf + total + first, s->rcv_buf, copy - first);
        }

        total += copy;
        s->rcv_buf_head = (s->rcv_buf_head + copy) % s->rcv_buf_size;
        s->rcv_buf_count -= copy;
        s->rcv_nxt += copy;
    }

    if (total > 0) {
        tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
    }

    return total;
}

int tcp_close(int fd) {
    tcp_socket_t *s = tcp_find_socket(fd);
    if (!s) return -1;

    if (s->state == TCP_ESTABLISHED) {
        s->state = TCP_FIN_WAIT_1;
        tcp_send_packet(s, TCP_FLAG_FIN | TCP_FLAG_ACK, NULL, 0);

        int timeout = 1000;
        while (s->state != TCP_CLOSED && timeout-- > 0) {
            tcp_sleep_ms(10);
        }
    }

    if (s->rcv_buf) free(s->rcv_buf);
    if (s->snd_buf) free(s->snd_buf);
    s->used = 0;

    return 0;
}

void tcp_timer(void) {
    tcp_ticks++;

    for (int i = 0; i < MAX_SOCKETS; i++) {
        if (!sockets[i].used) continue;
        tcp_socket_t *s = &sockets[i];

        if ((s->state == TCP_SYN_SENT || s->state == TCP_ESTABLISHED) &&
            s->snd_una < s->snd_nxt &&
            tcp_ticks - s->timestamp > TCP_RETRANSMIT_MS) {

            if (s->retries < TCP_RETRIES) {
                s->retries++;
                s->timestamp = tcp_ticks;

                if (s->state == TCP_SYN_SENT) {
                    tcp_send_packet(s, TCP_FLAG_SYN, NULL, 0);
                } else {
                    tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
                }
            } else {
                s->state = TCP_CLOSED;
            }
        }
    }
}

void tcp_handle_packet(u8 *pkt, int len, u32 src_ip, u32 dst_ip) {
    if (len < sizeof(tcp_hdr_t)) return;

    u16 src_port = (u16)net_tcp_get_src_port(pkt);
    u16 dst_port = (u16)net_tcp_get_dst_port(pkt);
    u32 seq = net_tcp_get_seq(pkt);
    u32 ack = net_tcp_get_ack(pkt);
    int hlen = (int)net_tcp_get_data_off(pkt);
    int dlen = len - hlen;
    u8 *data = pkt + hlen;
    u8 flags = (u8)net_tcp_get_flags(pkt);

    tcp_socket_t *s = tcp_find_connection(dst_ip, dst_port, src_ip, src_port);

    if (!s) {
        if (net_tcp_input_action(TCP_LISTEN, flags, 0) == 1) {
            tcp_socket_t *listener = tcp_find_listener(dst_port);
            if (listener) {
                for (int i = 0; i < MAX_SOCKETS; i++) {
                    if (!sockets[i].used) {
                        s = &sockets[i];
                        memset(s, 0, sizeof(tcp_socket_t));
                        s->used = 1;
                        s->fd = i;
                        s->local_ip = dst_ip;
                        s->local_port = dst_port;
                        s->remote_ip = src_ip;
                        s->remote_port = src_port;
                        s->rcv_nxt = seq + 1;
                        s->snd_nxt = (u32)((u64)s);
                        s->state = TCP_SYN_RCVD;
                        s->rcv_wnd = TCP_WINDOW;
                        s->rcv_buf_size = 65536;
                        s->rcv_buf = malloc(s->rcv_buf_size);
                        s->snd_buf_size = 65536;
                        s->snd_buf = malloc(s->snd_buf_size);
                        tcp_send_packet(s, TCP_FLAG_SYN | TCP_FLAG_ACK, NULL, 0);
                        break;
                    }
                }
            }
        }
        return;
    }

    u32 action = net_tcp_input_action(s->state, flags, dlen > 0 ? 1 : 0);
    if (action == 7 && (flags & TCP_FLAG_RST)) { s->state = TCP_CLOSED; s->used = 0; return; }

    switch (s->state) {
        case TCP_SYN_SENT:
            if (action == 3) {
                s->rcv_nxt = seq + 1;
                s->snd_una = ack;
                s->state = TCP_ESTABLISHED;
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            break;
        case TCP_SYN_RCVD:
            if (action == 8) { s->state = TCP_ESTABLISHED; s->snd_una = ack; }
            break;
        case TCP_ESTABLISHED:
            if (flags & TCP_FLAG_ACK) s->snd_una = ack;
            if (dlen > 0) {
                if (s->rcv_buf_count + dlen <= s->rcv_buf_size) {
                    if (s->rcv_buf_head + dlen <= s->rcv_buf_size) {
                        memcpy(s->rcv_buf + s->rcv_buf_head, data, dlen);
                    } else {
                        int first = s->rcv_buf_size - s->rcv_buf_head;
                        memcpy(s->rcv_buf + s->rcv_buf_head, data, first);
                        memcpy(s->rcv_buf, data + first, dlen - first);
                    }
                    s->rcv_buf_head = (s->rcv_buf_head + dlen) % s->rcv_buf_size;
                    s->rcv_buf_count += dlen;
                    s->rcv_nxt += dlen;
                }
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            if (action == 5) {
                s->rcv_nxt++;
                s->state = TCP_CLOSE_WAIT;
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            break;
        case TCP_FIN_WAIT_1:
            if (flags & TCP_FLAG_ACK && ack == s->snd_nxt) s->state = TCP_FIN_WAIT_2;
            if (flags & TCP_FLAG_FIN) {
                s->state = TCP_CLOSING;
                s->rcv_nxt = seq + 1;
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            break;
        case TCP_FIN_WAIT_2:
            if (action == 4) {
                s->state = TCP_TIME_WAIT;
                s->rcv_nxt = seq + 1;
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            break;
        case TCP_CLOSE_WAIT:
            if (flags & TCP_FLAG_FIN) {
                s->state = TCP_LAST_ACK;
                s->rcv_nxt = seq + 1;
                tcp_send_packet(s, TCP_FLAG_ACK, NULL, 0);
            }
            break;
        case TCP_LAST_ACK:
            if (flags & TCP_FLAG_ACK && ack == s->snd_nxt) s->state = TCP_CLOSED;
            break;
        case TCP_TIME_WAIT:
            if (tcp_ticks - s->timestamp > 2000) s->state = TCP_CLOSED;
            break;
    }
}
