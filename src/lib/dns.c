#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netcfg.h>
#include <dns.h>

#define DNS_HDR_LEN 12u
#define DNS_TYPE_A 1u
#define DNS_TYPE_CNAME 5u
#define DNS_CLASS_IN 1u
#define DNS_FLAG_QR 0x8000u
#define DNS_FLAG_TC 0x0200u
#define DNS_FLAG_RD 0x0100u
#define DNS_RCODE_NXDOMAIN 3u
#define DNS_UDP_TIMEOUT_MS 1000u
#define DNS_MAX_ATTEMPTS 2
#define DNS_NEG_TTL_SEC 5u
#define DNS_CACHE_MAX 8u
#define DNS_HOSTS_PATH "/etc/hosts"
#define DNS_RESOLV_PATH "/etc/resolv.conf"

typedef struct dns_cache_entry
{
    uint8_t used;
    uint8_t negative;
    char name[DNS_NAME_MAX];
    uint64_t expire_ms;
    uint8_t addr_count;
    uint32_t ip_be[DNS_MAX_ADDRS];
    uint32_t ttl_sec[DNS_MAX_ADDRS];
} dns_cache_entry_t;

static uint32_t g_dns_seq;
static dns_cache_entry_t g_dns_cache[DNS_CACHE_MAX];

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

static int dns_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' ||
           c == '\f';
}

static char dns_lower_char(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c - ('A' - 'a'));
    return c;
}

int dns_parse_ipv4(const char *s, uint32_t *ip_be)
{
    uint32_t v = 0;
    uint32_t part = 0;
    uint32_t digits = 0;
    uint32_t parts = 0;

    if (s == NULL || ip_be == NULL || *s == '\0')
        return -1;
    for (;;)
    {
        char c = *s++;

        if (c >= '0' && c <= '9')
        {
            if (digits >= 3)
                return -1;
            part = part * 10u + (uint32_t)(c - '0');
            if (part > 255u)
                return -1;
            digits++;
        }
        else if (c == '.' || c == '\0')
        {
            if (digits == 0)
                return -1;
            v = (v << 8) | part;
            parts++;
            part = 0;
            digits = 0;
            if (c == '\0')
                break;
            if (parts >= 4)
                return -1;
        }
        else
        {
            return -1;
        }
    }
    if (parts != 4)
        return -1;
    *ip_be = v;
    return 0;
}

static int dns_normalize_name(const char *name, char *out, size_t cap)
{
    size_t n;
    size_t i;

    if (name == NULL || out == NULL)
        return -1;
    n = strlen(name);
    while (n > 0 && name[n - 1] == '.')
        n--;
    if (n == 0 || n >= cap)
        return -1;
    for (i = 0; i < n; i++)
        out[i] = dns_lower_char(name[i]);
    out[n] = '\0';
    return 0;
}

static int dns_name_ieq(const char *a, const char *b)
{
    size_t alen;
    size_t blen;
    size_t i;

    if (a == NULL || b == NULL)
        return 0;
    alen = strlen(a);
    blen = strlen(b);
    while (alen > 0 && a[alen - 1] == '.')
        alen--;
    while (blen > 0 && b[blen - 1] == '.')
        blen--;
    if (alen != blen)
        return 0;
    for (i = 0; i < alen; i++)
    {
        if (dns_lower_char(a[i]) != dns_lower_char(b[i]))
            return 0;
    }
    return 1;
}

static void dns_copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (dst == NULL || cap == 0)
        return;
    if (src != NULL)
    {
        while (src[i] != '\0' && i + 1 < cap)
        {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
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

/* 解出域名并跳过其编码；支持压缩指针，next 返回名字之后的偏移。 */
static int dns_extract_name(const uint8_t *msg, size_t len, size_t off,
                            char *out, size_t cap, size_t *next)
{
    size_t pos = off;
    size_t end = off;
    size_t out_len = 0;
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
            if (out != NULL)
            {
                if (out_len >= cap)
                    return -1;
                out[out_len] = '\0';
            }
            if (next != NULL)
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
        if (out != NULL)
        {
            size_t need = (size_t)c + (out_len > 0 ? 1u : 0u);

            if (out_len + need + 1u > cap)
                return -1;
            if (out_len > 0)
                out[out_len++] = '.';
            memcpy(out + out_len, msg + pos + 1u, c);
            out_len += c;
            if (out_len > 253u)
                return -1;
        }
        pos += 1u + c;
        if (!jumped)
            end = pos;
    }
}

static void dns_result_add_addr(csos_dns_result_t *out, const char *name,
                                uint32_t ip_be, uint32_t ttl)
{
    uint32_t i;

    for (i = 0; i < out->addr_count; i++)
    {
        if (out->addrs[i].ip_be == ip_be)
            return;
    }
    if (out->addr_count >= DNS_MAX_ADDRS)
        return;
    dns_copy_str(out->addrs[out->addr_count].name, DNS_NAME_MAX, name);
    out->addrs[out->addr_count].ip_be = ip_be;
    out->addrs[out->addr_count].ttl_sec = ttl;
    out->addr_count++;
}

int dns_parse_response_all(const uint8_t *buf, size_t len, uint16_t id,
                           csos_dns_result_t *out)
{
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t rcode;
    uint16_t i;
    size_t off = DNS_HDR_LEN;

    if (out == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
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
        if (dns_extract_name(buf, len, off, NULL, 0, &off) != 0 ||
            off + 4u > len)
        {
            errno = EBADMSG;
            return -1;
        }
        off += 4u; /* QTYPE + QCLASS */
    }

    for (i = 0; i < ancount; i++)
    {
        char owner[DNS_NAME_MAX];
        uint16_t type;
        uint16_t cls;
        uint32_t ttl;
        uint16_t rdlen;
        size_t rdata_off;

        if (dns_extract_name(buf, len, off, owner, sizeof(owner), &off) != 0 ||
            off + 10u > len)
        {
            errno = EBADMSG;
            return -1;
        }
        type = dns_rd16(buf + off);
        cls = dns_rd16(buf + off + 2);
        ttl = dns_rd32(buf + off + 4);
        rdlen = dns_rd16(buf + off + 8);
        rdata_off = off + 10u;
        if ((size_t)rdlen > len - rdata_off)
        {
            errno = EBADMSG;
            return -1;
        }

        if (cls == DNS_CLASS_IN && type == DNS_TYPE_A && rdlen == 4)
        {
            uint32_t ip = dns_rd32(buf + rdata_off);

            if (ip != 0 && ip != 0xFFFFFFFFu)
                dns_result_add_addr(out, owner, ip, ttl);
        }
        else if (cls == DNS_CLASS_IN && type == DNS_TYPE_CNAME && rdlen > 0)
        {
            char target[DNS_NAME_MAX];

            if (out->cname_count < DNS_MAX_CNAMES &&
                dns_extract_name(buf, len, rdata_off, target,
                                 sizeof(target), NULL) == 0)
            {
                csos_dns_cname_t *cn = &out->cnames[out->cname_count];

                dns_copy_str(cn->name, DNS_NAME_MAX, owner);
                dns_copy_str(cn->target, DNS_NAME_MAX, target);
                cn->ttl_sec = ttl;
                cn->_pad = 0;
                out->cname_count++;
            }
        }
        off = rdata_off + rdlen;
    }

    if (out->addr_count == 0)
    {
        errno = (flags & DNS_FLAG_TC) != 0 ? EMSGSIZE : ENOENT;
        return -1;
    }
    return 0;
}

int dns_parse_response(const uint8_t *buf, size_t len, uint16_t id,
                       uint32_t *ip_be, uint32_t *ttl_sec)
{
    csos_dns_result_t out;
    int r;

    r = dns_parse_response_all(buf, len, id, &out);
    if (r != 0)
        return -1;
    if (ip_be != NULL)
        *ip_be = out.addrs[0].ip_be;
    if (ttl_sec != NULL)
        *ttl_sec = out.addrs[0].ttl_sec;
    return 0;
}

static int dns_read_text(const char *path, char *buf, size_t cap)
{
    int fd;
    size_t used = 0;

    if (cap == 0)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    while (used + 1u < cap)
    {
        ssize_t r = read(fd, buf + used, cap - 1u - used);

        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        if (r == 0)
            break;
        used += (size_t)r;
    }
    close(fd);
    buf[used] = '\0';
    return (int)used;
}

static int dns_parse_resolv_conf(uint32_t servers[2])
{
    char buf[1024];
    char *p;
    int count = 0;

    if (dns_read_text(DNS_RESOLV_PATH, buf, sizeof(buf)) < 0)
        return 0;
    p = buf;
    while (*p != '\0' && count < 2)
    {
        char *line = p;
        char *kw;
        char *kw_end;
        char *val;
        char *val_end;
        uint32_t ip;
        int dup = 0;

        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        while (*line == ' ' || *line == '\t')
            line++;
        if (*line == '\0' || *line == '#' || *line == ';')
            continue;
        kw = line;
        kw_end = kw;
        while (*kw_end != '\0' && !dns_is_space(*kw_end))
            kw_end++;
        if ((size_t)(kw_end - kw) != 10u ||
            strncmp(kw, "nameserver", 10) != 0)
            continue;
        val = kw_end;
        while (*val != '\0' && dns_is_space(*val))
            val++;
        if (*val == '\0')
            continue;
        val_end = val;
        while (*val_end != '\0' && !dns_is_space(*val_end))
            val_end++;
        *val_end = '\0';
        if (dns_parse_ipv4(val, &ip) != 0 || ip == 0 ||
            ip == 0xFFFFFFFFu)
            continue;
        if (count > 0 && servers[0] == ip)
            dup = 1;
        if (!dup)
            servers[count++] = ip;
    }
    return count;
}

int dns_get_servers(uint32_t servers[2])
{
    csos_netcfg_t cfg;
    int count;

    if (servers == NULL)
        return 0;
    servers[0] = 0;
    servers[1] = 0;
    count = dns_parse_resolv_conf(servers);
    if (count > 0)
        return count;

    if (netcfg_get(&cfg) != 0)
        return 0;
    if (cfg.dns1 != 0)
        servers[count++] = cfg.dns1;
    if (cfg.dns2 != 0 && (count == 0 || cfg.dns2 != servers[0]))
    {
        if (count < 2)
            servers[count++] = cfg.dns2;
    }
    return count;
}

static int dns_lookup_hosts(const char *name, csos_dns_result_t *out)
{
    char buf[2048];
    char *p;
    int found = 0;

    if (dns_read_text(DNS_HOSTS_PATH, buf, sizeof(buf)) < 0)
        return 0;
    p = buf;
    while (*p != '\0' && out->addr_count < DNS_MAX_ADDRS)
    {
        char *line = p;
        char *hash;
        char *save = NULL;
        char *tok;
        uint32_t ip;
        int matched = 0;

        while (*p != '\0' && *p != '\n')
            p++;
        if (*p == '\n')
            *p++ = '\0';
        hash = strchr(line, '#');
        if (hash != NULL)
            *hash = '\0';
        tok = strtok_r(line, " \t\r", &save);
        if (tok == NULL)
            continue;
        if (dns_parse_ipv4(tok, &ip) != 0 || ip == 0xFFFFFFFFu)
            continue;
        if (ip == 0)
            continue;
        while ((tok = strtok_r(NULL, " \t\r", &save)) != NULL)
        {
            if (dns_name_ieq(tok, name))
            {
                matched = 1;
                break;
            }
        }
        if (matched)
        {
            dns_result_add_addr(out, name, ip, 0);
            found = 1;
        }
    }
    return found;
}

static dns_cache_entry_t *dns_cache_find(const char *norm)
{
    uint32_t i;

    for (i = 0; i < DNS_CACHE_MAX; i++)
    {
        if (g_dns_cache[i].used &&
            strcmp(g_dns_cache[i].name, norm) == 0)
            return &g_dns_cache[i];
    }
    return NULL;
}

static dns_cache_entry_t *dns_cache_slot(const char *norm)
{
    dns_cache_entry_t *slot = dns_cache_find(norm);
    dns_cache_entry_t *oldest = NULL;
    uint32_t i;

    if (slot != NULL)
        return slot;
    for (i = 0; i < DNS_CACHE_MAX; i++)
    {
        if (!g_dns_cache[i].used)
            return &g_dns_cache[i];
        if (oldest == NULL ||
            g_dns_cache[i].expire_ms < oldest->expire_ms)
            oldest = &g_dns_cache[i];
    }
    return oldest;
}

static void dns_cache_store(const char *name, const csos_dns_result_t *res)
{
    char norm[DNS_NAME_MAX];
    uint32_t i;
    uint32_t min_ttl = 0;
    int have_ttl = 0;
    dns_cache_entry_t *slot;
    unsigned long long now;

    if (dns_normalize_name(name, norm, sizeof(norm)) != 0)
        return;
    for (i = 0; i < res->addr_count; i++)
    {
        uint32_t t = res->addrs[i].ttl_sec;

        if (!have_ttl || t < min_ttl)
        {
            min_ttl = t;
            have_ttl = 1;
        }
    }
    for (i = 0; i < res->cname_count; i++)
    {
        uint32_t t = res->cnames[i].ttl_sec;

        if (!have_ttl || t < min_ttl)
        {
            min_ttl = t;
            have_ttl = 1;
        }
    }
    if (!have_ttl || min_ttl == 0)
        return;

    slot = dns_cache_slot(norm);
    if (slot == NULL)
        return;
    now = dns_now_ms();
    memset(slot, 0, sizeof(*slot));
    slot->used = 1;
    slot->negative = 0;
    dns_copy_str(slot->name, DNS_NAME_MAX, norm);
    slot->expire_ms = now + (uint64_t)min_ttl * 1000ull;
    slot->addr_count = (uint8_t)(res->addr_count > DNS_MAX_ADDRS
                                     ? DNS_MAX_ADDRS
                                     : res->addr_count);
    for (i = 0; i < slot->addr_count; i++)
    {
        slot->ip_be[i] = res->addrs[i].ip_be;
        slot->ttl_sec[i] = res->addrs[i].ttl_sec;
    }
}

static void dns_cache_store_negative(const char *name)
{
    char norm[DNS_NAME_MAX];
    dns_cache_entry_t *slot;

    if (dns_normalize_name(name, norm, sizeof(norm)) != 0)
        return;
    slot = dns_cache_slot(norm);
    if (slot == NULL)
        return;
    memset(slot, 0, sizeof(*slot));
    slot->used = 1;
    slot->negative = 1;
    dns_copy_str(slot->name, DNS_NAME_MAX, norm);
    slot->expire_ms = dns_now_ms() + (uint64_t)DNS_NEG_TTL_SEC * 1000ull;
}

/* 返回 1=正缓存命中，0=未命中，-1=负缓存命中（errno=ENOENT）。 */
static int dns_cache_lookup(const char *name, csos_dns_result_t *out)
{
    char norm[DNS_NAME_MAX];
    dns_cache_entry_t *slot;
    uint32_t i;

    if (dns_normalize_name(name, norm, sizeof(norm)) != 0)
        return 0;
    slot = dns_cache_find(norm);
    if (slot == NULL)
        return 0;
    if (dns_now_ms() >= slot->expire_ms)
    {
        slot->used = 0;
        return 0;
    }
    if (slot->negative)
    {
        errno = ENOENT;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->addr_count = slot->addr_count;
    for (i = 0; i < slot->addr_count; i++)
    {
        dns_copy_str(out->addrs[i].name, DNS_NAME_MAX, norm);
        out->addrs[i].ip_be = slot->ip_be[i];
        out->addrs[i].ttl_sec = slot->ttl_sec[i];
    }
    return 1;
}

void dns_cache_clear(void)
{
    memset(g_dns_cache, 0, sizeof(g_dns_cache));
}

static void dns_make_addr(struct sockaddr_in *sa, uint32_t ip_be,
                          uint16_t port_host)
{
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons(port_host);
    sa->sin_addr.s_addr = htonl(ip_be);
}

static void dns_close_keep_errno(int fd, int e)
{
    close(fd);
    errno = e;
}

static int dns_udp_exchange(uint32_t server_ip, const uint8_t *query,
                            size_t qlen, uint16_t id,
                            csos_dns_result_t *out)
{
    int fd;
    struct sockaddr_in dst;
    uint8_t resp[DNS_MAX_RESPONSE];
    unsigned long long deadline;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    dns_make_addr(&dst, server_ip, DNS_PORT);
    if (sendto(fd, query, qlen, 0, (const struct sockaddr *)&dst,
               sizeof(dst)) < 0)
    {
        int e = errno;

        dns_close_keep_errno(fd, e);
        return -1;
    }

    deadline = dns_now_ms() + DNS_UDP_TIMEOUT_MS;
    while (dns_now_ms() < deadline)
    {
        struct sockaddr_in src;
        socklen_t slen = sizeof(src);
        ssize_t n;

        errno = 0;
        n = recvfrom(fd, resp, sizeof(resp), 0,
                     (struct sockaddr *)&src, &slen);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                sleep(5);
                continue;
            }
            continue;
        }
        if (slen < sizeof(struct sockaddr_in) ||
            src.sin_family != AF_INET)
            continue;
        if (ntohl(src.sin_addr.s_addr) != server_ip ||
            ntohs(src.sin_port) != DNS_PORT)
            continue;
        if (n < (ssize_t)DNS_HDR_LEN || dns_rd16(resp) != id)
            continue;
        if (dns_parse_response_all(resp, (size_t)n, id, out) == 0)
        {
            close(fd);
            return 0;
        }
        {
            int e = errno;

            if (e == ENOENT || e == EIO || e == EMSGSIZE || e == EBADMSG)
            {
                dns_close_keep_errno(fd, e);
                return -1;
            }
        }
    }
    dns_close_keep_errno(fd, ETIMEDOUT);
    return -1;
}

static int dns_recv_exact(int fd, uint8_t *buf, size_t len)
{
    size_t got = 0;

    while (got < len)
    {
        ssize_t n = recv(fd, buf + got, len - got, 0);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
        {
            errno = EIO;
            return -1;
        }
        got += (size_t)n;
    }
    return 0;
}

static int dns_tcp_exchange(uint32_t server_ip, const uint8_t *query,
                            size_t qlen, uint16_t id,
                            csos_dns_result_t *out)
{
    int fd;
    struct sockaddr_in dst;
    uint8_t msg[DNS_MAX_QUERY + 2u];
    uint8_t resp[DNS_MAX_RESPONSE];
    uint8_t lenbuf[2];
    uint16_t total;
    size_t sent = 0;
    int e;

    if (qlen + 2u > sizeof(msg))
    {
        errno = EMSGSIZE;
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    dns_make_addr(&dst, server_ip, DNS_PORT);
    if (connect(fd, (const struct sockaddr *)&dst, sizeof(dst)) != 0)
    {
        e = errno;
        dns_close_keep_errno(fd, e);
        return -1;
    }

    msg[0] = (uint8_t)(qlen >> 8);
    msg[1] = (uint8_t)qlen;
    memcpy(msg + 2, query, qlen);
    while (sent < qlen + 2u)
    {
        ssize_t n = send(fd, msg + sent, qlen + 2u - sent, 0);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            e = errno;
            dns_close_keep_errno(fd, e);
            return -1;
        }
        if (n == 0)
        {
            dns_close_keep_errno(fd, EIO);
            return -1;
        }
        sent += (size_t)n;
    }

    if (dns_recv_exact(fd, lenbuf, 2) != 0)
    {
        e = errno;
        dns_close_keep_errno(fd, e);
        return -1;
    }
    total = (uint16_t)(((uint16_t)lenbuf[0] << 8) | lenbuf[1]);
    if (total < DNS_HDR_LEN || total > sizeof(resp))
    {
        dns_close_keep_errno(fd, EMSGSIZE);
        return -1;
    }
    if (dns_recv_exact(fd, resp, total) != 0)
    {
        e = errno;
        dns_close_keep_errno(fd, e);
        return -1;
    }
    close(fd);
    return dns_parse_response_all(resp, total, id, out);
}

static int dns_query_server(uint32_t server_ip, const char *name,
                            csos_dns_result_t *out)
{
    uint8_t query[DNS_MAX_QUERY];
    int attempt;
    int last_err = ETIMEDOUT;

    for (attempt = 0; attempt < DNS_MAX_ATTEMPTS; attempt++)
    {
        uint16_t id = dns_next_id();
        int qlen = dns_build_query(name, id, query, sizeof(query));
        int e;

        if (qlen < 0)
            return -1;
        if (dns_udp_exchange(server_ip, query, (size_t)qlen, id, out) == 0)
            return 0;
        e = errno;
        if (e == EMSGSIZE)
        {
            if (dns_tcp_exchange(server_ip, query, (size_t)qlen, id,
                                 out) == 0)
                return 0;
            e = errno;
        }
        if (e == ENOENT)
        {
            errno = ENOENT;
            return -1;
        }
        last_err = e;
        if (e == ENETUNREACH || e == ENODEV || e == EBADF || e == EINVAL)
            break;
    }
    errno = last_err;
    return -1;
}

int dns_query(const char *name, csos_dns_result_t *out)
{
    uint32_t servers[2];
    int nservers;
    int i;
    int last_err = ETIMEDOUT;

    if (name == NULL || out == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    nservers = dns_get_servers(servers);
    if (nservers == 0)
    {
        errno = ENETUNREACH;
        return -1;
    }
    for (i = 0; i < nservers; i++)
    {
        if (dns_query_server(servers[i], name, out) == 0)
            return 0;
        last_err = errno;
        if (last_err == ENOENT || last_err == EINVAL ||
            last_err == ENOSPC)
            return -1;
    }
    errno = last_err;
    return -1;
}

int dns_resolve_ex(const char *name, csos_dns_result_t *out)
{
    char norm[DNS_NAME_MAX];
    uint32_t ip;
    int r;

    if (name == NULL || out == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    memset(out, 0, sizeof(*out));
    if (dns_parse_ipv4(name, &ip) == 0)
    {
        if (ip == 0 || ip == 0xFFFFFFFFu)
        {
            errno = EINVAL;
            return -1;
        }
        dns_copy_str(out->addrs[0].name, DNS_NAME_MAX, name);
        out->addrs[0].ip_be = ip;
        out->addrs[0].ttl_sec = 0;
        out->addr_count = 1;
        return 0;
    }
    if (dns_normalize_name(name, norm, sizeof(norm)) != 0)
    {
        errno = EINVAL;
        return -1;
    }
    if (dns_lookup_hosts(name, out) > 0)
        return 0;
    r = dns_cache_lookup(name, out);
    if (r < 0)
        return -1;
    if (r > 0)
        return 0;
    if (dns_query(name, out) != 0)
    {
        int e = errno;

        if (e == ENOENT)
            dns_cache_store_negative(name);
        errno = e;
        return -1;
    }
    dns_cache_store(name, out);
    return 0;
}

int dns_resolve(const char *name, uint32_t *ip_be)
{
    csos_dns_result_t res;

    if (ip_be == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    if (dns_resolve_ex(name, &res) != 0)
        return -1;
    *ip_be = res.addrs[0].ip_be;
    return 0;
}
