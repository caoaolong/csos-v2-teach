#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netcfg.h>
#include <dns.h>

#define DNS_HDR_LEN 12u
#define DNS_TYPE_A 1u
#define DNS_CLASS_IN 1u
#define DNS_FLAG_QR 0x8000u
#define DNS_FLAG_TC 0x0200u
#define DNS_FLAG_RD 0x0100u
#define DNS_RCODE_NXDOMAIN 3u
#define DNS_TIMEOUT_MS 1000u
#define DNS_MAX_ATTEMPTS 2

static uint32_t g_dns_seq;

static uint16_t dns_rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t dns_rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void dns_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static unsigned long long dns_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000ull +
           (unsigned long long)ts.tv_nsec / 1000000ull;
}

static uint16_t dns_next_id(void)
{
    uint32_t x;
    unsigned long long now = dns_now_ms();

    g_dns_seq++;
    x = (uint32_t)now ^ (g_dns_seq * 2654435761u) ^
        ((uint32_t)getpid() << 16);
    x ^= x >> 16;
    x &= 0xFFFFu;
    if (x == 0)
        x = 0x4353u;
    return (uint16_t)x;
}

int dns_build_query(const char *name, uint16_t id, uint8_t *buf, size_t cap)
{
    size_t nlen;
    size_t off;
    size_t i;

    if (name == NULL || buf == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    nlen = strlen(name);
    if (nlen > 0 && name[nlen - 1] == '.')
        nlen--;
    if (nlen == 0 || nlen > 253u)
    {
        errno = EINVAL;
        return -1;
    }
    if (cap < DNS_HDR_LEN + 5u)
    {
        errno = ENOSPC;
        return -1;
    }

    memset(buf, 0, DNS_HDR_LEN);
    dns_wr16(buf + 0, id);
    dns_wr16(buf + 2, DNS_FLAG_RD);
    dns_wr16(buf + 4, 1); /* QDCOUNT */
    off = DNS_HDR_LEN;

    i = 0;
    while (i < nlen)
    {
        size_t start = i;
        size_t label_len;

        while (i < nlen && name[i] != '.')
        {
            unsigned char ch = (unsigned char)name[i];

            if (ch <= ' ' || ch >= 127u)
            {
                errno = EINVAL;
                return -1;
            }
            i++;
        }
        label_len = i - start;
        if (label_len == 0 || label_len > 63u)
        {
            errno = EINVAL;
            return -1;
        }
        if (off + 1u + label_len + 5u > cap)
        {
            errno = ENOSPC;
            return -1;
        }
        buf[off++] = (uint8_t)label_len;
        memcpy(buf + off, name + start, label_len);
        off += label_len;
        if (i < nlen)
        {
            i++; /* 跳过 '.' */
            if (i == nlen)
            {
                errno = EINVAL;
                return -1;
            }
        }
    }
    buf[off++] = 0; /* QNAME 结束 */
    dns_wr16(buf + off, DNS_TYPE_A);
    off += 2;
    dns_wr16(buf + off, DNS_CLASS_IN);
    off += 2;
    return (int)off;
}

/* 跳过压缩或不压缩的域名，next 返回该名字之后的偏移。 */
static int dns_skip_name(const uint8_t *msg, size_t len, size_t off,
                         size_t *next)
{
    size_t pos = off;
    size_t end = off;
    unsigned int jumps = 0;
    int jumped = 0;

    if (off >= len)
        return -1;
    for (;;)
    {
        uint8_t c;

        if (pos >= len)
            return -1;
        c = msg[pos];
        if (c == 0)
        {
            pos++;
            if (!jumped)
                end = pos;
            *next = end;
            return 0;
        }
        if ((c & 0xC0u) == 0xC0u)
        {
            uint16_t ptr;

            if (pos + 1u >= len)
                return -1;
            ptr = (uint16_t)(((uint16_t)(c & 0x3Fu) << 8) | msg[pos + 1]);
            if (!jumped)
                end = pos + 2u;
            jumped = 1;
            if (ptr >= len || ++jumps > 128u)
                return -1;
            pos = ptr;
            continue;
        }
        if ((c & 0xC0u) != 0)
            return -1;
        if (c > len - pos - 1u)
            return -1;
        pos += 1u + c;
        if (!jumped)
            end = pos;
    }
}

int dns_parse_response(const uint8_t *buf, size_t len, uint16_t id,
                       uint32_t *ip_be, uint32_t *ttl_sec)
{
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t rcode;
    uint16_t i;
    size_t off = DNS_HDR_LEN;

    if (buf == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (len < DNS_HDR_LEN)
    {
        errno = EBADMSG;
        return -1;
    }
    if (dns_rd16(buf + 0) != id)
    {
        errno = EBADMSG;
        return -1;
    }
    flags = dns_rd16(buf + 2);
    if ((flags & DNS_FLAG_QR) == 0 || ((flags >> 11) & 0x0Fu) != 0)
    {
        errno = EBADMSG;
        return -1;
    }
    rcode = (uint16_t)(flags & 0x0Fu);
    if (rcode == DNS_RCODE_NXDOMAIN)
    {
        errno = ENOENT;
        return -1;
    }
    if (rcode != 0)
    {
        errno = EIO;
        return -1;
    }

    qdcount = dns_rd16(buf + 4);
    ancount = dns_rd16(buf + 6);
    for (i = 0; i < qdcount; i++)
    {
        if (dns_skip_name(buf, len, off, &off) != 0 || off + 4u > len)
        {
            errno = EBADMSG;
            return -1;
        }
        off += 4u; /* QTYPE + QCLASS */
    }

    for (i = 0; i < ancount; i++)
    {
        uint16_t type;
        uint16_t cls;
        uint32_t ttl;
        uint16_t rdlen;

        if (dns_skip_name(buf, len, off, &off) != 0 || off + 10u > len)
        {
            errno = EBADMSG;
            return -1;
        }
        type = dns_rd16(buf + off);
        cls = dns_rd16(buf + off + 2);
        ttl = dns_rd32(buf + off + 4);
        rdlen = dns_rd16(buf + off + 8);
        off += 10u;
        if ((size_t)rdlen > len - off)
        {
            errno = EBADMSG;
            return -1;
        }
        if (type == DNS_TYPE_A && cls == DNS_CLASS_IN && rdlen == 4)
        {
            uint32_t ip = dns_rd32(buf + off);

            if (ip != 0 && ip != 0xFFFFFFFFu)
            {
                if (ip_be != NULL)
                    *ip_be = ip;
                if (ttl_sec != NULL)
                    *ttl_sec = ttl;
                return 0;
            }
        }
        off += rdlen;
    }

    if ((flags & DNS_FLAG_TC) != 0)
        errno = EMSGSIZE;
    else
        errno = ENOENT;
    return -1;
}

static void dns_make_addr(struct sockaddr_in *sa, uint32_t ip_be,
                          uint16_t port_host)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port_host);
    sa->sin_addr.s_addr = htonl(ip_be);
}

int dns_resolve(const char *name, uint32_t *ip_be)
{
    csos_netcfg_t cfg;
    uint32_t servers[2];
    int nservers = 0;
    int fd = -1;
    int s;
    int last_err = ETIMEDOUT;
    uint8_t query[DNS_MAX_QUERY];
    uint8_t resp[DNS_MAX_RESPONSE];

    if (name == NULL || ip_be == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (netcfg_get(&cfg) != 0)
        return -1;
    if (cfg.dns1 != 0)
        servers[nservers++] = cfg.dns1;
    if (cfg.dns2 != 0 && cfg.dns2 != cfg.dns1)
        servers[nservers++] = cfg.dns2;
    if (nservers == 0)
    {
        errno = ENETUNREACH;
        return -1;
    }

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    for (s = 0; s < nservers; s++)
    {
        struct sockaddr_in dst;
        int attempt;

        dns_make_addr(&dst, servers[s], DNS_PORT);
        for (attempt = 0; attempt < DNS_MAX_ATTEMPTS; attempt++)
        {
            uint16_t id = dns_next_id();
            int qlen;
            ssize_t sent;
            unsigned long long deadline;

            qlen = dns_build_query(name, id, query, sizeof(query));
            if (qlen < 0)
            {
                int e = errno;

                close(fd);
                errno = e;
                return -1;
            }
            sent = sendto(fd, query, (size_t)qlen, 0,
                          (const struct sockaddr *)&dst, sizeof(dst));
            if (sent < 0)
            {
                if (errno == ENOENT || errno == ENETUNREACH ||
                    errno == ENODEV)
                    last_err = ENETUNREACH;
                else
                    last_err = errno;
                break; /* 换下一个 DNS 服务器 */
            }

            deadline = dns_now_ms() + DNS_TIMEOUT_MS;
            while (dns_now_ms() < deadline)
            {
                struct sockaddr_in src;
                socklen_t slen = sizeof(src);
                ssize_t n;
                uint32_t ip = 0;
                uint32_t ttl = 0;

                errno = 0;
                n = recvfrom(fd, resp, sizeof(resp), 0,
                             (struct sockaddr *)&src, &slen);
                if (n < 0)
                {
                    if (errno == EINTR)
                        continue;
                    sleep(5);
                    continue;
                }
                if (slen < sizeof(struct sockaddr_in) ||
                    src.sin_family != AF_INET)
                    continue;
                if (ntohl(src.sin_addr.s_addr) != servers[s] ||
                    ntohs(src.sin_port) != DNS_PORT)
                    continue;
                if (n < (ssize_t)DNS_HDR_LEN ||
                    dns_rd16(resp) != id)
                    continue;
                if (dns_parse_response(resp, (size_t)n, id, &ip, &ttl) == 0)
                {
                    *ip_be = ip;
                    close(fd);
                    return 0;
                }
                if (errno == ENOENT)
                {
                    close(fd);
                    errno = ENOENT;
                    return -1;
                }
                last_err = errno;
                break;
            }
        }
    }

    close(fd);
    errno = last_err;
    return -1;
}
