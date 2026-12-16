#include <stdint.h>
#include <stddef.h>

#include <abi.h>
#include <kernel/net/arp.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/net_input.h>
#include <kernel/net/udp.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

static udp_pcb_t g_udp_pcbs[UDP_PCB_MAX];
static spinlock_t g_udp_lock = SPINLOCK_INIT;
static uint16_t g_udp_ip_id;
static uint16_t g_ephemeral_next = UDP_EPHEMERAL_MIN;

static netdev_t *udp_default_dev(void)
{
    uint32_t i;
    uint32_t n = netdev_count();

    for (i = 0; i < n; i++)
    {
        netdev_t *dev = netdev_get(i);

        if (dev != NULL && dev->state == NETDEV_UP)
            return dev;
    }
    return NULL;
}

static uint16_t udp_pseudo_sum(uint32_t src_ip_be, uint32_t dst_ip_be,
                               uint16_t udp_len)
{
    uint8_t pseudo[12];

    net_wr32(pseudo + 0, src_ip_be);
    net_wr32(pseudo + 4, dst_ip_be);
    pseudo[8] = 0;
    pseudo[9] = UDP_IP_PROTO;
    net_wr16(pseudo + 10, udp_len);

    /* net_checksum() 返回最终反码；这里取回伪首部的折叠累加和。 */
    return (uint16_t)(~net_checksum(pseudo, sizeof(pseudo), 0));
}

void udp_init(void)
{
    uint64_t flags = spin_lock_irqsave(&g_udp_lock);
    uint32_t i;

    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        kernel_memset(&g_udp_pcbs[i], 0, sizeof(g_udp_pcbs[i]));
        g_udp_pcbs[i].bind = udp_bind;
        g_udp_pcbs[i].sendto = udp_sendto;
        g_udp_pcbs[i].recvfrom = udp_recvfrom;
        g_udp_pcbs[i].close = udp_pcb_free;
    }
    g_udp_ip_id = 0;
    g_ephemeral_next = UDP_EPHEMERAL_MIN;
    spin_unlock_irqrestore(&g_udp_lock, flags);
}

int udp_bind(udp_pcb_t *pcb, uint16_t port_host)
{
    uint64_t flags;
    uint32_t i;
    uint16_t port;

    if (pcb == NULL)
        return -EINVAL;

    flags = spin_lock_irqsave(&g_udp_lock);
    if (!pcb->used || pcb->local_port != 0)
    {
        spin_unlock_irqrestore(&g_udp_lock, flags);
        return -EINVAL;
    }

    if (port_host != 0)
    {
        port = port_host;
        for (i = 0; i < UDP_PCB_MAX; i++)
        {
            if (g_udp_pcbs[i].used && g_udp_pcbs[i].local_port == port)
            {
                spin_unlock_irqrestore(&g_udp_lock, flags);
                return -EADDRINUSE;
            }
        }
        pcb->local_port = port;
        spin_unlock_irqrestore(&g_udp_lock, flags);
        return 0;
    }

    for (port = g_ephemeral_next; port <= UDP_EPHEMERAL_MAX; port++)
    {
        for (i = 0; i < UDP_PCB_MAX; i++)
        {
            if (g_udp_pcbs[i].used && g_udp_pcbs[i].local_port == port)
                break;
        }
        if (i == UDP_PCB_MAX)
        {
            pcb->local_port = port;
            g_ephemeral_next = (uint16_t)(port + 1u);
            if (g_ephemeral_next > UDP_EPHEMERAL_MAX)
                g_ephemeral_next = UDP_EPHEMERAL_MIN;
            spin_unlock_irqrestore(&g_udp_lock, flags);
            return 0;
        }
    }

    g_ephemeral_next = UDP_EPHEMERAL_MIN;
    spin_unlock_irqrestore(&g_udp_lock, flags);
    return -EADDRINUSE;
}

udp_pcb_t *udp_pcb_alloc(void)
{
    uint64_t flags;
    udp_pcb_t *pcb = NULL;
    uint32_t i;

    flags = spin_lock_irqsave(&g_udp_lock);
    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        if (!g_udp_pcbs[i].used)
        {
            pcb = &g_udp_pcbs[i];
            kernel_memset(pcb, 0, sizeof(*pcb));
            pcb->used = 1;
            pcb->bind = udp_bind;
            pcb->sendto = udp_sendto;
            pcb->recvfrom = udp_recvfrom;
            pcb->close = udp_pcb_free;
            break;
        }
    }
    spin_unlock_irqrestore(&g_udp_lock, flags);

    if (pcb == NULL)
        return NULL;
    if (udp_bind(pcb, 0) != 0)
    {
        udp_pcb_free(pcb);
        return NULL;
    }
    return pcb;
}

void udp_pcb_free(udp_pcb_t *pcb)
{
    uint64_t flags;

    if (pcb == NULL)
        return;
    flags = spin_lock_irqsave(&g_udp_lock);
    if (pcb->used)
    {
        pcb->used = 0;
        pcb->local_port = 0;
        pcb->head = 0;
        pcb->tail = 0;
        pcb->count = 0;
    }
    spin_unlock_irqrestore(&g_udp_lock, flags);
}

int udp_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be, uint16_t dst_port_host,
               const void *data, uint32_t len)
{
    uint8_t frame[NET_FRAME_MAX];
    netdev_t *dev;
    uint8_t mac[6];
    uint32_t hop;
    uint8_t *udp;
    uint16_t udp_len;
    uint16_t checksum;
    int frame_len;

    if (pcb == NULL || data == NULL || len == 0 || dst_port_host == 0)
        return -EINVAL;
    if (len > UDP_MAX_PAYLOAD)
        return -EMSGSIZE;
    if (pcb->local_port == 0)
        return -EINVAL;

    dev = udp_default_dev();
    if (dev == NULL)
        return -ENODEV;
    if (netcfg_next_hop(dst_ip_be, &hop) != 0)
        return -ENETUNREACH;
    if (arp_resolve(dev, hop, mac) != 0)
        return -ENOENT;

    udp_len = (uint16_t)(UDP_HDR_LEN + len);
    udp = frame + ETH_HDR_LEN + IPV4_HDR_LEN;
    kernel_memcpy(udp + UDP_HDR_LEN, data, len);

    net_wr16(udp + 0, pcb->local_port);
    net_wr16(udp + 2, dst_port_host);
    net_wr16(udp + 4, udp_len);
    net_wr16(udp + 6, 0);

    checksum = net_checksum(
        udp, udp_len,
        udp_pseudo_sum(netcfg_our_ip(), dst_ip_be, udp_len));
    if (checksum == 0)
        checksum = 0xFFFFu; /* 校验和结果为 0 时用全 1 表示。 */
    net_wr16(udp + 6, checksum);

    frame_len = ipv4_fill_frame(
        frame, sizeof(frame), dev->mac, mac, netcfg_our_ip(), dst_ip_be,
        g_udp_ip_id++, UDP_IP_PROTO, NETCFG_IP_TTL, udp_len);
    if (frame_len < 0)
        return -EIO;
    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
        return -EIO;
    return (int)len;
}

int udp_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                 uint32_t *src_ip_be, uint16_t *src_port_host)
{
    uint64_t flags;
    udp_pcb_t *slot;
    uint32_t n;

    if (pcb == NULL || buf == NULL)
        return -EINVAL;

    flags = spin_lock_irqsave(&g_udp_lock);
    if (!pcb->used || pcb->count == 0)
    {
        spin_unlock_irqrestore(&g_udp_lock, flags);
        return -EAGAIN;
    }

    slot = pcb;
    {
        const typeof(slot->rx[0]) *m = &slot->rx[slot->head];

        n = m->len < cap ? m->len : cap;
        kernel_memcpy(buf, m->data, n);
        if (src_ip_be != NULL)
            *src_ip_be = m->src_ip_be;
        if (src_port_host != NULL)
            *src_port_host = m->src_port;
        slot->head = (uint8_t)((slot->head + 1u) % UDP_RX_SLOTS);
        slot->count--;
    }
    spin_unlock_irqrestore(&g_udp_lock, flags);
    return (int)n;
}

void udp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint16_t udp_offset, uint16_t udp_len)
{
    uint64_t flags;
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;
    uint16_t payload_len;
    const uint8_t *udp;
    udp_pcb_t *pcb = NULL;
    uint32_t i;

    (void)dev;
    if (frame == NULL || udp_len < UDP_HDR_LEN)
        return;
    if ((uint32_t)udp_offset + udp_len > NET_FRAME_MAX)
        return;

    udp = frame + udp_offset;
    length = net_rd16(udp + 4);
    if (length < UDP_HDR_LEN || length > udp_len)
        return;

    if (net_rd16(udp + 6) != 0)
    {
        uint16_t sum = udp_pseudo_sum(src_ip_be, netcfg_our_ip(), length);

        if (net_checksum(udp, length, sum) != 0)
            return;
    }

    src_port = net_rd16(udp + 0);
    dst_port = net_rd16(udp + 2);
    payload_len = (uint16_t)(length - UDP_HDR_LEN);
    if (payload_len > UDP_MAX_PAYLOAD)
        return;

    flags = spin_lock_irqsave(&g_udp_lock);
    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        if (g_udp_pcbs[i].used && g_udp_pcbs[i].local_port == dst_port)
        {
            pcb = &g_udp_pcbs[i];
            break;
        }
    }
    if (pcb == NULL || pcb->count >= UDP_RX_SLOTS)
    {
        spin_unlock_irqrestore(&g_udp_lock, flags);
        return;
    }

    {
        typeof(pcb->rx[0]) *m = &pcb->rx[pcb->tail];

        m->src_ip_be = src_ip_be;
        m->src_port = src_port;
        m->len = payload_len;
        kernel_memcpy(m->data, udp + UDP_HDR_LEN, payload_len);
        pcb->tail = (uint8_t)((pcb->tail + 1u) % UDP_RX_SLOTS);
        pcb->count++;
    }
    spin_unlock_irqrestore(&g_udp_lock, flags);
}
