#include <stdint.h>
#include <stddef.h>
#include <abi.h>
#include <icmp.h>
#include <kernel/net/icmp.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/arp.h>
#include <kernel/net/net_input.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>
#include <kernel/serial.h>
#include <kernel/tsc.h>
#include <kernel/spinlock.h>

static void icmp_method_init(cs_icmp_t *self)
{
    uint64_t flags = spin_lock_irqsave(&self->lock);

    kernel_memset(&self->slot, 0, (uint32_t)sizeof(self->slot));
    self->ping_seq = 0;
    self->ip_id = 0;
    spin_unlock_irqrestore(&self->lock, flags);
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

static void icmp_recv_echo_reply(cs_icmp_t *self, uint32_t src_ip,
                                 uint16_t id, uint16_t seq, uint8_t ttl,
                                 uint16_t bytes, uint64_t rx_us)
{
    uint64_t flags = spin_lock_irqsave(&self->lock);

    if (self->slot.pending && !self->slot.got &&
        id == self->slot.id && seq == self->slot.seq &&
        src_ip == self->slot.dst_ip)
    {
        self->slot.rtt_us = rx_us > self->slot.sent_us
                                ? (uint32_t)(rx_us - self->slot.sent_us)
                                : 0u;
        self->slot.ttl = ttl;
        self->slot.bytes = bytes;
        self->slot.got = 1;
    }
    spin_unlock_irqrestore(&self->lock, flags);
}

static void icmp_abort(cs_icmp_t *self)
{
    uint64_t flags = spin_lock_irqsave(&self->lock);

    self->slot.pending = 0;
    self->slot.got = 0;
    spin_unlock_irqrestore(&self->lock, flags);
}

static void icmp_method_on_frame(cs_icmp_t *self, netdev_t *dev, uint8_t *f,
                                 uint32_t src_ip, uint16_t icmp_off,
                                 uint16_t icmp_len, uint8_t ttl,
                                 uint16_t total_len, uint64_t rx_us)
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
        icmp_recv_echo_reply(self, src_ip, id, seq, ttl, icmp_len, rx_us);
}

/* ---- 主动：发一次 echo request 并等 reply ---- */

static int icmp_method_ping(cs_icmp_t *self, netdev_t *dev, uint32_t dst_ip,
                            uint32_t timeout_ms, csos_pingres_t *out)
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

    flags = spin_lock_irqsave(&self->lock);
    if (self->slot.pending)
    {
        spin_unlock_irqrestore(&self->lock, flags);
        return -EBUSY;
    }

    seq = self->ping_seq++;
    self->slot.id = ICMP_ECHO_ID;
    self->slot.seq = seq;
    self->slot.dst_ip = dst_ip;
    self->slot.sent_us = 0;
    self->slot.rtt_us = 0;
    self->slot.bytes = 0;
    self->slot.ttl = 0;
    self->slot.got = 0;
    self->slot.pending = 1;
    spin_unlock_irqrestore(&self->lock, flags);

    kernel_memset(icmp, 0, icmp_len);
    icmp[0] = ICMP_ECHO_REQUEST;
    net_wr16(icmp + 4, ICMP_ECHO_ID);
    net_wr16(icmp + 6, seq);
    for (i = 0; i < ICMP_ECHO_PAYLOAD_LEN; i++)
        icmp[ICMP_ECHO_HDR_LEN + i] = (uint8_t)(0x20u + i);
    net_wr16(icmp + 2, net_checksum(icmp, icmp_len, 0));

    frame_len = ipv4_fill_frame(frame, sizeof(frame), dev->mac, mac,
                                netcfg_our_ip(), dst_ip, self->ip_id++,
                                IPV4_PROTO_ICMP, NETCFG_IP_TTL, icmp_len);
    if (frame_len < 0)
    {
        icmp_abort(self);
        return -EIO;
    }

    flags = spin_lock_irqsave(&self->lock);
    self->slot.sent_us = monotonic_us(); /* 紧邻实际发送 */
    spin_unlock_irqrestore(&self->lock, flags);

    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
    {
        icmp_abort(self);
        return -EIO;
    }

    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    start = monotonic_us();
    for (;;)
    {
        net_input_tick(dev);

        flags = spin_lock_irqsave(&self->lock);
        if (self->slot.got)
        {
            out->ip = self->slot.dst_ip;
            out->rtt_us = self->slot.rtt_us;
            out->seq = seq;
            out->bytes = self->slot.bytes;
            out->ttl = self->slot.ttl;
            self->slot.pending = 0;
            self->slot.got = 0;
            spin_unlock_irqrestore(&self->lock, flags);
            return 0;
        }
        spin_unlock_irqrestore(&self->lock, flags);

        if (monotonic_us() - start >= (uint64_t)timeout_ms * 1000ull)
            break;
        __asm__ volatile("pause");
    }

    icmp_abort(self);
    log_failure("ICMP", "ping timeout after %u ms\n", timeout_ms);
    return -ETIMEDOUT;
}

void cs_icmp_init(cs_icmp_t *self)
{
    spin_lock_init(&self->lock);
    self->init = icmp_method_init;
    self->input = icmp_method_on_frame;
    self->ping = icmp_method_ping;
    self->init(self);
}

void icmp_init(void)
{
    g_icmp.init(&g_icmp);
}

void icmp_on_frame(netdev_t *dev, uint8_t *f, uint32_t src_ip,
                   uint16_t icmp_off, uint16_t icmp_len,
                   uint8_t ttl, uint16_t total_len, uint64_t rx_us)
{
    g_icmp.input(&g_icmp, dev, f, src_ip, icmp_off, icmp_len, ttl,
                 total_len, rx_us);
}

int icmp_ping(netdev_t *dev, uint32_t dst_ip, uint32_t timeout_ms,
              csos_pingres_t *out)
{
    return g_icmp.ping(&g_icmp, dev, dst_ip, timeout_ms, out);
}
