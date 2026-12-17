#include <stdint.h>
#include <stddef.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/icmp.h>
#include <kernel/net/udp.h>
#include <kernel/net/tcp.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/netdev.h>

/* ---- 字节序与校验和 ---- */

uint16_t net_rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t net_rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

void net_wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

void net_wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* 反码加法：init 传 0 时可直接判断收到报文的校验和是否为 0 */
uint16_t net_checksum(const uint8_t *p, uint32_t len, uint16_t init)
{
    uint32_t sum = init;

    while (len >= 2)
    {
        sum += ((uint32_t)p[0] << 8) | (uint32_t)p[1];
        p += 2;
        len -= 2;
    }
    if (len != 0)
        sum += (uint32_t)p[0] << 8;
    while ((sum >> 16) != 0)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

/* ---- 发送 ---- */

static int ipv4_method_fill_frame(cs_ipv4_t *self, uint8_t *f, uint32_t cap,
                                  const uint8_t src_mac[6],
                                  const uint8_t dst_mac[6], uint32_t src_ip,
                                  uint32_t dst_ip, uint16_t ip_id,
                                  uint8_t proto, uint8_t ttl,
                                  uint16_t payload_len)
{
    uint32_t total;
    uint32_t frame_len;
    uint32_t i;

    (void)self;
    if (f == NULL || src_mac == NULL || dst_mac == NULL ||
        cap < ETH_MIN_FRAME_LEN)
        return -1;
    total = IPV4_HDR_LEN + (uint32_t)payload_len;
    if (total > 0xFFFFu)
        return -1;
    frame_len = ETH_HDR_LEN + total;
    if (frame_len < ETH_MIN_FRAME_LEN)
        frame_len = ETH_MIN_FRAME_LEN;
    if (frame_len > cap)
        return -1;

    for (i = 0; i < 6; i++)
    {
        f[i] = dst_mac[i];
        f[6 + i] = src_mac[i];
    }
    net_wr16(f + 12, ETH_TYPE_IPV4);
    f[14] = 0x45; /* IPv4，无选项 */
    f[15] = 0x00;
    net_wr16(f + 16, (uint16_t)total);
    net_wr16(f + 18, ip_id);
    net_wr16(f + 20, 0x0000u);
    f[22] = ttl;
    f[23] = proto;
    net_wr16(f + 24, 0x0000u);
    net_wr32(f + 26, src_ip);
    net_wr32(f + 30, dst_ip);
    net_wr16(f + 24, net_checksum(f + 14, IPV4_HDR_LEN, 0));
    for (i = ETH_HDR_LEN + total; i < frame_len; i++)
        f[i] = 0x00u; /* 垫到最小帧长 */
    return (int)frame_len;
}

static void ipv4_method_reply_inplace(cs_ipv4_t *self, uint8_t *f,
                                      uint8_t ihl, uint8_t ttl)
{
    uint32_t tmp = net_rd32(f + 26);

    (void)self;
    net_wr32(f + 26, net_rd32(f + 30));
    net_wr32(f + 30, tmp);
    f[22] = ttl;
    net_wr16(f + 24, 0x0000u);
    net_wr16(f + 24, net_checksum(f + 14, ihl, 0));
}

/* ---- 接收 ---- */

static void ipv4_method_on_frame(cs_ipv4_t *self, netdev_t *dev, uint8_t *f,
                                 uint64_t n, uint64_t rx_us)
{
    uint8_t ver_ihl;
    uint8_t ihl;
    uint8_t ttl;
    uint16_t total;
    uint32_t src;
    uint32_t dst;

    (void)self;
    if (dev == NULL || f == NULL || n < ETH_HDR_LEN + IPV4_HDR_LEN)
        return;
    ver_ihl = f[14];
    if ((ver_ihl >> 4) != 4 || (ver_ihl & 0x0Fu) != 5)
        return; /* 不支持 IP 选项 */
    ihl = (uint8_t)((ver_ihl & 0x0Fu) * 4u);
    total = net_rd16(f + 16);
    if (total < ihl || (uint64_t)(ETH_HDR_LEN + total) > n)
        return;
    if (net_checksum(f + 14, ihl, 0) != 0)
        return;
    if ((net_rd16(f + 20) & 0x3FFFu) != 0)
        return; /* 分片一律不收 */
    dst = net_rd32(f + 30);
    if (dst != netcfg_our_ip() && dst != 0xFFFFFFFFu &&
        !dhcp_accept_ipv4_dst(dst))
        return;
    src = net_rd32(f + 26);
    ttl = f[22];
    if (f[23] == IPV4_PROTO_ICMP)
    {
        g_icmp.input(&g_icmp, dev, f, src, ETH_HDR_LEN + ihl,
                     (uint16_t)(total - ihl), ttl, total, rx_us);
    }
    else if (f[23] == IPV4_PROTO_UDP)
    {
        udp_on_frame(dev, f, src, dst, ETH_HDR_LEN + ihl,
                     (uint16_t)(total - ihl));
    }
    else if (f[23] == IPV4_PROTO_TCP)
    {
        tcp_on_frame(dev, f, src, (uint16_t)(ETH_HDR_LEN + ihl),
                     (uint16_t)(total - ihl));
    }
}

void cs_ipv4_init(cs_ipv4_t *self)
{
    self->fill_frame = ipv4_method_fill_frame;
    self->reply_inplace = ipv4_method_reply_inplace;
    self->input = ipv4_method_on_frame;
}

int ipv4_fill_frame(uint8_t *f, uint32_t cap, const uint8_t src_mac[6],
                    const uint8_t dst_mac[6], uint32_t src_ip,
                    uint32_t dst_ip, uint16_t ip_id, uint8_t proto,
                    uint8_t ttl, uint16_t payload_len)
{
    return g_ipv4.fill_frame(&g_ipv4, f, cap, src_mac, dst_mac, src_ip,
                             dst_ip, ip_id, proto, ttl, payload_len);
}

void ipv4_reply_inplace(uint8_t *f, uint8_t ihl, uint8_t ttl)
{
    g_ipv4.reply_inplace(&g_ipv4, f, ihl, ttl);
}

void ipv4_on_frame(netdev_t *dev, uint8_t *f, uint64_t n, uint64_t rx_us)
{
    g_ipv4.input(&g_ipv4, dev, f, n, rx_us);
}
