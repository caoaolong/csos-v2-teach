#include <stdint.h>
#include <stddef.h>

#include <abi.h>
#include <kernel/net/arp.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/net_input.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/udp.h>
#include <kernel/spinlock.h>
#include <kernel/string.h>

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

static cs_udp_t *udp_owner(udp_pcb_t *pcb)
{
    return pcb->owner != NULL ? pcb->owner : &g_udp;
}

static int udp_method_bind(udp_pcb_t *pcb, uint16_t port_host);
static int udp_method_connect(udp_pcb_t *pcb, uint32_t peer_ip_be,
                              uint16_t peer_port_host);
static int udp_method_send(udp_pcb_t *pcb, const void *data, uint32_t len);
static int udp_method_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be,
                             uint16_t dst_port_host, const void *data,
                             uint32_t len);
static int udp_method_recv(udp_pcb_t *pcb, void *buf, uint32_t cap);
static int udp_method_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                               uint32_t *src_ip_be,
                               uint16_t *src_port_host);
static void udp_method_close(udp_pcb_t *pcb);

static void udp_bind_pcb_methods(udp_pcb_t *pcb, cs_udp_t *owner)
{
    pcb->owner = owner;
    pcb->bind = udp_method_bind;
    pcb->connect = udp_method_connect;
    pcb->send = udp_method_send;
    pcb->sendto = udp_method_sendto;
    pcb->recv = udp_method_recv;
    pcb->recvfrom = udp_method_recvfrom;
    pcb->close = udp_method_close;
}

static void udp_manager_init(cs_udp_t *self)
{
    uint64_t flags = spin_lock_irqsave(&self->lock);
    uint32_t i;

    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        kernel_memset(&self->pcbs[i], 0, sizeof(self->pcbs[i]));
        udp_bind_pcb_methods(&self->pcbs[i], self);
    }
    self->ip_id = 0;
    self->ephemeral_next = UDP_EPHEMERAL_MIN;
    spin_unlock_irqrestore(&self->lock, flags);
}

static int udp_method_bind(udp_pcb_t *pcb, uint16_t port_host)
{
    cs_udp_t *udp;
    uint64_t flags;
    uint32_t i;
    uint16_t port;

    if (pcb == NULL)
        return -EINVAL;

    udp = udp_owner(pcb);
    flags = spin_lock_irqsave(&udp->lock);
    if (!pcb->used || pcb->local_port != 0)
    {
        spin_unlock_irqrestore(&udp->lock, flags);
        return -EINVAL;
    }

    if (port_host != 0)
    {
        port = port_host;
        for (i = 0; i < UDP_PCB_MAX; i++)
        {
            if (udp->pcbs[i].used && udp->pcbs[i].local_port == port)
            {
                spin_unlock_irqrestore(&udp->lock, flags);
                return -EADDRINUSE;
            }
        }
        pcb->local_port = port;
        spin_unlock_irqrestore(&udp->lock, flags);
        return 0;
    }

    for (port = udp->ephemeral_next; port <= UDP_EPHEMERAL_MAX; port++)
    {
        for (i = 0; i < UDP_PCB_MAX; i++)
        {
            if (udp->pcbs[i].used && udp->pcbs[i].local_port == port)
                break;
        }
        if (i == UDP_PCB_MAX)
        {
            pcb->local_port = port;
            udp->ephemeral_next = (uint16_t)(port + 1u);
            if (udp->ephemeral_next > UDP_EPHEMERAL_MAX)
                udp->ephemeral_next = UDP_EPHEMERAL_MIN;
            spin_unlock_irqrestore(&udp->lock, flags);
            return 0;
        }
    }

    udp->ephemeral_next = UDP_EPHEMERAL_MIN;
    spin_unlock_irqrestore(&udp->lock, flags);
    return -EADDRINUSE;
}

/* UDP connect 不建立握手，只记录默认对端，供后续 send()/recv() 语义使用。 */
static int udp_method_connect(udp_pcb_t *pcb, uint32_t peer_ip_be,
                              uint16_t peer_port_host)
{
    cs_udp_t *udp;
    uint64_t flags;

    if (pcb == NULL || peer_ip_be == 0 || peer_port_host == 0)
        return -EINVAL;

    udp = udp_owner(pcb);
    flags = spin_lock_irqsave(&udp->lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&udp->lock, flags);
        return -EINVAL;
    }
    pcb->peer_ip_be = peer_ip_be;
    pcb->peer_port = peer_port_host;
    pcb->connected = 1;
    spin_unlock_irqrestore(&udp->lock, flags);
    return 0;
}

static udp_pcb_t *udp_manager_alloc_pcb(cs_udp_t *self)
{
    uint64_t flags;
    udp_pcb_t *pcb = NULL;
    uint32_t i;

    flags = spin_lock_irqsave(&self->lock);
    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        if (!self->pcbs[i].used)
        {
            pcb = &self->pcbs[i];
            kernel_memset(pcb, 0, sizeof(*pcb));
            pcb->used = 1;
            udp_bind_pcb_methods(pcb, self);
            break;
        }
    }
    spin_unlock_irqrestore(&self->lock, flags);

    if (pcb == NULL)
        return NULL;
    if (udp_method_bind(pcb, 0) != 0)
    {
        udp_method_close(pcb);
        return NULL;
    }
    return pcb;
}

static void udp_method_close(udp_pcb_t *pcb)
{
    cs_udp_t *udp;
    uint64_t flags;

    if (pcb == NULL)
        return;

    udp = udp_owner(pcb);
    flags = spin_lock_irqsave(&udp->lock);
    if (pcb->used)
    {
        pcb->used = 0;
        pcb->local_port = 0;
        pcb->head = 0;
        pcb->tail = 0;
        pcb->count = 0;
        pcb->peer_ip_be = 0;
        pcb->peer_port = 0;
        pcb->connected = 0;
    }
    spin_unlock_irqrestore(&udp->lock, flags);
}

static int udp_method_send(udp_pcb_t *pcb, const void *data, uint32_t len)
{
    if (pcb == NULL)
        return -EINVAL;
    if (!pcb->connected)
        return -EDESTADDRREQ;

    return udp_method_sendto(pcb, pcb->peer_ip_be, pcb->peer_port, data, len);
}

static int udp_method_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be,
                             uint16_t dst_port_host, const void *data,
                             uint32_t len)
{
    cs_udp_t *udp;
    uint8_t frame[NET_FRAME_MAX];
    netdev_t *dev;
    uint8_t mac[6];
    uint32_t hop;
    uint8_t *udp_hdr;
    uint16_t udp_len;
    uint16_t checksum;
    int frame_len;

    if (pcb == NULL || data == NULL || len == 0 || dst_port_host == 0)
        return -EINVAL;
    if (len > UDP_MAX_PAYLOAD)
        return -EMSGSIZE;
    if (pcb->local_port == 0)
        return -EINVAL;

    udp = udp_owner(pcb);
    dev = udp_default_dev();
    if (dev == NULL)
        return -ENODEV;
    if (netcfg_next_hop(dst_ip_be, &hop) != 0)
        return -ENETUNREACH;
    if (arp_resolve(dev, hop, mac) != 0)
        return -ENOENT;

    udp_len = (uint16_t)(UDP_HDR_LEN + len);
    udp_hdr = frame + ETH_HDR_LEN + IPV4_HDR_LEN;
    kernel_memcpy(udp_hdr + UDP_HDR_LEN, data, len);

    net_wr16(udp_hdr + 0, pcb->local_port);
    net_wr16(udp_hdr + 2, dst_port_host);
    net_wr16(udp_hdr + 4, udp_len);
    net_wr16(udp_hdr + 6, 0);

    checksum = net_checksum(
        udp_hdr, udp_len,
        udp_pseudo_sum(netcfg_our_ip(), dst_ip_be, udp_len));
    if (checksum == 0)
        checksum = 0xFFFFu; /* 校验和结果为 0 时用全 1 表示。 */
    net_wr16(udp_hdr + 6, checksum);

    frame_len = ipv4_fill_frame(
        frame, sizeof(frame), dev->mac, mac, netcfg_our_ip(), dst_ip_be,
        udp->ip_id++, IPV4_PROTO_UDP, NETCFG_IP_TTL, udp_len);
    if (frame_len < 0)
        return -EIO;
    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
        return -EIO;
    return (int)len;
}

static int udp_method_recv(udp_pcb_t *pcb, void *buf, uint32_t cap)
{
    return udp_method_recvfrom(pcb, buf, cap, NULL, NULL);
}

static int udp_method_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                               uint32_t *src_ip_be,
                               uint16_t *src_port_host)
{
    cs_udp_t *udp;
    uint64_t flags;

    if (pcb == NULL || buf == NULL)
        return -EINVAL;

    udp = udp_owner(pcb);
    flags = spin_lock_irqsave(&udp->lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&udp->lock, flags);
        return -EINVAL;
    }

    while (pcb->count != 0)
    {
        const typeof(pcb->rx[0]) *m = &pcb->rx[pcb->head];
        uint32_t n;

        /* connect() 后只接收默认对端的数据报，其他来源直接丢弃。 */
        if (pcb->connected &&
            (m->src_ip_be != pcb->peer_ip_be ||
             m->src_port != pcb->peer_port))
        {
            pcb->head = (uint8_t)((pcb->head + 1u) % UDP_RX_SLOTS);
            pcb->count--;
            continue;
        }

        n = m->len < cap ? m->len : cap;
        kernel_memcpy(buf, m->data, n);
        if (src_ip_be != NULL)
            *src_ip_be = m->src_ip_be;
        if (src_port_host != NULL)
            *src_port_host = m->src_port;
        pcb->head = (uint8_t)((pcb->head + 1u) % UDP_RX_SLOTS);
        pcb->count--;
        spin_unlock_irqrestore(&udp->lock, flags);
        return (int)n;
    }

    spin_unlock_irqrestore(&udp->lock, flags);
    return -EAGAIN;
}

static void udp_manager_input(cs_udp_t *self, netdev_t *dev,
                              const uint8_t *frame, uint32_t src_ip_be,
                              uint32_t dst_ip_be, uint16_t udp_offset,
                              uint16_t udp_len)
{
    uint64_t flags;
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;
    uint16_t payload_len;
    const uint8_t *udp_hdr;
    udp_pcb_t *pcb = NULL;
    uint32_t i;

    (void)dev;
    if (frame == NULL || udp_len < UDP_HDR_LEN)
        return;
    if ((uint32_t)udp_offset + udp_len > NET_FRAME_MAX)
        return;

    udp_hdr = frame + udp_offset;
    length = net_rd16(udp_hdr + 4);
    if (length < UDP_HDR_LEN || length > udp_len)
        return;

    if (net_rd16(udp_hdr + 6) != 0)
    {
        uint16_t sum = udp_pseudo_sum(src_ip_be, dst_ip_be, length);

        if (net_checksum(udp_hdr, length, sum) != 0)
            return;
    }

    src_port = net_rd16(udp_hdr + 0);
    dst_port = net_rd16(udp_hdr + 2);
    payload_len = (uint16_t)(length - UDP_HDR_LEN);
    if (payload_len > UDP_MAX_PAYLOAD)
        return;

    if (dst_port == DHCP_CLIENT_PORT)
    {
        dhcp_on_udp(dev, frame, src_ip_be, src_port, dst_port,
                    udp_hdr + UDP_HDR_LEN, payload_len);
        return;
    }

    flags = spin_lock_irqsave(&self->lock);
    for (i = 0; i < UDP_PCB_MAX; i++)
    {
        if (self->pcbs[i].used && self->pcbs[i].local_port == dst_port)
        {
            pcb = &self->pcbs[i];
            break;
        }
    }
    if (pcb == NULL || pcb->count >= UDP_RX_SLOTS)
    {
        spin_unlock_irqrestore(&self->lock, flags);
        return;
    }

    {
        typeof(pcb->rx[0]) *m = &pcb->rx[pcb->tail];

        m->src_ip_be = src_ip_be;
        m->src_port = src_port;
        m->len = payload_len;
        kernel_memcpy(m->data, udp_hdr + UDP_HDR_LEN, payload_len);
        pcb->tail = (uint8_t)((pcb->tail + 1u) % UDP_RX_SLOTS);
        pcb->count++;
    }
    spin_unlock_irqrestore(&self->lock, flags);
}

void cs_udp_init(cs_udp_t *self)
{
    spin_lock_init(&self->lock);
    self->ip_id = 0;
    self->ephemeral_next = UDP_EPHEMERAL_MIN;
    self->init = udp_manager_init;
    self->alloc_pcb = udp_manager_alloc_pcb;
    self->input = udp_manager_input;
    self->init(self);
}

void udp_init(void)
{
    g_udp.init(&g_udp);
}

udp_pcb_t *udp_pcb_alloc(void)
{
    return g_udp.alloc_pcb(&g_udp);
}

void udp_pcb_free(udp_pcb_t *pcb)
{
    udp_method_close(pcb);
}

int udp_bind(udp_pcb_t *pcb, uint16_t port_host)
{
    return udp_method_bind(pcb, port_host);
}

int udp_sendto(udp_pcb_t *pcb, uint32_t dst_ip_be, uint16_t dst_port_host,
               const void *data, uint32_t len)
{
    return udp_method_sendto(pcb, dst_ip_be, dst_port_host, data, len);
}

int udp_recvfrom(udp_pcb_t *pcb, void *buf, uint32_t cap,
                 uint32_t *src_ip_be, uint16_t *src_port_host)
{
    return udp_method_recvfrom(pcb, buf, cap, src_ip_be, src_port_host);
}

void udp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint32_t dst_ip_be, uint16_t udp_offset, uint16_t udp_len)
{
    g_udp.input(&g_udp, dev, frame, src_ip_be, dst_ip_be, udp_offset,
                udp_len);
}

int udp_snapshot(csos_netstat_entry_t *out, unsigned long cap)
{
    uint64_t flags = spin_lock_irqsave(&g_udp.lock);
    uint32_t i;
    unsigned long n = 0;

    if (out != NULL)
    {
        for (i = 0; i < UDP_PCB_MAX && n < cap; i++)
        {
            udp_pcb_t *p = &g_udp.pcbs[i];
            csos_netstat_entry_t *e;

            if (!p->used || p->local_port == 0)
                continue;
            e = &out[n];
            kernel_memset(e, 0, (uint32_t)sizeof(*e));
            e->local_ip = netcfg_our_ip();
            e->remote_ip = p->peer_ip_be;
            e->local_port = p->local_port;
            e->remote_port = p->peer_port;
            e->state = p->connected ? 1u : 0u;
            e->rx_pending = p->count;
            n++;
        }
    }
    spin_unlock_irqrestore(&g_udp.lock, flags);
    return (int)n;
}
