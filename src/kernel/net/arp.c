#include <stdint.h>
#include <stddef.h>
#include <kernel/net/arp.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/netcfg.h>
#include <kernel/net/netdev.h>
#include <kernel/net/net_input.h>
#include <kernel/string.h>
#include <kernel/timer.h>
#include <kernel/tsc.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <arp.h>

static void arp_build_request(uint8_t *out, const uint8_t *sha,
                              uint32_t spa_be, uint32_t tpa_be)
{
    uint32_t i;

    for (i = 0; i < 6; i++)
        out[i] = 0xFFu;
    for (i = 0; i < 6; i++)
        out[6 + i] = sha[i];
    out[12] = 0x08;
    out[13] = 0x06;
    out[14] = 0x00;
    out[15] = 0x01;
    out[16] = 0x08;
    out[17] = 0x00;
    out[18] = 6;
    out[19] = 4;
    out[20] = 0x00;
    out[21] = 0x01;
    for (i = 0; i < 6; i++)
        out[22 + i] = sha[i];
    out[28] = (uint8_t)(spa_be >> 24);
    out[29] = (uint8_t)(spa_be >> 16);
    out[30] = (uint8_t)(spa_be >> 8);
    out[31] = (uint8_t)spa_be;
    for (i = 0; i < 6; i++)
        out[32 + i] = 0x00u;
    out[38] = (uint8_t)(tpa_be >> 24);
    out[39] = (uint8_t)(tpa_be >> 16);
    out[40] = (uint8_t)(tpa_be >> 8);
    out[41] = (uint8_t)tpa_be;
    for (i = 42; i < ARP_FRAME_LEN; i++)
        out[i] = 0x00u; /* 垫到最小帧长，真网卡会丢 runt */
}

static void arp_method_init(cs_arp_t *self)
{
    uint64_t flags = spin_lock_irqsave(&self->lock);
    uint32_t i;

    for (i = 0; i < ARP_TABLE_SIZE; i++)
        self->entries[i].valid = 0;
    self->victim = 0;
    spin_unlock_irqrestore(&self->lock, flags);
}

static int arp_method_lookup(cs_arp_t *self, uint32_t ip_be,
                             uint8_t mac_out[6])
{
    uint64_t flags;
    uint32_t i;
    uint64_t now;
    int r = -1;

    if (mac_out == NULL)
        return -1;

    now = uptime_ms();
    flags = spin_lock_irqsave(&self->lock);
    for (i = 0; i < ARP_TABLE_SIZE; i++)
    {
        if (self->entries[i].valid && self->entries[i].ip_be == ip_be)
        {
            if (now < self->entries[i].expiry_ms)
            {
                uint32_t k;

                for (k = 0; k < 6; k++)
                    mac_out[k] = self->entries[i].mac[k];
                r = 0;
            }
            else
            {
                self->entries[i].valid = 0; /* 惰性过期 */
            }
            break;
        }
    }
    spin_unlock_irqrestore(&self->lock, flags);
    return r;
}

static void arp_method_learn(cs_arp_t *self, uint32_t ip_be,
                             const uint8_t mac[6])
{
    uint64_t flags;
    uint32_t i;
    uint32_t k;

    if (mac == NULL)
        return;

    flags = spin_lock_irqsave(&self->lock);
    for (i = 0; i < ARP_TABLE_SIZE; i++)
    {
        if (self->entries[i].valid && self->entries[i].ip_be == ip_be)
            break;
    }
    if (i == ARP_TABLE_SIZE)
    {
        for (i = 0; i < ARP_TABLE_SIZE; i++)
        {
            if (!self->entries[i].valid)
                break;
        }
        if (i == ARP_TABLE_SIZE)
        {
            i = self->victim % ARP_TABLE_SIZE;
            self->victim++;
        }
    }

    self->entries[i].ip_be = ip_be;
    for (k = 0; k < 6; k++)
        self->entries[i].mac[k] = mac[k];
    self->entries[i].valid = 1;
    self->entries[i].expiry_ms = uptime_ms() + ARP_ENTRY_TTL_MS;
    spin_unlock_irqrestore(&self->lock, flags);
}

static void arp_method_input(cs_arp_t *self, struct netdev *dev,
                             const uint8_t *f, uint64_t n)
{
    uint32_t spa;
    uint32_t tpa;
    uint8_t rep[ARP_FRAME_LEN];
    uint32_t i;

    if (dev == NULL || f == NULL || n < 42)
        return;
    if (f[12] != 0x08 || f[13] != 0x06 || f[14] != 0x00 ||
        f[15] != 0x01 || f[16] != 0x08 || f[17] != 0x00 ||
        f[18] != 6 || f[19] != 4)
        return;

    spa = ((uint32_t)f[28] << 24) | ((uint32_t)f[29] << 16) |
          ((uint32_t)f[30] << 8) | (uint32_t)f[31];
    if (spa != 0)
        self->learn(self, spa, f + 22);

    if (f[20] != 0x00 || f[21] != 0x01)
        return;

    tpa = ((uint32_t)f[38] << 24) | ((uint32_t)f[39] << 16) |
          ((uint32_t)f[40] << 8) | (uint32_t)f[41];
    if (tpa != netcfg_our_ip())
        return;

    for (i = 0; i < 6; i++)
        rep[i] = f[22 + i];
    for (i = 0; i < 6; i++)
        rep[6 + i] = dev->mac[i];
    rep[12] = 0x08;
    rep[13] = 0x06;
    rep[14] = 0x00;
    rep[15] = 0x01;
    rep[16] = 0x08;
    rep[17] = 0x00;
    rep[18] = 6;
    rep[19] = 4;
    rep[20] = 0x00;
    rep[21] = 0x02;
    for (i = 0; i < 6; i++)
        rep[22 + i] = dev->mac[i];
    {
        uint32_t our_ip = netcfg_our_ip();

        rep[28] = (uint8_t)(our_ip >> 24);
        rep[29] = (uint8_t)(our_ip >> 16);
        rep[30] = (uint8_t)(our_ip >> 8);
        rep[31] = (uint8_t)our_ip;
    }
    for (i = 0; i < 6; i++)
        rep[32 + i] = f[22 + i];
    rep[38] = f[28];
    rep[39] = f[29];
    rep[40] = f[30];
    rep[41] = f[31];
    for (i = 42; i < ARP_FRAME_LEN; i++)
        rep[i] = 0x00u; /* 垫到最小帧长，真网卡会丢 runt */

    if (net_send_frame(dev, rep, sizeof(rep)) < 0)
        log_failure("ARP", "reply send failed\n");
}

static int arp_method_resolve(cs_arp_t *self, struct netdev *dev,
                              uint32_t ip_be, uint8_t mac_out[6])
{
    uint8_t req[ARP_FRAME_LEN];
    uint64_t start;
    uint64_t last_send;
    uint64_t timeout_us = (uint64_t)ARP_RESOLVE_TIMEOUT_MS * 1000ull;
    uint64_t retry_us = (uint64_t)ARP_RESOLVE_RETRY_MS * 1000ull;
    uint32_t i;

    if (dev == NULL || mac_out == NULL)
        return -1;
    if (self->lookup(self, ip_be, mac_out) == 0)
        return 0;

    arp_build_request(req, dev->mac, netcfg_our_ip(), ip_be);
    if (net_send_frame(dev, req, sizeof(req)) < 0)
        return -1;

    start = monotonic_us();
    last_send = start;
    for (i = 0; i < 3000000u; i++)
    {
        uint64_t now;

        net_input_tick(dev);
        if (self->lookup(self, ip_be, mac_out) == 0)
            return 0;
        now = monotonic_us();
        if (now - start >= timeout_us)
        {
            log_failure("ARP", "resolve: timeout after %llu ms, %u iters\n",
                        (unsigned long long)((now - start) / 1000ull), i);
            break;
        }
        if (now - last_send >= retry_us)
        {
            last_send = now;
            if (net_send_frame(dev, req, sizeof(req)) < 0)
                return -1;
        }
        if ((i & 0xFFFu) == 0)
            __asm__ volatile("pause");
    }
    return -1;
}

static int arp_method_snapshot(cs_arp_t *self, csos_arpent_t *out,
                               unsigned long cap)
{
    uint64_t flags;
    uint32_t i;
    uint32_t k;
    unsigned long n = 0;

    if (out == NULL)
        return 0;

    flags = spin_lock_irqsave(&self->lock);
    {
        uint64_t now = uptime_ms();

        for (i = 0; i < ARP_TABLE_SIZE && n < cap; i++)
        {
            if (!self->entries[i].valid)
                continue;
            if (now >= self->entries[i].expiry_ms)
            {
                self->entries[i].valid = 0;
                continue;
            }

            out[n].ip = self->entries[i].ip_be;
            for (k = 0; k < 6; k++)
                out[n].mac[k] = self->entries[i].mac[k];
            out[n]._pad[0] = 0;
            out[n]._pad[1] = 0;
            n++;
        }
    }
    spin_unlock_irqrestore(&self->lock, flags);
    return (int)n;
}

void cs_arp_init(cs_arp_t *self)
{
    spin_lock_init(&self->lock);
    self->init = arp_method_init;
    self->lookup = arp_method_lookup;
    self->learn = arp_method_learn;
    self->resolve = arp_method_resolve;
    self->input = arp_method_input;
    self->table_snapshot = arp_method_snapshot;
    self->init(self);
}

void arp_init(void)
{
    g_arp.init(&g_arp);
}

int arp_lookup(uint32_t ip_be, uint8_t mac_out[6])
{
    return g_arp.lookup(&g_arp, ip_be, mac_out);
}

void arp_learn(uint32_t ip_be, const uint8_t mac[6])
{
    g_arp.learn(&g_arp, ip_be, mac);
}

int arp_resolve(struct netdev *dev, uint32_t ip_be, uint8_t mac_out[6])
{
    return g_arp.resolve(&g_arp, dev, ip_be, mac_out);
}

void arp_on_frame(struct netdev *dev, const uint8_t *f, uint64_t n)
{
    g_arp.input(&g_arp, dev, f, n);
}

int arp_table_snapshot(csos_arpent_t *out, unsigned long cap)
{
    return g_arp.table_snapshot(&g_arp, out, cap);
}
