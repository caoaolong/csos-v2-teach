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
#include <kernel/poll.h>
#include <kernel/sched.h>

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

static uint64_t tcp_rto_delay(tcp_pcb_t *pcb, uint8_t retries)
{
    uint64_t base = (pcb != NULL && pcb->rto_us != 0) ? pcb->rto_us
                                                      : TCP_RTO_US;
    uint32_t shift = retries > 5u ? 5u : retries;

    return base << shift;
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
    uint32_t reserved = 0;
    int i;

    /* 乱序缓存中的数据同样占用接收窗口，避免对端在空洞未补齐时
     * 继续发送超出接收缓冲容量的数据。 */
    for (i = 0; i < TCP_OOO_MAX; i++)
        reserved += (uint32_t)pcb->ooo[i].len;
    if (free_bytes > reserved)
        free_bytes -= reserved;
    else
        free_bytes = 0;
    if (free_bytes > 65535u)
        free_bytes = 65535u;
    return (uint16_t)free_bytes;
}

static int seq_le(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) <= 0;
}

/* 把乱序缓存中与 rcv_nxt 衔接的段按序搬入 rx_buf，支持重叠段裁剪。 */
static int tcp_ooo_drain_locked(tcp_pcb_t *pcb)
{
    int moved = 0;

    for (;;)
    {
        tcp_ooo_seg_t *best = NULL;
        uint32_t skip;
        uint32_t avail;
        uint32_t space;
        uint32_t take;
        uint32_t i;

        for (i = 0; i < TCP_OOO_MAX; i++)
        {
            tcp_ooo_seg_t *s = &pcb->ooo[i];

            if (s->len == 0)
                continue;
            if (seq_le(s->seq, pcb->rcv_nxt) &&
                seq_gt(s->seq + (uint32_t)s->len, pcb->rcv_nxt))
            {
                if (best == NULL || seq_lt(s->seq, best->seq))
                    best = s;
            }
            else if (seq_le(s->seq + (uint32_t)s->len, pcb->rcv_nxt))
            {
                /* 已被其他段或后续数据完全覆盖，释放。 */
                s->len = 0;
                pcb->ooo_count--;
            }
        }
        if (best == NULL)
            break;

        skip = pcb->rcv_nxt - best->seq;
        avail = (uint32_t)best->len - skip;
        space = TCP_RX_BUF - (uint32_t)pcb->rx_count;
        take = avail < space ? avail : space;
        if (take == 0)
            break;
        for (i = 0; i < take; i++)
        {
            pcb->rx_buf[pcb->rx_tail] = best->data[skip + i];
            pcb->rx_tail = (uint16_t)((pcb->rx_tail + 1u) % TCP_RX_BUF);
        }
        pcb->rx_count = (uint16_t)(pcb->rx_count + (uint16_t)take);
        pcb->rcv_nxt += take;
        moved = 1;
        if (take == avail)
        {
            best->len = 0;
            pcb->ooo_count--;
        }
        else
        {
            /* 接收缓冲暂时满：保留剩余字节，待上层读走后继续。 */
            uint32_t rem = avail - take;

            for (i = 0; i < rem; i++)
                best->data[i] = best->data[skip + take + i];
            best->seq = pcb->rcv_nxt;
            best->len = (uint16_t)rem;
            break;
        }
    }
    if (moved)
        pcb->rcv_wnd = tcp_rx_window(pcb);
    return moved;
}

static int tcp_ooo_insert_locked(tcp_pcb_t *pcb, uint32_t seq,
                                 const uint8_t *data, uint16_t len)
{
    int i;
    tcp_ooo_seg_t *slot = NULL;
    int already = 0;

    for (i = 0; i < TCP_OOO_MAX; i++)
    {
        tcp_ooo_seg_t *s = &pcb->ooo[i];

        if (s->len == 0)
        {
            if (slot == NULL)
                slot = s;
            continue;
        }
        if (seq_le(s->seq + (uint32_t)s->len, pcb->rcv_nxt))
        {
            s->len = 0;
            pcb->ooo_count--;
            if (slot == NULL)
                slot = s;
            continue;
        }
        if (seq_le(s->seq, seq) &&
            seq_le(seq + (uint32_t)len, s->seq + (uint32_t)s->len))
            already = 1; /* 已有段完全覆盖本次数据 */
        else if (seq_le(seq, s->seq) &&
                 seq_le(s->seq + (uint32_t)s->len, seq + (uint32_t)len))
        {
            /* 新段覆盖旧段，回收旧段槽位。 */
            s->len = 0;
            pcb->ooo_count--;
            if (slot == NULL)
                slot = s;
        }
    }
    if (already)
        return 1;
    if (slot == NULL || pcb->ooo_count >= TCP_OOO_MAX)
        return 0;
    slot->seq = seq;
    slot->len = len;
    kernel_memcpy(slot->data, data, len);
    pcb->ooo_count++;
    return 1;
}

/* 将接收状态机切换到 peer FIN 已消费后的状态。 */
static void tcp_accept_peer_fin_locked(tcp_pcb_t *pcb)
{
    pcb->rcv_nxt += 1u;
    pcb->peer_fin = 1;
    pcb->peer_fin_seen = 0;
    if (pcb->state == TCP_ESTABLISHED)
    {
        pcb->state = TCP_CLOSE_WAIT;
    }
    else if (pcb->state == TCP_FIN_WAIT_1)
    {
        if (pcb->fin_acked)
        {
            pcb->state = TCP_TIME_WAIT;
            pcb->time_wait_deadline_us = monotonic_us() + TCP_TIME_WAIT_US;
        }
        else
        {
            pcb->state = TCP_CLOSING;
        }
    }
    else if (pcb->state == TCP_FIN_WAIT_2)
    {
        pcb->state = TCP_TIME_WAIT;
        pcb->time_wait_deadline_us = monotonic_us() + TCP_TIME_WAIT_US;
    }
}

/* 挂起的乱序 FIN 在 rcv_nxt 追平时被消费，返回 1 表示需回 ACK。 */
static int tcp_try_pending_fin_locked(tcp_pcb_t *pcb)
{
    if (!pcb->peer_fin && pcb->peer_fin_seen &&
        pcb->peer_fin_seq == pcb->rcv_nxt &&
        (pcb->state == TCP_ESTABLISHED || pcb->state == TCP_FIN_WAIT_1 ||
         pcb->state == TCP_FIN_WAIT_2))
    {
        tcp_accept_peer_fin_locked(pcb);
        return 1;
    }
    return 0;
}

static void tcp_pcb_clear_locked(tcp_pcb_t *pcb)
{
    kernel_memset(pcb, 0, (uint32_t)sizeof(*pcb));
    pcb->parent_listener = -1;
    pcb->state = TCP_CLOSED;
    pcb->cwnd = TCP_INIT_CWND;
    pcb->ssthresh = TCP_INIT_SSTHRESH;
    pcb->rto_us = (uint32_t)TCP_RTO_US;
}

/* ---- 拥塞控制与 RTT/RTO 估算 ---- */

static void tcp_cc_set_cwnd_locked(tcp_pcb_t *pcb, uint32_t cwnd)
{
    if (cwnd < TCP_MSS)
        cwnd = TCP_MSS;
    if (cwnd > TCP_MAX_CWND)
        cwnd = TCP_MAX_CWND;
    pcb->cwnd = cwnd;
}

static void tcp_cc_init_locked(tcp_pcb_t *pcb)
{
    pcb->cwnd = TCP_INIT_CWND;
    pcb->ssthresh = TCP_INIT_SSTHRESH;
    pcb->dup_acks = 0;
    pcb->in_fast_recovery = 0;
    pcb->fast_retransmit_pending = 0;
    pcb->srtt_us = 0;
    pcb->rttvar_us = 0;
    pcb->rto_us = (uint32_t)TCP_RTO_US;
    pcb->rtt_seq = 0;
    pcb->rtt_start_us = 0;
}

static void tcp_rtt_sample_locked(tcp_pcb_t *pcb, uint64_t now)
{
    uint64_t elapsed;
    uint32_t sample;
    uint32_t diff;
    uint32_t rto;

    if (pcb->rtt_seq == 0 || pcb->rtt_start_us == 0)
        return;
    elapsed = now - pcb->rtt_start_us;
    if (elapsed < 1000ull)
        elapsed = 1000ull;
    if (elapsed > TCP_MAX_RTO_US)
        elapsed = TCP_MAX_RTO_US;
    sample = (uint32_t)elapsed;
    if (pcb->srtt_us == 0)
    {
        pcb->srtt_us = sample;
        pcb->rttvar_us = sample / 2u;
    }
    else
    {
        diff = pcb->srtt_us > sample ? pcb->srtt_us - sample
                                     : sample - pcb->srtt_us;
        pcb->rttvar_us = (3u * pcb->rttvar_us + diff) / 4u;
        pcb->srtt_us = (7u * pcb->srtt_us + sample) / 8u;
    }
    rto = pcb->srtt_us + 4u * pcb->rttvar_us;
    if (rto < TCP_MIN_RTO_US)
        rto = (uint32_t)TCP_MIN_RTO_US;
    if (rto > TCP_MAX_RTO_US)
        rto = (uint32_t)TCP_MAX_RTO_US;
    pcb->rto_us = rto;
    pcb->rtt_seq = 0;
    pcb->rtt_start_us = 0;
}

/* 收到推进 snd_una 的新 ACK：慢启动/拥塞避免，或退出快速恢复。 */
static void tcp_cc_on_new_ack_locked(tcp_pcb_t *pcb, uint32_t acked,
                                     uint64_t now)
{
    if (pcb->in_fast_recovery)
    {
        pcb->dup_acks = 0;
        if (!seq_lt(pcb->snd_una, pcb->snd_max))
        {
            /* 累计 ACK 覆盖全部在途数据：退出快速恢复。 */
            pcb->in_fast_recovery = 0;
            tcp_cc_set_cwnd_locked(pcb, pcb->ssthresh);
        }
        else
        {
            /* NewReno 部分 ACK：立即重传新的 snd_una，保持在恢复阶段。 */
            pcb->fast_retransmit_pending = 1;
            tcp_cc_set_cwnd_locked(pcb, pcb->ssthresh + 3u * TCP_MSS);
            pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
            pcb->retries = 0;
            pcb->rtt_seq = 0;
        }
        return;
    }
    pcb->dup_acks = 0;
    if (pcb->cwnd < pcb->ssthresh)
    {
        tcp_cc_set_cwnd_locked(pcb, pcb->cwnd + acked);
    }
    else
    {
        uint32_t inc = (TCP_MSS * TCP_MSS) / pcb->cwnd;

        if (inc == 0)
            inc = 1;
        tcp_cc_set_cwnd_locked(pcb, pcb->cwnd + inc);
    }
}

/* 连续重复 ACK：3 次触发快速重传/快速恢复，恢复期内每个重复 ACK 膨胀 1 MSS。 */
static void tcp_cc_on_dup_ack_locked(tcp_pcb_t *pcb, uint64_t now)
{
    uint32_t flight = pcb->snd_max - pcb->snd_una;

    if (flight == 0)
        return;
    if (pcb->in_fast_recovery)
    {
        tcp_cc_set_cwnd_locked(pcb, pcb->cwnd + TCP_MSS);
        return;
    }
    pcb->dup_acks++;
    if (pcb->dup_acks == 3)
    {
        uint32_t half = flight / 2u;

        if (half < 2u * TCP_MSS)
            half = 2u * TCP_MSS;
        pcb->ssthresh = half;
        pcb->in_fast_recovery = 1;
        pcb->fast_retransmit_pending = 1;
        tcp_cc_set_cwnd_locked(pcb, pcb->ssthresh + 3u * TCP_MSS);
        pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
        pcb->retries = 0;
        pcb->rtt_seq = 0; /* Karn：重传段不做 RTT 采样 */
    }
}

/* RTO 超时：ssthresh 减半、cwnd 回落 1 MSS，回到慢启动。 */
static void tcp_cc_on_rto_locked(tcp_pcb_t *pcb)
{
    uint32_t flight = pcb->snd_max - pcb->snd_una;
    uint32_t half = flight / 2u;

    if (half < 2u * TCP_MSS)
        half = 2u * TCP_MSS;
    pcb->ssthresh = half;
    pcb->in_fast_recovery = 0;
    pcb->dup_acks = 0;
    pcb->fast_retransmit_pending = 0;
    pcb->rtt_seq = 0;
    pcb->rtt_start_us = 0;
    tcp_cc_set_cwnd_locked(pcb, TCP_MSS);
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
    c->snd_max = c->snd_nxt;
    c->rcv_nxt = seq + 1u;
    c->irs = seq;
    c->snd_wnd = window;
    c->rcv_wnd = TCP_RX_BUF;
    c->parent_listener = (int8_t)listener_idx;
    tcp_cc_init_locked(c);
    c->rto_deadline_us = monotonic_us() + c->rto_us;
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
        /* 让出 CPU，避免空转抢锁导致收包路径长期拿不到 g_tcp.lock。 */
        sched_sleep_jiffies(1);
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
    pcb->snd_max = pcb->snd_nxt;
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
    tcp_cc_init_locked(pcb);
    pcb->rto_deadline_us = 0;
    pcb->time_wait_deadline_us = 0;
    spin_unlock_irqrestore(&g_tcp.lock, flags);

    if (arp_resolve(dev, hop, mac) != 0)
        return -ENOENT;
    flags = spin_lock_irqsave(&g_tcp.lock);
    kernel_memcpy(pcb->peer_mac, mac, 6);
    pcb->peer_mac_valid = 1;
    pcb->state = TCP_SYN_SENT;
    pcb->rto_deadline_us = monotonic_us() + pcb->rto_us;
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
    const uint8_t *bytes = (const uint8_t *)data;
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
        uint64_t now;
        uint32_t off;
        uint32_t chunk;
        uint32_t flight;
        uint32_t eff_wnd;
        uint32_t sent_off;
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
        now = monotonic_us();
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

        /* 1. 快速重传/NewReno 部分 ACK 请求：立即重传 snd_una 处的报文段。 */
        if (pcb->fast_retransmit_pending)
        {
            pcb->fast_retransmit_pending = 0;
            chunk = len - off;
            if (chunk > TCP_MSS)
                chunk = TCP_MSS;
            if (pcb->snd_wnd != 0 && chunk > pcb->snd_wnd)
                chunk = pcb->snd_wnd;
            if (chunk == 0)
                chunk = 1;
            rc = tcp_emit_locked(pcb, pcb->snd_una, pcb->rcv_nxt,
                                 TCP_ACK | TCP_PSH, bytes + off, chunk);
            if (rc != 0)
            {
                pcb->err = -EIO;
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -EIO;
            }
            pcb->rtt_seq = 0;
            pcb->rtt_start_us = 0;
            spin_unlock_irqrestore(&g_tcp.lock, flags);
            if (dev != NULL)
                net_input_tick(dev);
            tcp_tick();
            __asm__ volatile("pause");
            continue;
        }

        flight = pcb->snd_nxt - pcb->snd_una;
        if (flight == 0 && pcb->snd_wnd == 0)
        {
            /* 零窗口：启动持续定时器，超时后发 1 字节探测。 */
            if (pcb->rto_deadline_us == 0)
                pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
        }

        /* 2. 重传超时（RTO）：拥塞窗口降为 1 MSS，回退到 snd_una 重传。 */
        if (pcb->rto_deadline_us != 0 && now >= pcb->rto_deadline_us)
        {
            if (pcb->retries >= TCP_MAX_RETRIES)
            {
                pcb->err = -ETIMEDOUT;
                pcb->rto_deadline_us = 0;
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -ETIMEDOUT;
            }
            pcb->retries++;
            tcp_cc_on_rto_locked(pcb);
            pcb->rto_deadline_us = now + tcp_rto_delay(pcb, pcb->retries);
            pcb->snd_nxt = pcb->snd_una;
            chunk = len - off;
            if (chunk > TCP_MSS)
                chunk = TCP_MSS;
            if (pcb->snd_wnd != 0 && chunk > pcb->snd_wnd)
                chunk = pcb->snd_wnd;
            if (chunk == 0)
                chunk = 1;
            rc = tcp_emit_locked(pcb, pcb->snd_una, pcb->rcv_nxt,
                                 TCP_ACK | TCP_PSH, bytes + off, chunk);
            if (rc != 0)
            {
                pcb->err = -EIO;
                spin_unlock_irqrestore(&g_tcp.lock, flags);
                return -EIO;
            }
            pcb->snd_nxt = pcb->snd_una + chunk;
            if (seq_gt(pcb->snd_nxt, pcb->snd_max))
                pcb->snd_max = pcb->snd_nxt;
        }
        else
        {
            /* 3. 正常发送：在 min(cwnd, snd_wnd) 允许范围内填充多个报文段。 */
            if (seq_lt(pcb->snd_nxt, pcb->snd_una))
                pcb->snd_nxt = pcb->snd_una;
            flight = pcb->snd_nxt - pcb->snd_una;
            eff_wnd = pcb->snd_wnd < pcb->cwnd ? pcb->snd_wnd : pcb->cwnd;
            sent_off = pcb->snd_nxt - base;
            if (sent_off < off)
                sent_off = off;
            if (sent_off > len)
                sent_off = len;
            while (sent_off < len && flight < eff_wnd)
            {
                uint32_t seq = pcb->snd_nxt;
                uint32_t avail = eff_wnd - flight;

                chunk = len - sent_off;
                if (chunk > TCP_MSS)
                    chunk = TCP_MSS;
                if (chunk > avail)
                    chunk = avail;
                if (chunk == 0)
                    break;
                rc = tcp_emit_locked(pcb, seq, pcb->rcv_nxt,
                                     TCP_ACK | TCP_PSH, bytes + sent_off,
                                     chunk);
                if (rc != 0)
                {
                    pcb->err = -EIO;
                    spin_unlock_irqrestore(&g_tcp.lock, flags);
                    return -EIO;
                }
                if (pcb->rto_deadline_us == 0)
                    pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
                if (pcb->rtt_seq == 0)
                {
                    pcb->rtt_seq = seq + chunk;
                    pcb->rtt_start_us = now;
                }
                pcb->snd_nxt = seq + chunk;
                if (seq_gt(pcb->snd_nxt, pcb->snd_max))
                    pcb->snd_max = pcb->snd_nxt;
                sent_off += chunk;
                flight += chunk;
            }
        }
        spin_unlock_irqrestore(&g_tcp.lock, flags);

        if (dev != NULL)
            net_input_tick(dev);
        tcp_tick();
        __asm__ volatile("pause");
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
        pcb->snd_max = pcb->snd_nxt;
        pcb->state = pcb->state == TCP_ESTABLISHED ? TCP_FIN_WAIT_1
                                                   : TCP_LAST_ACK;
        pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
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
        pcb->snd_max = pcb->snd_nxt;
        pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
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

int tcp_poll_ready(tcp_pcb_t *pcb, int events)
{
    uint64_t flags;
    int rev = 0;

    if (pcb == NULL)
        return POLLERR;
    flags = spin_lock_irqsave(&g_tcp.lock);
    if (!pcb->used)
    {
        spin_unlock_irqrestore(&g_tcp.lock, flags);
        return POLLERR;
    }
    if (pcb->state == TCP_LISTEN && pcb->accept_count > 0)
    {
        if (events & POLLIN)
            rev |= POLLIN;
    }
    if (pcb->rx_count > 0 || pcb->peer_fin || pcb->err < 0)
    {
        if (events & POLLIN)
            rev |= POLLIN;
        if (pcb->peer_fin || pcb->err < 0)
            rev |= POLLHUP;
    }
    if (pcb->err < 0)
        rev |= POLLERR;
    if ((events & POLLOUT) && pcb->state == TCP_ESTABLISHED &&
        !pcb->fin_sent)
        rev |= POLLOUT;
    spin_unlock_irqrestore(&g_tcp.lock, flags);
    return rev;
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
            pcb->snd_max = pcb->snd_nxt;
            pcb->snd_wnd = window;
            pcb->state = TCP_ESTABLISHED;
            pcb->rto_deadline_us = 0;
            pcb->retries = 0;
            pcb->rcv_wnd = TCP_RX_BUF;
            tcp_cc_init_locked(pcb);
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
        pcb->snd_max = pcb->snd_nxt;
        pcb->snd_wnd = window;
        pcb->state = TCP_ESTABLISHED;
        pcb->rto_deadline_us = 0;
        pcb->retries = 0;
        tcp_cc_init_locked(pcb);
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
        uint64_t ack_now = monotonic_us();
        uint32_t old_wnd = pcb->snd_wnd;

        if (seq_gt(ack, pcb->snd_una) && !seq_gt(ack, pcb->snd_max))
        {
            uint32_t acked = ack - pcb->snd_una;

            /* RTT 采样：仅对未被重传过的报文段计时（RTO/快速重传时已清空计时）。 */
            if (pcb->rtt_seq != 0 && !seq_lt(ack, pcb->rtt_seq))
                tcp_rtt_sample_locked(pcb, ack_now);
            pcb->snd_una = ack;
            if (seq_lt(pcb->snd_nxt, pcb->snd_una))
                pcb->snd_nxt = pcb->snd_una;
            pcb->retries = 0;
            if (!seq_lt(pcb->snd_una, pcb->snd_max))
            {
                pcb->rto_deadline_us = 0;
            }
            else
            {
                pcb->rto_deadline_us = ack_now + tcp_rto_delay(pcb, 0);
            }
            tcp_cc_on_new_ack_locked(pcb, acked, ack_now);
        }
        else if (ack == pcb->snd_una && payload_len == 0 &&
                 !(flags & (TCP_SYN | TCP_FIN)) && window <= old_wnd &&
                 seq_lt(pcb->snd_una, pcb->snd_max))
        {
            /* 重复 ACK：推进拥塞控制，第 3 个重复 ACK 触发快速重传。
             * 对端乱序缓存会占用接收窗口导致通告窗口递减，因此窗口
             * 不变或变小时都视为重复 ACK，仅窗口扩大视为窗口更新。 */
            tcp_cc_on_dup_ack_locked(pcb, ack_now);
        }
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
                /* 新数据补齐了空洞后，把乱序缓存里已连续的数据交付。 */
                (void)tcp_ooo_drain_locked(pcb);
                ack_required = 1;
            }
            else if (dlen > 0 && seq_gt(data_seq, pcb->rcv_nxt))
            {
                uint32_t edge = pcb->rcv_nxt + (uint32_t)tcp_rx_window(pcb);

                /* 窗口内且不长于 MSS 的乱序段缓存，待空洞补齐后按序交付；
                 * 超窗/超长/缓存满则丢弃并回重复 ACK 触发对端重传。 */
                if (dlen <= TCP_MSS &&
                    !seq_gt(data_seq + (uint32_t)dlen, edge))
                    (void)tcp_ooo_insert_locked(pcb, data_seq, dptr, dlen);
                ack_required = 1;
            }
            else if (payload_len > 0)
            {
                /* 重叠重复数据或窗口外数据：ACK 当前 rcv_nxt。 */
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

        if ((pcb->state == TCP_ESTABLISHED || pcb->state == TCP_FIN_WAIT_1 ||
             pcb->state == TCP_FIN_WAIT_2) && !pcb->peer_fin)
        {
            if (fin_seq == pcb->rcv_nxt)
            {
                tcp_accept_peer_fin_locked(pcb);
            }
            else if (seq_gt(fin_seq, pcb->rcv_nxt) &&
                     seq_lt(fin_seq, pcb->rcv_nxt + TCP_RX_BUF))
            {
                /* FIN 先于前面丢失的数据到达：记录位置，等数据补齐再消费。 */
                pcb->peer_fin_seen = 1;
                pcb->peer_fin_seq = fin_seq;
            }
            ack_required = 1;
        }
        else
        {
            ack_required = 1;
        }
    }

    /* 乱序数据补齐后，检查此前挂起的 FIN 是否已就绪。 */
    if (tcp_try_pending_fin_locked(pcb))
        ack_required = 1;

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
                    pcb->rto_deadline_us = now + tcp_rto_delay(pcb, pcb->retries);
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
                pcb->rto_deadline_us = now + tcp_rto_delay(pcb, 0);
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
                    pcb->rto_deadline_us = now + tcp_rto_delay(pcb, pcb->retries);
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
        poll_notify();
        return;
    }
    kernel_memcpy(pcb->peer_mac, frame + 6, 6);
    pcb->peer_mac_valid = 1;
    tcp_process_segment_locked(pcb, dev, frame, src_ip_be, src_port, dst_port,
                               seq, ack, flags, window, payload, payload_len);
    spin_unlock_irqrestore(&g_tcp.lock, lock_flags);
    poll_notify();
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
