#include <stdint.h>
#include <stddef.h>
#include <abi.h>
#include <icmp.h>
#include <kernel/net/icmp.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/arp.h>
#include <kernel/net/net_input.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>
#include <kernel/serial.h>
#include <kernel/tsc.h>
#include <kernel/spinlock.h>

/* 同一时刻只允许一个在途 ping；结果由滴答或等待循环 whoever 先收到都写这里 */
typedef struct ping_slot
{
    uint16_t id;
    uint16_t seq;
    uint32_t dst_ip;
    uint64_t sent_us;
    uint32_t rtt_us;
    uint16_t bytes;
    uint8_t ttl;
    uint8_t pending;
    uint8_t got;
} ping_slot_t;

static ping_slot_t g_ping;
static spinlock_t g_ping_lock = SPINLOCK_INIT;
static uint16_t g_ping_seq;
static uint16_t g_ip_id;

void icmp_init(void)
{
    uint64_t flags = spin_lock_irqsave(&g_ping_lock);

    kernel_memset(&g_ping, 0, (uint32_t)sizeof(g_ping));
    g_ping_seq = 0;
    g_ip_id = 0;
    spin_unlock_irqrestore(&g_ping_lock, flags);
}

/* ---- 被动：echo request 原地改成 echo reply ---- */

static void icmp_send_echo_reply(netdev_t *dev, uint8_t *f,
                                 uint16_t icmp_off, uint16_t icmp_len,
                                 uint16_t total_len)
{
    uint32_t frame_len;
    uint32_t i;

    if (dev == NULL)
        return;
    for (i = 0; i < 6; i++)
        f[i] = f[6 + i]; /* 目的 = 原源 MAC */
    for (i = 0; i < 6; i++)
        f[6 + i] = dev->mac[i];
    ipv4_reply_inplace(f, IPV4_HDR_LEN, NETCFG_IP_TTL);
    f[icmp_off] = ICMP_ECHO_REPLY;
    net_wr16(f + icmp_off + 2, 0x0000u);
    net_wr16(f + icmp_off + 2,
             net_checksum(f + icmp_off, icmp_len, 0));
    frame_len = ETH_HDR_LEN + total_len;
    if (frame_len < ETH_MIN_FRAME_LEN)
    {
        for (i = frame_len; i < ETH_MIN_FRAME_LEN; i++)
            f[i] = 0x00u;
        frame_len = ETH_MIN_FRAME_LEN;
    }
    if (net_send_frame(dev, f, frame_len) < 0)
        log_failure("ICMP", "echo reply send failed\n");
}

/* ---- 主动：echo reply 记账 ---- */

static void icmp_recv_echo_reply(uint32_t src_ip, uint16_t id, uint16_t seq,
                                 uint8_t ttl, uint16_t bytes,
                                 uint64_t rx_us)
{
    uint64_t flags = spin_lock_irqsave(&g_ping_lock);

    if (g_ping.pending && !g_ping.got && id == g_ping.id &&
        seq == g_ping.seq && src_ip == g_ping.dst_ip)
    {
        g_ping.rtt_us = rx_us > g_ping.sent_us
                            ? (uint32_t)(rx_us - g_ping.sent_us)
                            : 0u;
        g_ping.ttl = ttl;
        g_ping.bytes = bytes;
        g_ping.got = 1;
    }
    spin_unlock_irqrestore(&g_ping_lock, flags);
}

static void icmp_abort(void)
{
    uint64_t flags = spin_lock_irqsave(&g_ping_lock);

    g_ping.pending = 0;
    g_ping.got = 0;
    spin_unlock_irqrestore(&g_ping_lock, flags);
}

void icmp_on_frame(netdev_t *dev, uint8_t *f, uint32_t src_ip,
                   uint16_t icmp_off, uint16_t icmp_len,
                   uint8_t ttl, uint16_t total_len, uint64_t rx_us)
{
    uint8_t type;
    uint8_t code;
    uint16_t id;
    uint16_t seq;

    if (f == NULL || icmp_len < ICMP_ECHO_HDR_LEN ||
        (uint32_t)icmp_off + icmp_len > NET_FRAME_MAX)
        return;
    if (net_checksum(f + icmp_off, icmp_len, 0) != 0)
        return;
    type = f[icmp_off];
    code = f[icmp_off + 1];
    if (code != 0)
        return;
    id = net_rd16(f + icmp_off + 4);
    seq = net_rd16(f + icmp_off + 6);
    if (type == ICMP_ECHO_REQUEST)
        icmp_send_echo_reply(dev, f, icmp_off, icmp_len, total_len);
    else if (type == ICMP_ECHO_REPLY)
        icmp_recv_echo_reply(src_ip, id, seq, ttl, icmp_len, rx_us);
}

/* ---- 主动：发一次 echo request 并等 reply ---- */

int icmp_ping(netdev_t *dev, uint32_t dst_ip, uint32_t timeout_ms,
              csos_pingres_t *out)
{
    uint8_t frame[128];
    uint8_t mac[6];
    uint32_t hop;
    uint8_t *icmp = frame + ETH_HDR_LEN + IPV4_HDR_LEN;
    uint16_t icmp_len = ICMP_ECHO_HDR_LEN + ICMP_ECHO_PAYLOAD_LEN;
    uint16_t seq;
    uint64_t flags;
    uint64_t start;
    uint32_t i;
    int frame_len;

    if (dev == NULL || out == NULL || timeout_ms == 0)
        return -EINVAL;
    if (netcfg_next_hop(dst_ip, &hop) != 0)
        return -ENETUNREACH;
    if (arp_resolve(dev, hop, mac) != 0)
        return -ENOENT;

    flags = spin_lock_irqsave(&g_ping_lock);
    if (g_ping.pending)
    {
        spin_unlock_irqrestore(&g_ping_lock, flags);
        return -EBUSY;
    }
    seq = g_ping_seq++;
    g_ping.id = ICMP_ECHO_ID;
    g_ping.seq = seq;
    g_ping.dst_ip = dst_ip;
    g_ping.sent_us = 0;
    g_ping.rtt_us = 0;
    g_ping.bytes = 0;
    g_ping.ttl = 0;
    g_ping.got = 0;
    g_ping.pending = 1;
    spin_unlock_irqrestore(&g_ping_lock, flags);

    kernel_memset(icmp, 0, icmp_len);
    icmp[0] = ICMP_ECHO_REQUEST;
    net_wr16(icmp + 4, ICMP_ECHO_ID);
    net_wr16(icmp + 6, seq);
    for (i = 0; i < ICMP_ECHO_PAYLOAD_LEN; i++)
        icmp[ICMP_ECHO_HDR_LEN + i] = (uint8_t)(0x20u + i);
    net_wr16(icmp + 2, net_checksum(icmp, icmp_len, 0));

    frame_len = ipv4_fill_frame(frame, sizeof(frame), dev->mac, mac,
                                netcfg_our_ip(), dst_ip, g_ip_id++,
                                IPV4_PROTO_ICMP, NETCFG_IP_TTL, icmp_len);
    if (frame_len < 0)
    {
        icmp_abort();
        return -EIO;
    }
    flags = spin_lock_irqsave(&g_ping_lock);
    g_ping.sent_us = monotonic_us(); /* 紧邻实际发送 */
    spin_unlock_irqrestore(&g_ping_lock, flags);
    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
    {
        icmp_abort();
        return -EIO;
    }

    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    start = monotonic_us();
    for (;;)
    {
        net_input_tick(dev);
        flags = spin_lock_irqsave(&g_ping_lock);
        if (g_ping.got)
        {
            out->ip = g_ping.dst_ip;
            out->rtt_us = g_ping.rtt_us;
            out->seq = seq;
            out->bytes = g_ping.bytes;
            out->ttl = g_ping.ttl;
            g_ping.pending = 0;
            g_ping.got = 0;
            spin_unlock_irqrestore(&g_ping_lock, flags);
            return 0;
        }
        spin_unlock_irqrestore(&g_ping_lock, flags);
        if (monotonic_us() - start >= (uint64_t)timeout_ms * 1000ull)
            break;
        __asm__ volatile("pause");
    }
    icmp_abort();
    log_failure("ICMP", "ping timeout after %u ms\n", timeout_ms);
    return -ETIMEDOUT;
}
