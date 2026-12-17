#include <stdint.h>
#include <stddef.h>
#include <abi.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/netcfg.h>
#include <kernel/fs/vfs.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

#define NETCFG_PATH "/etc/network.conf"
#define NETCFG_BUF_MAX 512u

static csos_netcfg_t g_netcfg = {
    NETCFG_DEFAULT_IP, NETCFG_DEFAULT_MASK, NETCFG_DEFAULT_GW,
    0, 0, 0, {0, 0, 0}};
static spinlock_t g_netcfg_lock = SPINLOCK_INIT;

static void netcfg_defaults(csos_netcfg_t *c)
{
    kernel_memset(c, 0, (uint32_t)sizeof(*c));
    c->ip = NETCFG_DEFAULT_IP;
    c->mask = NETCFG_DEFAULT_MASK;
    c->gw = NETCFG_DEFAULT_GW;
    c->dhcp = 0;
}

/* 掩码必须非零且高位连续（如 255.255.255.0）。 */
static int mask_ok(uint32_t m)
{
    uint32_t inv;

    if (m == 0)
        return 0;
    inv = ~m;
    return (inv & (inv + 1u)) == 0;
}

/* 严格解析 a.b.c.d，成功返回 0 并写大端序结果。 */
static int parse_ipv4(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    uint32_t part = 0;
    uint32_t digits = 0;
    uint32_t parts = 0;

    if (s == NULL || out == NULL || *s == '\0')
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
    *out = v;
    return 0;
}

static int netcfg_validate(const csos_netcfg_t *c)
{
    if (c == NULL)
        return -1;
    if (c->dhcp > 1)
        return -1;
    if (c->ip == 0 || c->ip == 0xFFFFFFFFu)
        return -1;
    if (!mask_ok(c->mask))
        return -1;
    if (c->gw != 0)
    {
        if (c->gw == 0xFFFFFFFFu)
            return -1;
        if ((c->gw & c->mask) != (c->ip & c->mask))
            return -1; /* 网关必须在本网段，否则无法 ARP */
        if (c->gw == c->ip)
            return -1;
    }
    return 0;
}

static void trim_end(char *s)
{
    char *e = s + kernel_strlen(s);

    while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
        *--e = '\0';
}

/* 解析 k=v 文本；成功 0，非法 -1。DNS 主机名只记录并忽略。 */
static int load_text(char *buf, csos_netcfg_t *out)
{
    csos_netcfg_t cfg;
    char *p = buf;
    int rc = 0;

    netcfg_defaults(&cfg);
    while (*p != '\0')
    {
        char *line = p;
        char *eol = p;
        char *eq;
        char *key;
        char *val;

        while (*eol != '\0' && *eol != '\n')
            eol++;
        if (*eol == '\n')
        {
            *eol = '\0';
            p = eol + 1;
        }
        else
        {
            p = eol;
        }
        while (*line == ' ' || *line == '\t')
            line++;
        trim_end(line);
        if (*line == '\0' || *line == '#')
            continue;

        eq = line;
        while (*eq != '\0' && *eq != '=')
            eq++;
        if (*eq != '=')
            continue; /* 无等号的行忽略 */
        *eq = '\0';
        key = line;
        val = eq + 1;
        trim_end(key);
        while (*val == ' ' || *val == '\t')
            val++;
        trim_end(val);

        if (kernel_strcmp(key, "dhcp") == 0)
        {
            if (kernel_strcmp(val, "1") == 0)
                cfg.dhcp = 1;
            else if (kernel_strcmp(val, "0") == 0)
                cfg.dhcp = 0;
            else
            {
                log_failure("NETCFG", "bad dhcp='%s'\n", val);
                rc = -1;
            }
        }
        else if (kernel_strcmp(key, "ip") == 0)
        {
            if (parse_ipv4(val, &cfg.ip) != 0)
            {
                log_failure("NETCFG", "bad ip='%s'\n", val);
                rc = -1;
            }
        }
        else if (kernel_strcmp(key, "mask") == 0)
        {
            if (parse_ipv4(val, &cfg.mask) != 0)
            {
                log_failure("NETCFG", "bad mask='%s'\n", val);
                rc = -1;
            }
        }
        else if (kernel_strcmp(key, "gw") == 0)
        {
            if (*val == '\0')
            {
                cfg.gw = 0;
            }
            else if (parse_ipv4(val, &cfg.gw) != 0)
            {
                log_failure("NETCFG", "bad gw='%s'\n", val);
                rc = -1;
            }
        }
        else if (kernel_strcmp(key, "dns1") == 0 ||
                 kernel_strcmp(key, "dns2") == 0)
        {
            uint32_t dns = 0;

            if (*val != '\0' && parse_ipv4(val, &dns) != 0)
            {
                /* 客户端解析器阶段前只接受 IPv4，主机名忽略。 */
                log_failure("NETCFG", "ignore dns %s='%s'\n", key, val);
                dns = 0;
            }
            if (dns == 0xFFFFFFFFu)
                dns = 0;
            if (kernel_strcmp(key, "dns1") == 0)
                cfg.dns1 = dns;
            else
                cfg.dns2 = dns;
        }
        /* "mode" 等未知键忽略 */
    }

    if (rc == 0 && netcfg_validate(&cfg) != 0)
    {
        log_failure("NETCFG", "config rejected by validation\n");
        rc = -1;
    }
    if (rc == 0)
        *out = cfg;
    return rc;
}

/* 返回 0=已加载，1=文件不存在，-1=读取或解析失败。 */
static int read_conf(csos_netcfg_t *out)
{
    vfs_file_t *f = NULL;
    char buf[NETCFG_BUF_MAX];
    uint64_t used = 0;
    int rc;

    rc = vfs_open(NETCFG_PATH, VFS_O_RDONLY, &f);
    if (rc == VFS_ERR_NOENT)
        return 1;
    if (rc != VFS_OK)
    {
        log_failure("NETCFG", "open %s rc=%d\n", NETCFG_PATH, rc);
        return -1;
    }
    while (used < sizeof(buf) - 1u)
    {
        int64_t n = vfs_read(f, buf + used, sizeof(buf) - 1u - used);

        if (n <= 0)
            break;
        used += (uint64_t)n;
    }
    vfs_close(f);
    buf[used] = '\0';
    return load_text(buf, out);
}

void netcfg_init(void)
{
    csos_netcfg_t cfg;
    uint64_t flags;
    int rc;

    netcfg_defaults(&cfg);
    rc = read_conf(&cfg);
    if (rc < 0)
    {
        log_failure("NETCFG", "%s invalid, using defaults\n", NETCFG_PATH);
        netcfg_defaults(&cfg);
    }
    else if (rc > 0)
    {
        log_success("NETCFG", "%s not found, using defaults\n", NETCFG_PATH);
    }

    flags = spin_lock_irqsave(&g_netcfg_lock);
    g_netcfg = cfg;
    spin_unlock_irqrestore(&g_netcfg_lock, flags);

    log_success("NETCFG", "ip=%u.%u.%u.%u mask=%u.%u.%u.%u gw=%u.%u.%u.%u dhcp=%u\n",
                (unsigned)((cfg.ip >> 24) & 0xFFu), (unsigned)((cfg.ip >> 16) & 0xFFu),
                (unsigned)((cfg.ip >> 8) & 0xFFu), (unsigned)(cfg.ip & 0xFFu),
                (unsigned)((cfg.mask >> 24) & 0xFFu), (unsigned)((cfg.mask >> 16) & 0xFFu),
                (unsigned)((cfg.mask >> 8) & 0xFFu), (unsigned)(cfg.mask & 0xFFu),
                (unsigned)((cfg.gw >> 24) & 0xFFu), (unsigned)((cfg.gw >> 16) & 0xFFu),
                (unsigned)((cfg.gw >> 8) & 0xFFu), (unsigned)(cfg.gw & 0xFFu),
                (unsigned)cfg.dhcp);
}

void netcfg_get(csos_netcfg_t *out)
{
    uint64_t flags;

    if (out == NULL)
        return;
    flags = spin_lock_irqsave(&g_netcfg_lock);
    *out = g_netcfg;
    spin_unlock_irqrestore(&g_netcfg_lock, flags);
}

int netcfg_apply(const csos_netcfg_t *in)
{
    uint64_t flags;

    if (netcfg_validate(in) != 0)
        return -EINVAL;
    if (!in->dhcp)
        dhcp_stop();
    flags = spin_lock_irqsave(&g_netcfg_lock);
    g_netcfg = *in;
    spin_unlock_irqrestore(&g_netcfg_lock, flags);
    return 0;
}

uint32_t netcfg_our_ip(void)
{
    uint64_t flags = spin_lock_irqsave(&g_netcfg_lock);
    uint32_t v = g_netcfg.ip;

    spin_unlock_irqrestore(&g_netcfg_lock, flags);
    return v;
}

uint32_t netcfg_netmask(void)
{
    uint64_t flags = spin_lock_irqsave(&g_netcfg_lock);
    uint32_t v = g_netcfg.mask;

    spin_unlock_irqrestore(&g_netcfg_lock, flags);
    return v;
}

uint32_t netcfg_gateway(void)
{
    uint64_t flags = spin_lock_irqsave(&g_netcfg_lock);
    uint32_t v = g_netcfg.gw;

    spin_unlock_irqrestore(&g_netcfg_lock, flags);
    return v;
}

int netcfg_next_hop(uint32_t dst_be, uint32_t *hop_be)
{
    uint64_t flags;
    uint32_t ip;
    uint32_t mask;
    uint32_t gw;

    if (hop_be == NULL)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_netcfg_lock);
    ip = g_netcfg.ip;
    mask = g_netcfg.mask;
    gw = g_netcfg.gw;
    spin_unlock_irqrestore(&g_netcfg_lock, flags);

    if ((dst_be & mask) == (ip & mask))
    {
        *hop_be = dst_be;
        return 0;
    }
    if (gw != 0)
    {
        *hop_be = gw;
        return 0;
    }
    return -ENETUNREACH;
}
