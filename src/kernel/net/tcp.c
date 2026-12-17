#include <stdint.h>
#include <stddef.h>
#include <abi.h>
#include <kernel/net/tcp.h>
#include <kernel/net/net_stack.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/netcfg.h>
#include <kernel/net/arp.h>
#include <kernel/net/net_input.h>
#include <kernel/net/netdev.h>
#include <kernel/string.h>
#include <kernel/tsc.h>
#include <kernel/spinlock.h>

#define TCP_TIME_WAIT_US 2000000ull
#define TCP_FIN_WAIT2_TIMEOUT_US 30000000ull
#define TCP_CONNECT_TIMEOUT_US 5000000ull
#define TCP_SEND_TIMEOUT_US 30000000ull
#define TCP_RECV_TIMEOUT_US 30000000ull
#define TCP_ACCEPT_TIMEOUT_US 30000000ull

/* 所有 TCP 发送路径都持有 g_tcp.lock，可共享同一发送帧缓冲，
 * 避免在定时器/系统调用路径上占用数 KB 内核栈。 */
static uint8_t tcp_tx_frame[NET_FRAME_MAX];

static netdev_t *tcp_default_dev(void)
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

static int seq_lt(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}

static int seq_gt(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) > 0;
}

static uint64_t tcp_rto_delay(uint8_t retries)
{
    uint32_t shift = retries > 4u ? 4u : retries;

    return TCP_RTO_US << shift;
}

static uint16_t tcp_pseudo_sum(uint32_t src_ip_be, uint32_t dst_ip_be,
                               uint16_t tcp_len)
{
    uint8_t pseudo[12];

    net_wr32(pseudo + 0, src_ip_be);
    net_wr32(pseudo + 4, dst_ip_be);
    pseudo[8] = 0;
    pseudo[9] = TCP_IP_PROTO;
    net_wr16(pseudo + 10, tcp_len);
    return (uint16_t)(~net_checksum(pseudo, sizeof(pseudo), 0));
}

static uint16_t tcp_rx_window(tcp_pcb_t *pcb)
{
    uint32_t free_bytes = TCP_RX_BUF - (uint32_t)pcb->rx_count;

    if (free_bytes > 65535u)
        free_bytes = 65535u;
    return (uint16_t)free_bytes;
}

static void tcp_pcb_clear_locked(tcp_pcb_t *pcb)
{
    kernel_memset(pcb, 0, (uint32_t)sizeof(*pcb));
    pcb->parent_listener = -1;
    pcb->state = TCP_CLOSED;
}

static int tcp_port_used_locked(uint16_t port, int ignore)
{
    int i;

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        if (i == ignore)
            continue;
        if (g_tcp.pcbs[i].used && g_tcp.pcbs[i].local_port == port)
            return 1;
    }
    return 0;
}

static uint16_t tcp_alloc_ephemeral_locked(int ignore)
{
    uint32_t tries;
    uint32_t span = TCP_EPHEMERAL_MAX - TCP_EPHEMERAL_MIN + 1u;

    for (tries = 0; tries < span; tries++)
    {
        uint16_t port = g_tcp.ephemeral_next;

        if (port < TCP_EPHEMERAL_MIN || port > TCP_EPHEMERAL_MAX)
            port = TCP_EPHEMERAL_MIN;
        g_tcp.ephemeral_next = (uint16_t)(port + 1u);
        if (g_tcp.ephemeral_next > TCP_EPHEMERAL_MAX)
            g_tcp.ephemeral_next = TCP_EPHEMERAL_MIN;
        if (port != 0 && !tcp_port_used_locked(port, ignore))
            return port;
    }
    return 0;
}

static uint32_t tcp_next_iss_locked(void)
{
    g_tcp.iss_next += 64000u;
    if (g_tcp.iss_next == 0)
        g_tcp.iss_next = 0x10000000u;
    return g_tcp.iss_next;
}

static int tcp_emit_locked(tcp_pcb_t *pcb, uint32_t seq, uint32_t ack,
                           uint8_t flags, const uint8_t *data,
                           uint32_t len)
{
    uint8_t *frame = tcp_tx_frame;
    uint8_t *th;
    netdev_t *dev;
    uint32_t local_ip;
    uint16_t tcp_len;
    uint16_t sum;
    int frame_len;
    uint32_t i;

    if (pcb == NULL || !pcb->peer_mac_valid || len > TCP_MSS)
        return -1;
    dev = tcp_default_dev();
    if (dev == NULL)
        return -1;
    tcp_len = (uint16_t)(TCP_HDR_LEN + len);
    if (ETH_HDR_LEN + IPV4_HDR_LEN + tcp_len > NET_FRAME_MAX)
        return -1;
    th = frame + ETH_HDR_LEN + IPV4_HDR_LEN;
    net_wr16(th + 0, pcb->local_port);
    net_wr16(th + 2, pcb->remote_port);
    net_wr32(th + 4, seq);
    net_wr32(th + 8, ack);
    th[12] = 0x50;
    th[13] = flags;
    net_wr16(th + 14, tcp_rx_window(pcb));
    net_wr16(th + 16, 0);
    net_wr16(th + 18, 0);
    for (i = 0; i < len; i++)
        th[TCP_HDR_LEN + i] = data[i];
    local_ip = pcb->local_ip_be != 0 ? pcb->local_ip_be : netcfg_our_ip();
    sum = net_checksum(th, tcp_len,
                       tcp_pseudo_sum(local_ip, pcb->remote_ip_be, tcp_len));
    net_wr16(th + 16, sum);
    frame_len = ipv4_fill_frame(frame, NET_FRAME_MAX, dev->mac,
                                pcb->peer_mac, local_ip, pcb->remote_ip_be,
                                __sync_fetch_and_add(&g_tcp.ip_id, 1),
                                IPV4_PROTO_TCP, NETCFG_IP_TTL, tcp_len);
    if (frame_len < 0)
        return -1;
    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
        return -1;
    return 0;
}

static void tcp_send_ack_locked(tcp_pcb_t *pcb)
{
    (void)tcp_emit_locked(pcb, pcb->snd_nxt, pcb->rcv_nxt, TCP_ACK, NULL, 0);
}

static void tcp_send_reset_locked(netdev_t *dev, const uint8_t *frame,
                                  uint32_t peer_ip_be, uint16_t peer_port,
                                  uint16_t local_port, uint32_t seq,
                                  uint32_t ack, uint8_t flags)
{
    uint8_t *out = tcp_tx_frame;
    uint8_t *th;
    uint32_t local_ip = netcfg_our_ip();
    uint16_t tcp_len = TCP_HDR_LEN;
    uint16_t sum;
    int frame_len;

    if (dev == NULL || frame == NULL)
        return;
    th = out + ETH_HDR_LEN + IPV4_HDR_LEN;
    net_wr16(th + 0, local_port);
    net_wr16(th + 2, peer_port);
    net_wr32(th + 4, seq);
    net_wr32(th + 8, ack);
    th[12] = 0x50;
    th[13] = flags;
    net_wr16(th + 14, 0);
    net_wr16(th + 16, 0);
    net_wr16(th + 18, 0);
    sum = net_checksum(th, tcp_len,
                       tcp_pseudo_sum(local_ip, peer_ip_be, tcp_len));
    net_wr16(th + 16, sum);
    frame_len = ipv4_fill_frame(out, NET_FRAME_MAX, dev->mac, frame + 6,
                                local_ip, peer_ip_be,
                                __sync_fetch_and_add(&g_tcp.ip_id, 1),
                                IPV4_PROTO_TCP, NETCFG_IP_TTL, tcp_len);
    if (frame_len >= 0)
        (void)net_send_frame(dev, out, (uint64_t)frame_len);
}

static tcp_pcb_t *tcp_find_conn_locked(uint32_t src_ip, uint16_t src_port,
                                       uint16_t dst_port)
{
    int i;

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        tcp_pcb_t *p = &g_tcp.pcbs[i];

        if (!p->used || p->state == TCP_LISTEN || p->state == TCP_CLOSED)
            continue;
        if (p->local_port == dst_port && p->remote_ip_be == src_ip &&
            p->remote_port == src_port)
            return p;
    }
    return NULL;
}

static int tcp_find_listener_locked(uint16_t dst_port)
{
    int i;

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        tcp_pcb_t *p = &g_tcp.pcbs[i];

        if (p->used && p->state == TCP_LISTEN && p->local_port == dst_port)
            return i;
    }
    return -1;
}

static int tcp_push_accept_locked(int listener_idx, int child_idx)
{
    tcp_pcb_t *l;

    if (listener_idx < 0 || listener_idx >= TCP_PCB_MAX)
        return 0;
    l = &g_tcp.pcbs[listener_idx];
    if (!l->used || l->state != TCP_LISTEN ||
        l->accept_count >= TCP_ACCEPT_MAX)
        return 0;
    l->accept_q[l->accept_tail] = (int8_t)child_idx;
    l->accept_tail = (uint8_t)((l->accept_tail + 1u) % TCP_ACCEPT_MAX);
    l->accept_count++;
    return 1;
}

static void tcp_remove_from_accept_locked(int listener_idx, int child_idx)
{
    tcp_pcb_t *l;
    int i;
    int n;
    int out = 0;

    if (listener_idx < 0 || listener_idx >= TCP_PCB_MAX)
        return;
    l = &g_tcp.pcbs[listener_idx];
    if (!l->used)
        return;
    n = l->accept_count;
    for (i = 0; i < n; i++)
    {
        int idx = l->accept_q[(l->accept_head + (uint8_t)i) %
                              TCP_ACCEPT_MAX];

        if (idx == child_idx)
            continue;
        l->accept_q[(l->accept_head + (uint8_t)out) % TCP_ACCEPT_MAX] =
            (int8_t)idx;
        out++;
    }
    l->accept_count = (uint8_t)out;
    l->accept_tail = (uint8_t)((l->accept_head + (uint8_t)out) %
                               TCP_ACCEPT_MAX);
}

static int tcp_listener_children_locked(int listener_idx)
{
    int i;
    int n = 0;

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        if (g_tcp.pcbs[i].used && g_tcp.pcbs[i].parent_listener == listener_idx)
            n++;
    }
    return n;
}

static int tcp_create_child_locked(int listener_idx, uint32_t src_ip,
                                   uint16_t src_port, uint16_t dst_port,
                                   uint32_t seq, uint16_t window,
                                   const uint8_t src_mac[6])
{
    int i;
    tcp_pcb_t *c = NULL;
    tcp_pcb_t *l;

    if (listener_idx < 0 || listener_idx >= TCP_PCB_MAX)
        return -1;
    if (tcp_listener_children_locked(listener_idx) >= TCP_ACCEPT_MAX)
        return -1;
    l = &g_tcp.pcbs[listener_idx];
    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        if (!g_tcp.pcbs[i].used)
        {
            c = &g_tcp.pcbs[i];
            break;
        }
    }
    if (c == NULL)
        return -1;
    tcp_pcb_clear_locked(c);
    c->used = 1;
    c->state = TCP_SYN_RCVD;
    c->local_ip_be = netcfg_our_ip();
    c->local_port = l->local_port;
    c->remote_ip_be = src_ip;
    c->remote_port = src_port;
    kernel_memcpy(c->peer_mac, src_mac, 6);
    c->peer_mac_valid = 1;
    c->iss = tcp_next_iss_locked();
    c->snd_una = c->iss;
    c->snd_nxt = c->iss + 1u;
    c->rcv_nxt = seq + 1u;
    c->irs = seq;
    c->snd_wnd = window;
    c->rcv_wnd = TCP_RX_BUF;
    c->parent_listener = (int8_t)listener_idx;
    c->rto_deadline_us = monotonic_us() + TCP_RTO_US;
    c->retries = 0;
    c->err = 0;
    (void)tcp_emit_locked(c, c->iss, c->rcv_nxt, TCP_SYN | TCP_ACK, NULL, 0);
    return 0;
}

void cs_tcp_init(cs_tcp_t *self)
{
    int i;

    spin_lock_init(&self->lock);
    for (i = 0; i < TCP_PCB_MAX; i++)
        tcp_pcb_clear_locked(&self->pcbs[i]);
    self->ip_id = 1;
    self->ephemeral_next = TCP_EPHEMERAL_MIN;
    self->iss_next = 0x10000000u;
}

tcp_pcb_t *tcp_pcb_alloc(void)
{
    int i;
    tcp_pcb_t *pcb = NULL;
    uint64_t flags = spin_lock_irqsave(&g_tcp.lock);

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        if (!g_tcp.pcbs[i].used)
        {
            pcb = &g_tcp.pcbs[i];
            tcp_pcb_clear_locked(pcb);
            pcb->used = 1;
            pcb->rcv_wnd = TCP_RX_BUF;
            break;
        }
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return pcb;
}

void tcp_pcb_free(tcp_pcb_t *pcb)
{
    uint64_t flags;

    if (pcb == NULL)
        return;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (pcb->used)
        tcp_pcb_clear_locked(pcb);
    spin_unlock_irqrestore(&g_tcp.lock, flags);
}

int tcp_bind(tcp_pcb_t *pcb, uint16_t port_host)
{
    uint64_t flags;
    int slot;

    if (pcb == NULL)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used || pcb->state != TCP_CLOSED || pcb->local_port != 0)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EINVAL;
    }
    slot = (int)(pcb - g_tcp.pcbs);
    if (port_host == 0)
        port_host = tcp_alloc_ephemeral_locked(slot);
    else if (tcp_port_used_locked(port_host, slot))
        port_host = 0;
    if (port_host == 0)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EADDRINUSE;
    }
    pcb->local_port = port_host;
    pcb->local_ip_be = netcfg_our_ip();
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return 0;
}

int tcp_listen(tcp_pcb_t *pcb, int backlog)
{
    uint64_t flags;

    (void)backlog;
    if (pcb == NULL)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used || pcb->state != TCP_CLOSED || pcb->local_port == 0)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EINVAL;
    }
    pcb->state = TCP_LISTEN;
    pcb->local_ip_be = netcfg_our_ip();
    pcb->accept_head = 0;
    pcb->accept_tail = 0;
    pcb->accept_count = 0;
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return 0;
}

int tcp_accept(tcp_pcb_t *listener, tcp_pcb_t **out, int nonblock)
{
    uint64_t flags;
    netdev_t *dev;
    uint64_t start;

    if (listener == NULL || out == NULL)
        return -EINVAL;
    *out = NULL;
    dev = tcp_default_dev();
    start = monotonic_us();
    for (;;)
    {
        flags = spin_lock_irqsave(&g_tcp.lock);
        if (!listener->used || listener->state != TCP_LISTEN)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return -EINVAL;
        }
        while (listener->accept_count > 0)
        {
            int idx = listener->accept_q[listener->accept_head];
            tcp_pcb_t *child;

            listener->accept_head =
                (uint8_t)((listener->accept_head + 1u) % TCP_ACCEPT_MAX);
            listener->accept_count--;
            if (idx < 0 || idx >= TCP_PCB_MAX)
                continue;
            child = &g_tcp.pcbs[idx];
            if (!child->used || child->state == TCP_SYN_RCVD)
                continue;
            if (child->state == TCP_CLOSED)
            {
                tcp_pcb_clear_locked(child);
                continue;
            }
            child->parent_listener = -1;
            *out = child;
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return 0;
        }
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        if (nonblock)
            return -EAGAIN;
        if (monotonic_us() - start >= TCP_ACCEPT_TIMEOUT_US)
            return -ETIMEDOUT;
        if (dev != NULL)
            net_input_tick(dev);
        tcp_tick();
        __asm__ volatile("pause");
    }
}

int tcp_connect(tcp_pcb_t *pcb, uint32_t peer_ip_be, uint16_t peer_port_host)
{
    uint64_t flags;
    netdev_t *dev;
    uint8_t mac[6];
    uint32_t hop;
    int slot;
    uint64_t start;
    int rc;

    if (pcb == NULL || peer_ip_be == 0 || peer_port_host == 0)
        return -EINVAL;
    dev = tcp_default_dev();
    if (dev == NULL)
        return -ENODEV;
    if (netcfg_next_hop(peer_ip_be, &hop) != 0)
        return -ENETUNREACH;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used || pcb->state != TCP_CLOSED || pcb->fin_sent)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EINVAL;
    }
    slot = (int)(pcb - g_tcp.pcbs);
    if (pcb->local_port == 0)
        pcb->local_port = tcp_alloc_ephemeral_locked(slot);
    if (pcb->local_port == 0)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EADDRINUSE;
    }
    pcb->local_ip_be = netcfg_our_ip();
    pcb->remote_ip_be = peer_ip_be;
    pcb->remote_port = peer_port_host;
    pcb->iss = tcp_next_iss_locked();
    pcb->irs = 0;
    pcb->snd_una = pcb->iss;
    pcb->snd_nxt = pcb->iss + 1u;
    pcb->rcv_nxt = 0;
    pcb->snd_wnd = 0;
    pcb->rcv_wnd = TCP_RX_BUF;
    pcb->rx_head = 0;
    pcb->rx_tail = 0;
    pcb->rx_count = 0;
    pcb->peer_mac_valid = 0;
    pcb->err = 0;
    pcb->fin_sent = 0;
    pcb->fin_acked = 0;
    pcb->fin_seq = 0;
    pcb->peer_fin = 0;
    pcb->retries = 0;
    pcb->parent_listener = -1;
    pcb->orphan = 0;
    pcb->rto_deadline_us = 0;
    pcb->time_wait_deadline_us = 0;
    spin_unlock_irqrestore(&g_tcp.lock, flags);

    if (arp_resolve(dev, hop, mac) != 0)
        return -ENOENT;
    flags = spin_lock_irqsave(&g_tcp.lock);
    kernel_memcpy(pcb->peer_mac, mac, 6);
    pcb->peer_mac_valid = 1;
    pcb->state = TCP_SYN_SENT;
    pcb->rto_deadline_us = monotonic_us() + TCP_RTO_US;
    rc = tcp_emit_locked(pcb, pcb->iss, 0, TCP_SYN, NULL, 0);
    if (rc != 0)
    {
        pcb->state = TCP_CLOSED;
        pcb->err = -EIO;
        pcb->rto_deadline_us = 0;
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EIO;
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);

    start = monotonic_us();
    for (;;)
    {
        int state;
        int err;

        if (monotonic_us() - start >= TCP_CONNECT_TIMEOUT_US)
            break;
        if (dev != NULL)
            net_input_tick(dev);
        tcp_tick();
        flags = spin_lock_irqsave(&g_tcp.lock);
        state = pcb->state;
        err = pcb->err;
        if (state == TCP_ESTABLISHED)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return 0;
        }
        if (state == TCP_CLOSED)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return err < 0 ? err : -EIO;
        }
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        __asm__ volatile("pause");
    }
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (pcb->state == TCP_SYN_SENT)
    {
        pcb->state = TCP_CLOSED;
        pcb->err = -ETIMEDOUT;
        pcb->rto_deadline_us = 0;
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return -ETIMEDOUT;
}

int tcp_send(tcp_pcb_t *pcb, const void *data, uint32_t len)
{
    netdev_t *dev;
    uint32_t base;
    uint64_t start;
    uint64_t flags;

    if (pcb == NULL || (data == NULL && len != 0))
        return -EINVAL;
    if (len == 0)
        return 0;
    dev = tcp_default_dev();
    if (dev == NULL)
        return -ENODEV;
    start = monotonic_us();
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used || pcb->err < 0 ||
        (pcb->state != TCP_ESTABLISHED && pcb->state != TCP_CLOSE_WAIT) ||
        pcb->fin_sent)
    {
        int e = pcb->err < 0 ? pcb->err : -ENOTCONN;

        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return e;
    }
    base = pcb->snd_una;
    spin_unlock_irqrestore(&g_tcp.lock, flags);

    for (;;)
    {
        uint32_t off;
        uint32_t chunk;
        uint32_t seq;
        uint32_t win;
        int rc;

        if (monotonic_us() - start >= TCP_SEND_TIMEOUT_US)
            return -ETIMEDOUT;
        flags = spin_lock_irqsave(&g_tcp.lock);
        if (!pcb->used || pcb->err < 0 ||
            (pcb->state != TCP_ESTABLISHED &&
             pcb->state != TCP_CLOSE_WAIT) ||
            pcb->fin_sent)
        {
            int e = pcb->err < 0 ? pcb->err : -ENOTCONN;

            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return e;
        }
        off = pcb->snd_una - base;
        if (off > len)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return -EIO;
        }
        if (off == len)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return (int)len;
        }
        win = pcb->snd_wnd;
        if (win == 0)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            if (dev != NULL)
                net_input_tick(dev);
            tcp_tick();
            __asm__ volatile("pause");
            continue;
        }
        chunk = len - off;
        if (chunk > TCP_MSS)
            chunk = TCP_MSS;
        if (chunk > win)
            chunk = win;
        if (chunk == 0)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            continue;
        }
        seq = pcb->snd_una;
        pcb->snd_nxt = seq + chunk;
        pcb->rto_deadline_us = monotonic_us() + TCP_RTO_US;
        pcb->retries = 0;
        rc = tcp_emit_locked(pcb, seq, pcb->rcv_nxt, TCP_ACK | TCP_PSH,
                             (const uint8_t *)data + off, chunk);
        if (rc != 0)
        {
            pcb->err = -EIO;
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return -EIO;
        }
        spin_unlock_irqrestore(&g_tcp.lock, flags);

        for (;;)
        {
            uint32_t una;
            int state;

            if (monotonic_us() - start >= TCP_SEND_TIMEOUT_US)
                return -ETIMEDOUT;
            if (dev != NULL)
                net_input_tick(dev);
            tcp_tick();
            flags = spin_lock_irqsave(&g_tcp.lock);
            if (!pcb->used)
            {
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -EIO;
            }
            if (pcb->err < 0)
            {
                int e = pcb->err;

                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return e;
            }
            state = pcb->state;
            if (state != TCP_ESTABLISHED && state != TCP_CLOSE_WAIT)
            {
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -EIO;
            }
            una = pcb->snd_una;
            if (seq_gt(una, seq))
            {
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                break;
            }
            if (pcb->rto_deadline_us != 0 &&
                monotonic_us() >= pcb->rto_deadline_us)
            {
                uint32_t rem = seq + chunk - una;

                if (pcb->retries >= TCP_MAX_RETRIES)
                {
                    pcb->err = -ETIMEDOUT;
                    pcb->rto_deadline_us = 0;
                    spin_unlock_irqrestore(&g_tcp.lock, flags);
                    return -ETIMEDOUT;
                }
                pcb->retries++;
                pcb->rto_deadline_us =
                    monotonic_us() + tcp_rto_delay(pcb->retries);
                if (rem > 0 && pcb->peer_mac_valid)
                    (void)tcp_emit_locked(
                        pcb, una, pcb->rcv_nxt, TCP_ACK | TCP_PSH,
                        (const uint8_t *)data + (una - base), rem);
            }
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            __asm__ volatile("pause");
        }
    }
}

int tcp_recv(tcp_pcb_t *pcb, void *buf, uint32_t cap, int nonblock)
{
    netdev_t *dev;
    uint64_t start;

    if (pcb == NULL || buf == NULL || cap == 0)
        return -EINVAL;
    dev = tcp_default_dev();
    start = monotonic_us();
    for (;;)
    {
        uint64_t flags = spin_lock_irqsave(&g_tcp.lock);
        int state;
        int err;
        uint32_t n;
        uint32_t i;

        if (!pcb->used)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return -EIO;
        }
        err = pcb->err;
        if (err < 0)
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return err;
        }
        if (pcb->rx_count > 0)
        {
            n = (uint32_t)pcb->rx_count < cap ? (uint32_t)pcb->rx_count : cap;
            for (i = 0; i < n; i++)
            {
                ((uint8_t *)buf)[i] = pcb->rx_buf[pcb->rx_head];
                pcb->rx_head =
                    (uint16_t)((pcb->rx_head + 1u) % TCP_RX_BUF);
            }
            pcb->rx_count = (uint16_t)(pcb->rx_count - (uint16_t)n);
            pcb->rcv_wnd = tcp_rx_window(pcb);
            state = pcb->state;
            if (state == TCP_ESTABLISHED || state == TCP_FIN_WAIT_1 ||
                state == TCP_FIN_WAIT_2 || state == TCP_CLOSE_WAIT)
                tcp_send_ack_locked(pcb);
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return (int)n;
        }
        state = pcb->state;
        if (state == TCP_ESTABLISHED || state == TCP_CLOSE_WAIT ||
            state == TCP_FIN_WAIT_1 || state == TCP_FIN_WAIT_2)
        {
            if (nonblock)
            {
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -EAGAIN;
            }
        }
        else if (state == TCP_CLOSED || state == TCP_TIME_WAIT ||
                 state == TCP_CLOSING || state == TCP_LAST_ACK)
        {
            int eof = pcb->peer_fin || pcb->fin_sent || pcb->err < 0;

            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return eof ? 0 : -ENOTCONN;
        }
        else
        {
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            return -ENOTCONN;
        }
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        if (monotonic_us() - start >= TCP_RECV_TIMEOUT_US)
            return -ETIMEDOUT;
        if (dev != NULL)
            net_input_tick(dev);
        tcp_tick();
        __asm__ volatile("pause");
    }
}

int tcp_shutdown(tcp_pcb_t *pcb, int how)
{
    uint64_t flags;
    uint64_t now;

    if (pcb == NULL)
        return -EINVAL;
    if (how != TCP_SHUT_RD && how != TCP_SHUT_WR && how != TCP_SHUT_RDWR)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EINVAL;
    }
    if (how == TCP_SHUT_RD)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return 0;
    }
    if (pcb->fin_sent || pcb->state == TCP_CLOSED ||
        pcb->state == TCP_SYN_SENT || pcb->state == TCP_LISTEN)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return pcb->state == TCP_CLOSED || pcb->state == TCP_SYN_SENT ||
                       pcb->state == TCP_LISTEN
                   ? -ENOTCONN
                   : 0;
    }
    now = monotonic_us();
    if (pcb->state == TCP_ESTABLISHED || pcb->state == TCP_CLOSE_WAIT)
    {
        pcb->fin_seq = pcb->snd_nxt;
        pcb->fin_sent = 1;
        pcb->fin_acked = 0;
        pcb->snd_nxt = pcb->fin_seq + 1u;
        pcb->state = pcb->state == TCP_ESTABLISHED ? TCP_FIN_WAIT_1
                                                   : TCP_LAST_ACK;
        pcb->rto_deadline_us = now + TCP_RTO_US;
        pcb->retries = 0;
        (void)tcp_emit_locked(pcb, pcb->fin_seq, pcb->rcv_nxt,
                              TCP_FIN | TCP_ACK, NULL, 0);
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return 0;
}

void tcp_close(tcp_pcb_t *pcb)
{
    uint64_t flags;
    uint64_t now;
    int idx;
    int i;

    if (pcb == NULL)
        return;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return;
    }
    idx = (int)(pcb - g_tcp.pcbs);
    if (pcb->state == TCP_LISTEN)
    {
        for (i = 0; i < TCP_PCB_MAX; i++)
        {
            tcp_pcb_t *c = &g_tcp.pcbs[i];

            if (i != idx && c->used && c->parent_listener == idx)
                tcp_pcb_clear_locked(c);
        }
        tcp_pcb_clear_locked(pcb);
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return;
    }
    if (pcb->state == TCP_SYN_RCVD)
    {
        if (pcb->parent_listener >= 0)
            tcp_remove_from_accept_locked(pcb->parent_listener, idx);
        tcp_pcb_clear_locked(pcb);
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return;
    }
    if (pcb->state == TCP_CLOSED || pcb->state == TCP_SYN_SENT)
    {
        tcp_pcb_clear_locked(pcb);
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return;
    }

    now = monotonic_us();
    pcb->orphan = 1;
    if (!pcb->fin_sent &&
        (pcb->state == TCP_ESTABLISHED || pcb->state == TCP_CLOSE_WAIT))
    {
        pcb->fin_seq = pcb->snd_nxt;
        pcb->fin_sent = 1;
        pcb->fin_acked = 0;
        pcb->snd_nxt = pcb->fin_seq + 1u;
        pcb->rto_deadline_us = now + TCP_RTO_US;
        pcb->retries = 0;
        pcb->state = pcb->state == TCP_ESTABLISHED ? TCP_FIN_WAIT_1
                                                   : TCP_LAST_ACK;
        (void)tcp_emit_locked(pcb, pcb->fin_seq, pcb->rcv_nxt,
                              TCP_FIN | TCP_ACK, NULL, 0);
    }
    if (pcb->state == TCP_TIME_WAIT && pcb->time_wait_deadline_us == 0)
        pcb->time_wait_deadline_us = now + TCP_TIME_WAIT_US;
    if (pcb->state == TCP_FIN_WAIT_2 && pcb->time_wait_deadline_us == 0)
        pcb->time_wait_deadline_us = now + TCP_FIN_WAIT2_TIMEOUT_US;
    spin_unlock_irqrestore(&g_tcp.lock, flags);
}

int tcp_peer_info(tcp_pcb_t *pcb, uint32_t *ip_be, uint16_t *port_host)
{
    uint64_t flags;

    if (pcb == NULL)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used || pcb->state == TCP_CLOSED || pcb->state == TCP_LISTEN)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -ENOTCONN;
    }
    if (ip_be != NULL)
        *ip_be = pcb->remote_ip_be;
    if (port_host != NULL)
        *port_host = pcb->remote_port;
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return 0;
}

int tcp_local_info(tcp_pcb_t *pcb, uint32_t *ip_be, uint16_t *port_host)
{
    uint64_t flags;

    if (pcb == NULL)
        return -EINVAL;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return -EINVAL;
    }
    if (ip_be != NULL)
        *ip_be = pcb->local_ip_be;
    if (port_host != NULL)
        *port_host = pcb->local_port;
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return 0;
}

static void tcp_process_segment_locked(tcp_pcb_t *pcb, netdev_t *dev,
                                       const uint8_t *frame, uint32_t src_ip,
                                       uint16_t src_port, uint16_t dst_port,
                                       uint32_t seq, uint32_t ack,
                                       uint8_t flags, uint16_t window,
                                       const uint8_t *payload,
                                       uint16_t payload_len)
{
    int idx = (int)(pcb - g_tcp.pcbs);
    int ack_required = 0;

    if (flags & TCP_RST)
    {
        if (pcb->state == TCP_SYN_RCVD)
        {
            if (pcb->parent_listener >= 0)
                tcp_remove_from_accept_locked(pcb->parent_listener, idx);
            tcp_pcb_clear_locked(pcb);
            return;
        }
        if (pcb->state == TCP_TIME_WAIT && pcb->orphan)
        {
            tcp_pcb_clear_locked(pcb);
            return;
        }
        pcb->err = pcb->state == TCP_SYN_SENT ? -ECONNREFUSED : -ECONNRESET;
        pcb->state = TCP_CLOSED;
        pcb->rto_deadline_us = 0;
        if (pcb->orphan)
            tcp_pcb_clear_locked(pcb);
        return;
    }

    (void)dev;
    (void)frame;
    (void)src_ip;
    (void)src_port;
    (void)dst_port;

    switch (pcb->state)
    {
    case TCP_SYN_SENT:
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) &&
            ack == pcb->snd_nxt)
        {
            pcb->irs = seq;
            pcb->rcv_nxt = seq + 1u;
            pcb->snd_una = ack;
            pcb->snd_wnd = window;
            pcb->state = TCP_ESTABLISHED;
            pcb->rto_deadline_us = 0;
            pcb->retries = 0;
            pcb->rcv_wnd = TCP_RX_BUF;
            tcp_send_ack_locked(pcb);
        }
        return;
    case TCP_SYN_RCVD:
        if ((flags & TCP_SYN) && !(flags & TCP_ACK))
        {
            if (seq == pcb->irs)
                (void)tcp_emit_locked(pcb, pcb->iss, pcb->rcv_nxt,
                                      TCP_SYN | TCP_ACK, NULL, 0);
            return;
        }
        if (!(flags & TCP_ACK) || ack != pcb->snd_nxt)
            return;
        pcb->snd_una = ack;
        pcb->snd_wnd = window;
        pcb->state = TCP_ESTABLISHED;
        pcb->rto_deadline_us = 0;
        pcb->retries = 0;
        if (pcb->parent_listener >= 0)
        {
            int li = pcb->parent_listener;

            if (!tcp_push_accept_locked(li, idx))
            {
                tcp_pcb_clear_locked(pcb);
                return;
            }
        }
        break;
    case TCP_LISTEN:
    case TCP_CLOSED:
        return;
    default:
        break;
    }

    if (flags & TCP_ACK)
    {
        if (seq_gt(ack, pcb->snd_una) && !seq_gt(ack, pcb->snd_nxt))
            pcb->snd_una = ack;
        pcb->snd_wnd = window;
        if (pcb->fin_sent && !pcb->fin_acked && ack == pcb->snd_nxt)
        {
            pcb->fin_acked = 1;
            pcb->rto_deadline_us = 0;
            pcb->retries = 0;
            if (pcb->state == TCP_FIN_WAIT_1)
            {
                if (pcb->peer_fin)
                {
                    pcb->state = TCP_TIME_WAIT;
                    pcb->time_wait_deadline_us =
                        monotonic_us() + TCP_TIME_WAIT_US;
                }
                else
                {
                    pcb->state = TCP_FIN_WAIT_2;
                    if (pcb->orphan)
                        pcb->time_wait_deadline_us =
                            monotonic_us() + TCP_FIN_WAIT2_TIMEOUT_US;
                }
            }
            else if (pcb->state == TCP_CLOSING)
            {
                pcb->state = TCP_TIME_WAIT;
                pcb->time_wait_deadline_us =
                    monotonic_us() + TCP_TIME_WAIT_US;
            }
            else if (pcb->state == TCP_LAST_ACK)
            {
                pcb->state = TCP_CLOSED;
                if (pcb->orphan)
                {
                    tcp_pcb_clear_locked(pcb);
                    return;
                }
            }
        }
    }

    if (pcb->state == TCP_TIME_WAIT)
    {
        if ((flags & TCP_FIN) || payload_len > 0)
        {
            tcp_send_ack_locked(pcb);
            if (pcb->time_wait_deadline_us != 0)
                pcb->time_wait_deadline_us = monotonic_us() + TCP_TIME_WAIT_US;
        }
        return;
    }

    if (payload_len > 0)
    {
        if (pcb->state == TCP_ESTABLISHED || pcb->state == TCP_FIN_WAIT_1 ||
            pcb->state == TCP_FIN_WAIT_2)
        {
            uint32_t data_seq = seq;
            uint16_t dlen = payload_len;
            const uint8_t *dptr = payload;

            if (seq_lt(data_seq, pcb->rcv_nxt))
            {
                uint32_t skip = pcb->rcv_nxt - data_seq;

                if (skip >= (uint32_t)dlen)
                {
                    dlen = 0;
                }
                else
                {
                    dptr += skip;
                    data_seq += skip;
                    dlen = (uint16_t)(dlen - skip);
                }
            }
            if (dlen > 0 && data_seq == pcb->rcv_nxt)
            {
                uint32_t space = TCP_RX_BUF - (uint32_t)pcb->rx_count;
                uint32_t take = (uint32_t)dlen < space ? (uint32_t)dlen : space;
                uint32_t i;

                for (i = 0; i < take; i++)
                {
                    pcb->rx_buf[pcb->rx_tail] = dptr[i];
                    pcb->rx_tail =
                        (uint16_t)((pcb->rx_tail + 1u) % TCP_RX_BUF);
                }
                pcb->rx_count = (uint16_t)(pcb->rx_count + (uint16_t)take);
                pcb->rcv_nxt += take;
                pcb->rcv_wnd = tcp_rx_window(pcb);
                ack_required = 1;
            }
            else if (payload_len > 0)
            {
                /* 重叠/乱序/超窗：ACK 当前 rcv_nxt 触发对端重传。 */
                ack_required = 1;
            }
        }
        else
        {
            ack_required = 1;
        }
    }

    if (flags & TCP_FIN)
    {
        uint32_t fin_seq = seq + (uint32_t)payload_len;

        if (pcb->state == TCP_ESTABLISHED || pcb->state == TCP_FIN_WAIT_1 ||
            pcb->state == TCP_FIN_WAIT_2)
        {
            if (!pcb->peer_fin && fin_seq == pcb->rcv_nxt)
            {
                pcb->rcv_nxt += 1u;
                pcb->peer_fin = 1;
                if (pcb->state == TCP_ESTABLISHED)
                {
                    pcb->state = TCP_CLOSE_WAIT;
                }
                else if (pcb->state == TCP_FIN_WAIT_1)
                {
                    if (pcb->fin_acked)
                    {
                        pcb->state = TCP_TIME_WAIT;
                        pcb->time_wait_deadline_us =
                            monotonic_us() + TCP_TIME_WAIT_US;
                    }
                    else
                    {
                        pcb->state = TCP_CLOSING;
                    }
                }
                else
                {
                    pcb->state = TCP_TIME_WAIT;
                    pcb->time_wait_deadline_us =
                        monotonic_us() + TCP_TIME_WAIT_US;
                }
                ack_required = 1;
            }
            else
            {
                ack_required = 1;
            }
        }
        else if (pcb->peer_fin)
        {
            ack_required = 1;
        }
    }

    if (ack_required)
        tcp_send_ack_locked(pcb);
}

void tcp_tick(void)
{
    uint64_t flags = spin_lock_irqsave(&g_tcp.lock);
    uint64_t now = monotonic_us();
    int i;

    for (i = 0; i < TCP_PCB_MAX; i++)
    {
        tcp_pcb_t *pcb = &g_tcp.pcbs[i];

        if (!pcb->used)
            continue;
        if (pcb->orphan && pcb->state == TCP_CLOSED)
        {
            tcp_pcb_clear_locked(pcb);
            continue;
        }
        if (pcb->orphan && pcb->state == TCP_TIME_WAIT &&
            pcb->time_wait_deadline_us != 0 &&
            now >= pcb->time_wait_deadline_us)
        {
            tcp_pcb_clear_locked(pcb);
            continue;
        }
        if (pcb->orphan && pcb->state == TCP_FIN_WAIT_2 &&
            pcb->time_wait_deadline_us != 0 &&
            now >= pcb->time_wait_deadline_us)
        {
            tcp_pcb_clear_locked(pcb);
            continue;
        }
        if (pcb->state == TCP_SYN_SENT || pcb->state == TCP_SYN_RCVD)
        {
            if (pcb->rto_deadline_us != 0 && now >= pcb->rto_deadline_us)
            {
                if (pcb->retries >= TCP_MAX_RETRIES)
                {
                    int child = pcb->parent_listener >= 0;

                    pcb->err = -ETIMEDOUT;
                    pcb->rto_deadline_us = 0;
                    pcb->state = TCP_CLOSED;
                    if (child || pcb->orphan)
                        tcp_pcb_clear_locked(pcb);
                }
                else
                {
                    pcb->retries++;
                    pcb->rto_deadline_us = now + tcp_rto_delay(pcb->retries);
                    if (pcb->state == TCP_SYN_SENT)
                        (void)tcp_emit_locked(pcb, pcb->iss, 0, TCP_SYN,
                                              NULL, 0);
                    else
                        (void)tcp_emit_locked(pcb, pcb->iss, pcb->rcv_nxt,
                                              TCP_SYN | TCP_ACK, NULL, 0);
                }
            }
            continue;
        }
        if (pcb->fin_sent && !pcb->fin_acked &&
            (pcb->state == TCP_FIN_WAIT_1 || pcb->state == TCP_CLOSING ||
             pcb->state == TCP_LAST_ACK))
        {
            if (pcb->rto_deadline_us == 0)
                pcb->rto_deadline_us = now + TCP_RTO_US;
            if (now >= pcb->rto_deadline_us)
            {
                if (pcb->retries >= TCP_MAX_RETRIES)
                {
                    pcb->err = -ETIMEDOUT;
                    pcb->rto_deadline_us = 0;
                    pcb->state = TCP_CLOSED;
                    if (pcb->orphan)
                    {
                        tcp_pcb_clear_locked(pcb);
                        continue;
                    }
                }
                else
                {
                    pcb->retries++;
                    pcb->rto_deadline_us = now + tcp_rto_delay(pcb->retries);
                    (void)tcp_emit_locked(pcb, pcb->fin_seq, pcb->rcv_nxt,
                                          TCP_FIN | TCP_ACK, NULL, 0);
                }
            }
        }
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);
}

void tcp_on_frame(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                  uint16_t tcp_offset, uint16_t tcp_len)
{
    const uint8_t *th;
    uint8_t flags;
    uint8_t hdr_len;
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t window;
    uint32_t seq;
    uint32_t ack;
    uint32_t local_ip;
    const uint8_t *payload;
    uint16_t payload_len;
    uint64_t lock_flags;
    tcp_pcb_t *pcb;
    int listener_idx;

    if (dev == NULL || frame == NULL || tcp_len < TCP_HDR_LEN)
        return;
    if ((uint32_t)tcp_offset + (uint32_t)tcp_len > NET_FRAME_MAX)
        return;
    th = frame + tcp_offset;
    hdr_len = (uint8_t)((th[12] >> 4) * 4u);
    if (hdr_len < TCP_HDR_LEN || hdr_len > tcp_len)
        return;
    local_ip = netcfg_our_ip();
    if (net_checksum(th, tcp_len,
                     tcp_pseudo_sum(src_ip_be, local_ip, tcp_len)) != 0)
        return;
    src_port = net_rd16(th + 0);
    dst_port = net_rd16(th + 2);
    seq = net_rd32(th + 4);
    ack = net_rd32(th + 8);
    flags = th[13];
    window = net_rd16(th + 14);
    payload = th + hdr_len;
    payload_len = (uint16_t)(tcp_len - hdr_len);

    lock_flags = spin_lock_irqsave(&g_tcp.lock);
    pcb = tcp_find_conn_locked(src_ip_be, src_port, dst_port);
    if (pcb == NULL)
    {
        listener_idx = tcp_find_listener_locked(dst_port);
        if (listener_idx >= 0 && (flags & TCP_SYN) &&
            !(flags & TCP_ACK) && !(flags & TCP_RST))
        {
            (void)tcp_create_child_locked(listener_idx, src_ip_be, src_port,
                                          dst_port, seq, window, frame + 6);
        }
        else if (!(flags & TCP_RST))
        {
            if (flags & TCP_ACK)
            {
                tcp_send_reset_locked(dev, frame, src_ip_be, src_port,
                                      dst_port, ack, 0, TCP_RST);
            }
            else
            {
                uint32_t seg_len = (uint32_t)payload_len +
                                   ((flags & TCP_SYN) ? 1u : 0u) +
                                   ((flags & TCP_FIN) ? 1u : 0u);

                tcp_send_reset_locked(dev, frame, src_ip_be, src_port,
                                      dst_port, 0, seq + seg_len,
                                      TCP_RST | TCP_ACK);
            }
        }
        spin_unlock_irqrestore(&g_tcp.lock, lock_flags);
        return;
    }
    kernel_memcpy(pcb->peer_mac, frame + 6, 6);
    pcb->peer_mac_valid = 1;
    tcp_process_segment_locked(pcb, dev, frame, src_ip_be, src_port, dst_port,
                               seq, ack, flags, window, payload, payload_len);
    spin_unlock_irqrestore(&g_tcp.lock, lock_flags);
}

int tcp_snapshot(csos_netstat_entry_t *out, unsigned long cap)
{
    uint64_t flags = spin_lock_irqsave(&g_tcp.lock);
    uint32_t i;
    unsigned long n = 0;

    if (out != NULL)
    {
        for (i = 0; i < TCP_PCB_MAX && n < cap; i++)
        {
            tcp_pcb_t *p = &g_tcp.pcbs[i];
            csos_netstat_entry_t *e;

            if (!p->used || p->state == TCP_CLOSED)
                continue;
            e = &out[n];
            kernel_memset(e, 0, (uint32_t)sizeof(*e));
            e->local_ip = p->local_ip_be != 0 ? p->local_ip_be
                                               : netcfg_our_ip();
            e->remote_ip = p->remote_ip_be;
            e->local_port = p->local_port;
            e->remote_port = p->remote_port;
            e->state = p->state;
            e->rx_pending = p->rx_count;
            n++;
        }
    }
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return (int)n;
}
