#include "../../../lib/libc.h"
// net/dns.c
#include "dns.h"
#include "udp.h"
#include "net.h"
#include "string.h"
#include "endian.h"
#include "netutil.h"

#define DNS_PORT 53
#define DNS_TYPE_A 1
#define DNS_CLASS_IN 1

typedef struct {
    u16 id;
    u16 flags;
    u16 qdcount;
    u16 ancount;
    u16 nscount;
    u16 arcount;
} __attribute__((packed)) dns_hdr_t;

typedef struct {
    u16 type;
    u16 class;
} __attribute__((packed)) dns_question_t;

static u16 dns_id = 0;

static int dns_build_query(const char *hostname, u8 *buf, int buflen) {
    dns_hdr_t *hdr = (dns_hdr_t*)buf;
    u8 *p = buf + sizeof(dns_hdr_t);
    const char *label;
    const char *next;
    int len;
    
    if (buflen < sizeof(dns_hdr_t) + strlen(hostname) + 2 + 4) return -1;
    
    memset(hdr, 0, sizeof(dns_hdr_t));
    net_dns_build_query_header((u8*)hdr, dns_id++);
    
    label = hostname;
    while (*label) {
        next = label;
        while (*next && *next != '.') next++;
        len = next - label;
        
        *p++ = len;
        memcpy(p, label, len);
        p += len;
        
        label = next;
        if (*label == '.') label++;
    }
    *p++ = 0;
    
    dns_question_t *q = (dns_question_t*)p;
    q->type = htons(DNS_TYPE_A);
    q->class = htons(DNS_CLASS_IN);
    
    return (p - buf) + sizeof(dns_question_t);
}

static int dns_parse_response(u8 *buf, int len, u32 *ip) {
    dns_hdr_t *hdr = (dns_hdr_t*)buf;
    u8 *p = buf + sizeof(dns_hdr_t);
    u8 *end = buf + len;
    int ancount = ntohs(hdr->ancount);
    
    if (ancount == 0) return -1;
    
    while (p < end) {
        if (*p & 0xC0) {
            p += 2;
            break;
        }
        if (*p == 0) {
            p++;
            break;
        }
        p += *p + 1;
    }
    p += sizeof(dns_question_t);
    
    for (int i = 0; i < ancount && p < end; i++) {
        if (*p & 0xC0) {
            p += 2;
        } else {
            while (p < end && *p) {
                p += *p + 1;
            }
            p++;
        }
        
        if (p + 10 > end) break;
        
        u16 type = ntohs(*(u16*)(p));
        u16 class = ntohs(*(u16*)(p + 2));
        u16 rdlength = ntohs(*(u16*)(p + 8));
        
        if (type == DNS_TYPE_A && class == DNS_CLASS_IN && rdlength == 4) {
            *ip = *(u32*)(p + 10);
            return 0;
        }
        
        p += 10 + rdlength;
    }
    
    return -1;
}

static u32 parse_ipv4(const char* s) {
    int a,b,c,d;
    if (sscanf(s, "%d.%d.%d.%d", &a,&b,&c,&d) == 4) return ((u32)a<<24)|((u32)b<<16)|((u32)c<<8)|(u32)d;
    return 0;
}

static int load_resolv(u32* out, int max) {
    int n = 0;
    int fd = open("/etc/resolv.conf", O_RDONLY);
    if (fd < 0) return 0;
    char buf[256]; int off = 0;
    for (;;) {
        int r = read(fd, buf+off, sizeof(buf)-1-off);
        if (r <= 0) break;
        off += r;
        buf[off] = 0;
        char* line = buf;
        while (n < max) {
            char* nl = strchr(line, '\n');
            if (!nl) break;
            *nl = 0;
            if (strncmp(line, "nameserver", 10) == 0) {
                char* p = line + 10;
                while (*p == ' ' || *p == '\t') p++;
                u32 ip = parse_ipv4(p);
                if (ip) out[n++] = ip;
            }
            line = nl + 1;
        }
        int rem = strlen(line);
        memmove(buf, line, rem);
        off = rem;
        if (off >= (int)sizeof(buf)-1) off = 0;
    }
    close(fd);
    return n;
}

u32 dns_lookup(const char *hostname, u32 dns_server) {
    u8 query[512];
    u8 response[512];
    u32 ip = 0;
    int a, b, c, d;

    if (sscanf(hostname, "%d.%d.%d.%d", &a, &b, &c, &d) == 4) {
        return (a << 24) | (b << 16) | (c << 8) | d;
    }

    u32 dns_servers[8];
    int dns_count = 0;
    if (dns_server != 0) dns_servers[dns_count++] = dns_server;
    u32 conf = net_get_dns();
    if (conf && dns_count < 8) dns_servers[dns_count++] = conf;
    dns_count += load_resolv(dns_servers + dns_count, 8 - dns_count);
    /* dedupe/add fallbacks */
    u32 fallbacks[] = {0x08080808, 0x01010101, 0x09090909};
    for (int i = 0; i < 3 && dns_count < 8; i++) {
        int seen = 0;
        for (int j = 0; j < dns_count; j++) if (dns_servers[j] == fallbacks[i]) seen = 1;
        if (!seen) dns_servers[dns_count++] = fallbacks[i];
    }

    int qlen = dns_build_query(hostname, query, sizeof(query));
    if (qlen <= 0) return 0;

    for (int s = 0; s < dns_count; s++) {
        for (int attempt = 0; attempt < 2; attempt++) {
            if (udp_send(dns_servers[s], 12345 + (attempt&1), DNS_PORT, query, qlen) < 0) continue;
            int waited = 0;
            while (waited < 2000) {
                int rlen = udp_recv_any(response, sizeof(response));
                if (rlen > 0) {
                    if (dns_parse_response(response, rlen, &ip) == 0) return ip;
                }
                syscall(uSYS_sleep, 1, 0, 0, 0, 0, 0);
                waited += 10;
            }
        }
    }
    return 0;
}
