#include <stdint.h>
#include <stddef.h>
#include <abi.h>
#include <kernel/net/dhcp.h>
#include <kernel/net/arp.h>
#include <kernel/net/ipv4.h>
#include <kernel/net/net_input.h>
#include <kernel/net/netcfg.h>
#include <kernel/net/netdev.h>
#include <kernel/net/udp.h>
#include <kernel/string.h>
#include <kernel/serial.h>
#include <kernel/spinlock.h>
#include <kernel/tsc.h>

#define DHCP_BOOTP_HDR_LEN 236u
#define DHCP_MIN_MSG_LEN 240u
#define DHCP_TX_MSG_LEN 300u
#define DHCP_MAGIC_COOKIE 0x63825363u

#define DHCP_OP_REQUEST 1u
#define DHCP_OP_REPLY 2u

#define DHCP_MSG_DISCOVER 1u
#define DHCP_MSG_OFFER 2u
#define DHCP_MSG_REQUEST 3u
#define DHCP_MSG_ACK 5u
#define DHCP_MSG_NAK 6u

#define DHCP_OPT_PAD 0u
#define DHCP_OPT_MASK 1u
#define DHCP_OPT_ROUTER 3u
#define DHCP_OPT_DNS 6u
#define DHCP_OPT_REQUESTED_IP 50u
#define DHCP_OPT_LEASE 51u
#define DHCP_OPT_MSGTYPE 53u
#define DHCP_OPT_SERVER_ID 54u
#define DHCP_OPT_PARAM_LIST 55u
#define DHCP_OPT_T1 58u
#define DHCP_OPT_T2 59u
#define DHCP_OPT_END 255u

#define DHCP_FLAG_BROADCAST 0x8000u

#define DHCP_DISCOVER_RETRY_US 1000000ull
#define DHCP_REQUEST_RETRY_US 1000000ull
#define DHCP_RENEW_RETRY_US 2000000ull
#define DHCP_REBIND_RETRY_US 1000000ull
#define DHCP_MAX_DISCOVER_RETRIES 4u
#define DHCP_MAX_REQUEST_RETRIES 4u
#define DHCP_ACQUIRE_TIMEOUT_US 5000000ull
#define DHCP_DEFAULT_LEASE_SEC 3600u

typedef enum dhcp_state
{
    DHCP_STATE_IDLE = 0,
    DHCP_STATE_SELECTING,
    DHCP_STATE_REQUESTING,
    DHCP_STATE_BOUND,
    DHCP_STATE_RENEWING,
    DHCP_STATE_REBINDING
} dhcp_state_t;

typedef struct dhcp_client
{
    spinlock_t lock;
    uint8_t state;
    uint8_t acquiring;
    uint8_t acquire_done;
    uint8_t pending_apply;
    uint8_t retries;
    uint8_t _pad;

    int acquire_result;
    uint16_t ip_id;
    uint16_t _pad2;
    uint32_t xid;
    uint32_t xid_seq;

    uint32_t offered_ip;
    uint32_t server_id;

    uint32_t lease_ip;
    uint32_t lease_mask;
    uint32_t lease_gw;
    uint32_t lease_dns1;
    uint32_t lease_dns2;
    uint32_t lease_server_id;
    uint32_t lease_sec;

    uint64_t deadline_us;
    uint64_t lease_t1_us;
    uint64_t lease_t2_us;
    uint64_t lease_expiry_us;

    uint8_t tx_frame[NET_FRAME_MAX];
} dhcp_client_t;

typedef struct dhcp_parsed
{
    uint8_t have_msg_type;
    uint8_t msg_type;
    uint8_t has_mask;
    uint8_t has_router;
    uint8_t has_lease;
    uint8_t has_server_id;
    uint8_t has_t1;
    uint8_t has_t2;
    uint8_t dns_count;
    uint32_t mask;
    uint32_t router;
    uint32_t dns[2];
    uint32_t requested_ip;
    uint32_t lease_sec;
    uint32_t server_id;
    uint32_t t1_sec;
    uint32_t t2_sec;
} dhcp_parsed_t;

static dhcp_client_t g_dhcp = {
    .lock = SPINLOCK_INIT,
    .state = DHCP_STATE_IDLE,
};

static netdev_t *dhcp_default_dev(void)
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

static uint16_t dhcp_pseudo_sum(uint32_t src_ip_be, uint32_t dst_ip_be,
                                uint16_t udp_len)
{
    uint8_t pseudo[12];

    net_wr32(pseudo + 0, src_ip_be);
    net_wr32(pseudo + 4, dst_ip_be);
    pseudo[8] = 0;
    pseudo[9] = UDP_IP_PROTO;
    net_wr16(pseudo + 10, udp_len);
    return (uint16_t)(~net_checksum(pseudo, sizeof(pseudo), 0));
}

static int dhcp_mask_ok(uint32_t m)
{
    uint32_t inv;

    if (m == 0)
        return 0;
    inv = ~m;
    return (inv & (inv + 1u)) == 0;
}

static uint32_t dhcp_classful_mask(uint32_t ip_be)
{
    uint32_t first = (ip_be >> 24) & 0xFFu;

    if (first == 0 || first >= 240u)
        return 0;
    if (first < 128u)
        return 0xFF000000u;
    if (first < 192u)
        return 0xFFFF0000u;
    return 0xFFFFFF00u;
}

static int dhcp_ipv4_unicast_ok(uint32_t ip_be)
{
    uint32_t first = (ip_be >> 24) & 0xFFu;

    if (ip_be == 0 || ip_be == 0xFFFFFFFFu)
        return 0;
    if (first == 0 || first == 127u || first >= 224u)
        return 0;
    return 1;
}

static int dhcp_parse_options(const uint8_t *p, uint32_t len,
                              dhcp_parsed_t *out)
{
    uint32_t i = DHCP_BOOTP_HDR_LEN + 4u;

    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    while (i < len)
    {
        uint8_t code = p[i++];
        uint8_t olen;
        uint32_t j;

        if (code == DHCP_OPT_PAD)
            continue;
        if (code == DHCP_OPT_END)
            break;
        if (i >= len)
            return -1;
        olen = p[i++];
        if ((uint32_t)olen > len - i)
            return -1;

        switch (code)
        {
        case DHCP_OPT_MSGTYPE:
            if (olen == 1)
            {
                out->msg_type = p[i];
                out->have_msg_type = 1;
            }
            break;
        case DHCP_OPT_MASK:
            if (olen == 4)
            {
                out->mask = net_rd32(p + i);
                out->has_mask = 1;
            }
            break;
        case DHCP_OPT_ROUTER:
            if (olen >= 4)
            {
                out->router = net_rd32(p + i);
                out->has_router = 1;
            }
            break;
        case DHCP_OPT_DNS:
            for (j = 0; j + 4u <= (uint32_t)olen && out->dns_count < 2;
                 j += 4u)
            {
                out->dns[out->dns_count++] = net_rd32(p + i + j);
            }
            break;
        case DHCP_OPT_REQUESTED_IP:
            if (olen == 4)
                out->requested_ip = net_rd32(p + i);
            break;
        case DHCP_OPT_LEASE:
            if (olen == 4)
            {
                out->lease_sec = net_rd32(p + i);
                out->has_lease = 1;
            }
            break;
        case DHCP_OPT_SERVER_ID:
            if (olen == 4)
            {
                out->server_id = net_rd32(p + i);
                out->has_server_id = 1;
            }
            break;
        case DHCP_OPT_T1:
            if (olen == 4)
            {
                out->t1_sec = net_rd32(p + i);
                out->has_t1 = 1;
            }
            break;
        case DHCP_OPT_T2:
            if (olen == 4)
            {
                out->t2_sec = net_rd32(p + i);
                out->has_t2 = 1;
            }
            break;
        default:
            break;
        }
        i += olen;
    }
    return 0;
}

static void dhcp_build_payload(uint8_t *msg, uint32_t xid,
                               const uint8_t mac[6], uint8_t msg_type,
                               uint16_t flags, uint32_t ciaddr,
                               uint32_t requested_ip, uint32_t server_id,
                               int select_request)
{
    uint32_t o = DHCP_BOOTP_HDR_LEN + 4u;

    kernel_memset(msg, 0, DHCP_TX_MSG_LEN);
    msg[0] = DHCP_OP_REQUEST;
    msg[1] = 1; /* Ethernet */
    msg[2] = 6; /* MAC 长度 */
    msg[3] = 0;
    net_wr32(msg + 4, xid);
    net_wr16(msg + 8, 0); /* secs */
    net_wr16(msg + 10, flags);
    net_wr32(msg + 12, ciaddr);
    net_wr32(msg + 16, 0);
    net_wr32(msg + 20, 0);
    net_wr32(msg + 24, 0);
    kernel_memcpy(msg + 28, mac, 6);
    net_wr32(msg + DHCP_BOOTP_HDR_LEN, DHCP_MAGIC_COOKIE);

    msg[o++] = DHCP_OPT_MSGTYPE;
    msg[o++] = 1;
    msg[o++] = msg_type;

    msg[o++] = DHCP_OPT_PARAM_LIST;
    msg[o++] = 6;
    msg[o++] = DHCP_OPT_MASK;
    msg[o++] = DHCP_OPT_ROUTER;
    msg[o++] = DHCP_OPT_DNS;
    msg[o++] = DHCP_OPT_LEASE;
    msg[o++] = DHCP_OPT_T1;
    msg[o++] = DHCP_OPT_T2;

    if (select_request)
    {
        msg[o++] = DHCP_OPT_REQUESTED_IP;
        msg[o++] = 4;
        net_wr32(msg + o, requested_ip);
        o += 4;

        if (server_id != 0)
        {
            msg[o++] = DHCP_OPT_SERVER_ID;
            msg[o++] = 4;
            net_wr32(msg + o, server_id);
            o += 4;
        }
    }

    msg[o++] = DHCP_OPT_END;
}

static int dhcp_send_locked(dhcp_client_t *c, netdev_t *dev,
                            uint8_t msg_type, uint32_t ciaddr,
                            uint32_t requested_ip, uint32_t server_id,
                            int use_broadcast, int select_request)
{
    uint8_t *frame = c->tx_frame;
    uint8_t dst_mac[6];
    uint32_t dst_ip = 0xFFFFFFFFu;
    uint16_t flags = 0;
    uint16_t udp_len = (uint16_t)(UDP_HDR_LEN + DHCP_TX_MSG_LEN);
    uint16_t sum;
    uint8_t *udp_hdr;
    int frame_len;
    uint32_t i;

    for (i = 0; i < 6; i++)
        dst_mac[i] = 0xFFu;

    if (ciaddr == 0)
        flags |= DHCP_FLAG_BROADCAST;

    if (!use_broadcast && server_id != 0)
    {
        uint8_t mac[6];

        if (arp_lookup(server_id, mac) == 0)
        {
            kernel_memcpy(dst_mac, mac, 6);
            dst_ip = server_id;
        }
    }

    udp_hdr = frame + ETH_HDR_LEN + IPV4_HDR_LEN;
    dhcp_build_payload(udp_hdr + UDP_HDR_LEN, c->xid, dev->mac, msg_type,
                       flags, ciaddr, requested_ip, server_id,
                       select_request);

    net_wr16(udp_hdr + 0, DHCP_CLIENT_PORT);
    net_wr16(udp_hdr + 2, DHCP_SERVER_PORT);
    net_wr16(udp_hdr + 4, udp_len);
    net_wr16(udp_hdr + 6, 0);

    sum = net_checksum(udp_hdr, udp_len,
                       dhcp_pseudo_sum(ciaddr, dst_ip, udp_len));
    if (sum == 0)
        sum = 0xFFFFu;
    net_wr16(udp_hdr + 6, sum);

    frame_len = ipv4_fill_frame(frame, NET_FRAME_MAX, dev->mac, dst_mac,
                                ciaddr, dst_ip, c->ip_id++, IPV4_PROTO_UDP,
                                NETCFG_IP_TTL, udp_len);
    if (frame_len < 0)
        return -1;
    if (net_send_frame(dev, frame, (uint64_t)frame_len) < 0)
        return -1;
    return 0;
}

static void dhcp_new_xid_locked(dhcp_client_t *c)
{
    uint32_t x;

    c->xid_seq += 0x9E3779B9u;
    x = (uint32_t)monotonic_us() ^ c->xid_seq ^ (c->xid << 13);
    if (x == 0)
        x = 0x43530001u;
    c->xid = x;
}

static void dhcp_begin_select_locked(dhcp_client_t *c, int acquiring)
{
    c->state = DHCP_STATE_SELECTING;
    c->acquiring = acquiring ? 1 : 0;
    c->offered_ip = 0;
    c->server_id = 0;
    c->retries = 0;
    c->deadline_us = 0;
    c->pending_apply = 0;
    dhcp_new_xid_locked(c);
}

static void dhcp_log_lease(uint32_t ip, uint32_t mask, uint32_t gw,
                           uint32_t dns1, uint32_t dns2, uint32_t lease)
{
    log_success("DHCP",
                "bound ip=%u.%u.%u.%u mask=%u.%u.%u.%u gw=%u.%u.%u.%u "
                "dns=%u.%u.%u.%u,%u.%u.%u.%u lease=%u s\n",
                (unsigned)((ip >> 24) & 0xFFu),
                (unsigned)((ip >> 16) & 0xFFu),
                (unsigned)((ip >> 8) & 0xFFu), (unsigned)(ip & 0xFFu),
                (unsigned)((mask >> 24) & 0xFFu),
                (unsigned)((mask >> 16) & 0xFFu),
                (unsigned)((mask >> 8) & 0xFFu), (unsigned)(mask & 0xFFu),
                (unsigned)((gw >> 24) & 0xFFu),
                (unsigned)((gw >> 16) & 0xFFu),
                (unsigned)((gw >> 8) & 0xFFu), (unsigned)(gw & 0xFFu),
                (unsigned)((dns1 >> 24) & 0xFFu),
                (unsigned)((dns1 >> 16) & 0xFFu),
                (unsigned)((dns1 >> 8) & 0xFFu), (unsigned)(dns1 & 0xFFu),
                (unsigned)((dns2 >> 24) & 0xFFu),
                (unsigned)((dns2 >> 16) & 0xFFu),
                (unsigned)((dns2 >> 8) & 0xFFu), (unsigned)(dns2 & 0xFFu),
                (unsigned)lease);
}

static void dhcp_apply_lease_locked(dhcp_client_t *c)
{
    csos_netcfg_t cfg;

    netcfg_get(&cfg);
    cfg.ip = c->lease_ip;
    cfg.mask = c->lease_mask;
    cfg.gw = c->lease_gw;
    cfg.dns1 = c->lease_dns1;
    cfg.dns2 = c->lease_dns2;
    cfg.dhcp = 1;
    cfg._pad[0] = 0;
    cfg._pad[1] = 0;
    cfg._pad[2] = 0;

    if (netcfg_apply(&cfg) != 0)
    {
        log_failure("DHCP", "lease rejected by netcfg\n");
        if (c->acquiring)
        {
            c->acquiring = 0;
            c->acquire_result = -EINVAL;
            c->acquire_done = 1;
        }
        c->state = DHCP_STATE_IDLE;
        return;
    }

    dhcp_log_lease(c->lease_ip, c->lease_mask, c->lease_gw, c->lease_dns1,
                   c->lease_dns2, c->lease_sec);
    if (c->acquiring)
    {
        c->acquiring = 0;
        c->acquire_result = 0;
        c->acquire_done = 1;
    }
}

void dhcp_init(void)
{
    kernel_memset(&g_dhcp, 0, (uint32_t)sizeof(g_dhcp));
    spin_lock_init(&g_dhcp.lock);
    g_dhcp.state = DHCP_STATE_IDLE;
}

int dhcp_acquire(void)
{
    netdev_t *dev = dhcp_default_dev();
    uint64_t flags;
    uint64_t start;
    int rc;

    if (dev == NULL)
    {
        log_failure("DHCP", "no network device\n");
        return -ENODEV;
    }

    flags = spin_lock_irqsave(&g_dhcp.lock);
    if (g_dhcp.acquiring)
    {
        spin_unlock_irqrestore(&g_dhcp.lock, flags);
        return -EBUSY;
    }
    g_dhcp.acquire_done = 0;
    g_dhcp.acquire_result = 0;
    dhcp_begin_select_locked(&g_dhcp, 1);
    spin_unlock_irqrestore(&g_dhcp.lock, flags);

    start = monotonic_us();
    for (;;)
    {
        net_input_tick(dev);

        flags = spin_lock_irqsave(&g_dhcp.lock);
        if (g_dhcp.acquire_done)
        {
            rc = g_dhcp.acquire_result;
            g_dhcp.acquire_done = 0;
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return rc;
        }
        if (monotonic_us() - start >= DHCP_ACQUIRE_TIMEOUT_US)
        {
            g_dhcp.state = DHCP_STATE_IDLE;
            g_dhcp.acquiring = 0;
            g_dhcp.retries = 0;
            g_dhcp.deadline_us = 0;
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            log_failure("DHCP", "acquire timeout\n");
            return -ETIMEDOUT;
        }
        spin_unlock_irqrestore(&g_dhcp.lock, flags);
        __asm__ volatile("pause");
    }
}

void dhcp_stop(void)
{
    uint64_t flags = spin_lock_irqsave(&g_dhcp.lock);

    g_dhcp.state = DHCP_STATE_IDLE;
    g_dhcp.acquiring = 0;
    g_dhcp.acquire_done = 0;
    g_dhcp.pending_apply = 0;
    g_dhcp.retries = 0;
    g_dhcp.deadline_us = 0;
    spin_unlock_irqrestore(&g_dhcp.lock, flags);
}

int dhcp_accept_ipv4_dst(uint32_t dst_ip_be)
{
    uint64_t flags;
    int ok = 0;

    flags = spin_lock_irqsave(&g_dhcp.lock);
    if (g_dhcp.state == DHCP_STATE_SELECTING)
    {
        /* 发现阶段服务器可能单播应答到尚未配置的 yiaddr。 */
        ok = 1;
    }
    else if (g_dhcp.state == DHCP_STATE_REQUESTING ||
             g_dhcp.state == DHCP_STATE_RENEWING ||
             g_dhcp.state == DHCP_STATE_REBINDING)
    {
        if (dst_ip_be == 0xFFFFFFFFu || dst_ip_be == 0 ||
            dst_ip_be == g_dhcp.offered_ip || dst_ip_be == g_dhcp.lease_ip)
            ok = 1;
    }
    spin_unlock_irqrestore(&g_dhcp.lock, flags);
    return ok;
}

void dhcp_on_udp(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                 uint16_t src_port, uint16_t dst_port,
                 const uint8_t *payload, uint16_t payload_len)
{
    dhcp_parsed_t p;
    uint32_t xid;
    uint32_t yiaddr;
    uint64_t flags;
    uint8_t msg_type;
    uint8_t chaddr[6];
    uint8_t state;

    (void)frame;
    (void)dst_port;

    if (dev == NULL || payload == NULL)
        return;
    if (src_port != DHCP_SERVER_PORT)
        return;
    if (payload_len < DHCP_MIN_MSG_LEN)
        return;
    if (payload[0] != DHCP_OP_REPLY || payload[1] != 1 || payload[2] != 6)
        return;
    kernel_memcpy(chaddr, payload + 28, 6);
    if (kernel_memcmp(chaddr, dev->mac, 6) != 0)
        return;
    if (net_rd32(payload + DHCP_BOOTP_HDR_LEN) != DHCP_MAGIC_COOKIE)
        return;
    if (dhcp_parse_options(payload, payload_len, &p) != 0)
        return;
    if (!p.have_msg_type)
        return;

    xid = net_rd32(payload + 4);
    yiaddr = net_rd32(payload + 16);
    msg_type = p.msg_type;

    flags = spin_lock_irqsave(&g_dhcp.lock);
    state = g_dhcp.state;
    if (state == DHCP_STATE_IDLE || xid != g_dhcp.xid)
    {
        spin_unlock_irqrestore(&g_dhcp.lock, flags);
        return;
    }

    if (msg_type == DHCP_MSG_OFFER)
    {
        if (state != DHCP_STATE_SELECTING)
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }
        if (!dhcp_ipv4_unicast_ok(yiaddr))
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }
        g_dhcp.offered_ip = yiaddr;
        g_dhcp.server_id = p.has_server_id ? p.server_id : src_ip_be;
        if (g_dhcp.server_id == 0)
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }
        g_dhcp.state = DHCP_STATE_REQUESTING;
        g_dhcp.retries = 0;
        g_dhcp.deadline_us = 0;
        log_success("DHCP", "offer ip=%u.%u.%u.%u server=%u.%u.%u.%u\n",
                    (unsigned)((yiaddr >> 24) & 0xFFu),
                    (unsigned)((yiaddr >> 16) & 0xFFu),
                    (unsigned)((yiaddr >> 8) & 0xFFu),
                    (unsigned)(yiaddr & 0xFFu),
                    (unsigned)((g_dhcp.server_id >> 24) & 0xFFu),
                    (unsigned)((g_dhcp.server_id >> 16) & 0xFFu),
                    (unsigned)((g_dhcp.server_id >> 8) & 0xFFu),
                    (unsigned)(g_dhcp.server_id & 0xFFu));
    }
    else if (msg_type == DHCP_MSG_ACK)
    {
        uint32_t ip;
        uint32_t mask;
        uint32_t gw;
        uint32_t dns1;
        uint32_t dns2;
        uint32_t server_id;
        uint32_t lease;
        uint32_t t1;
        uint32_t t2;
        uint64_t now;
        uint64_t lease_us;

        if (state != DHCP_STATE_REQUESTING &&
            state != DHCP_STATE_RENEWING && state != DHCP_STATE_REBINDING)
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }
        ip = yiaddr;
        if (ip == 0 && (state == DHCP_STATE_RENEWING ||
                        state == DHCP_STATE_REBINDING))
            ip = g_dhcp.lease_ip != 0 ? g_dhcp.lease_ip : netcfg_our_ip();
        if (!dhcp_ipv4_unicast_ok(ip))
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }

        mask = p.has_mask ? p.mask : dhcp_classful_mask(ip);
        if (!dhcp_mask_ok(mask))
            mask = dhcp_classful_mask(ip);
        if (!dhcp_mask_ok(mask))
            mask = 0xFFFFFF00u;

        gw = 0;
        if (p.has_router)
        {
            gw = p.router;
            if (gw == 0 || gw == 0xFFFFFFFFu || gw == ip ||
                (gw & mask) != (ip & mask))
                gw = 0;
        }

        dns1 = p.dns_count > 0 ? p.dns[0] : 0;
        dns2 = p.dns_count > 1 ? p.dns[1] : 0;
        if (dns1 == 0xFFFFFFFFu)
            dns1 = 0;
        if (dns2 == 0xFFFFFFFFu)
            dns2 = 0;

        lease = p.has_lease ? p.lease_sec : DHCP_DEFAULT_LEASE_SEC;
        if (lease == 0)
            lease = DHCP_DEFAULT_LEASE_SEC;
        lease_us = (uint64_t)lease * 1000000ull;
        t1 = lease / 2u;
        if (p.has_t1 && p.t1_sec > 0 && p.t1_sec < lease)
            t1 = p.t1_sec;
        t2 = (uint32_t)(((uint64_t)lease * 7ull) / 8ull);
        if (p.has_t2 && p.t2_sec > t1 && p.t2_sec < lease)
            t2 = p.t2_sec;
        if (t1 == 0)
            t1 = 1;
        if (t2 <= t1)
            t2 = t1;
        if (t2 > lease)
            t2 = lease;
        if (t1 > lease)
            t1 = lease;

        server_id = p.has_server_id ? p.server_id : g_dhcp.server_id;
        if (server_id == 0)
            server_id = src_ip_be;

        now = monotonic_us();
        g_dhcp.lease_ip = ip;
        g_dhcp.lease_mask = mask;
        g_dhcp.lease_gw = gw;
        g_dhcp.lease_dns1 = dns1;
        g_dhcp.lease_dns2 = dns2;
        g_dhcp.lease_server_id = server_id;
        g_dhcp.lease_sec = lease;
        g_dhcp.lease_t1_us = now + (uint64_t)t1 * 1000000ull;
        g_dhcp.lease_t2_us = now + (uint64_t)t2 * 1000000ull;
        g_dhcp.lease_expiry_us = now + lease_us;
        g_dhcp.state = DHCP_STATE_BOUND;
        g_dhcp.retries = 0;
        g_dhcp.deadline_us = 0;
        g_dhcp.pending_apply = 1;
    }
    else if (msg_type == DHCP_MSG_NAK)
    {
        if (state != DHCP_STATE_REQUESTING &&
            state != DHCP_STATE_RENEWING && state != DHCP_STATE_REBINDING)
        {
            spin_unlock_irqrestore(&g_dhcp.lock, flags);
            return;
        }
        log_failure("DHCP", "nak, restart discover\n");
        dhcp_begin_select_locked(&g_dhcp, g_dhcp.acquiring);
    }

    spin_unlock_irqrestore(&g_dhcp.lock, flags);
}

void dhcp_tick(void)
{
    dhcp_client_t *c = &g_dhcp;
    netdev_t *dev = dhcp_default_dev();
    uint64_t flags;
    uint64_t now;

    if (dev == NULL)
        return;

    now = monotonic_us();
    flags = spin_lock_irqsave(&c->lock);

    if (c->pending_apply)
    {
        c->pending_apply = 0;
        dhcp_apply_lease_locked(c);
    }

    if (c->state == DHCP_STATE_BOUND)
    {
        if (c->lease_expiry_us != 0 && now >= c->lease_expiry_us)
        {
            log_failure("DHCP", "lease expired, rediscover\n");
            dhcp_begin_select_locked(c, c->acquiring);
        }
        else if (c->lease_t1_us != 0 && now >= c->lease_t1_us)
        {
            c->state = DHCP_STATE_RENEWING;
            c->retries = 0;
            c->deadline_us = 0;
            dhcp_new_xid_locked(c);
        }
    }

    if (c->state == DHCP_STATE_RENEWING)
    {
        if (c->lease_expiry_us != 0 && now >= c->lease_expiry_us)
        {
            log_failure("DHCP", "lease expired in renew, rediscover\n");
            dhcp_begin_select_locked(c, c->acquiring);
        }
        else if (c->lease_t2_us != 0 && now >= c->lease_t2_us)
        {
            c->state = DHCP_STATE_REBINDING;
            c->retries = 0;
            c->deadline_us = 0;
        }
    }

    if (c->state == DHCP_STATE_SELECTING)
    {
        if (c->deadline_us == 0 || now >= c->deadline_us)
        {
            if (c->retries >= DHCP_MAX_DISCOVER_RETRIES)
            {
                if (c->acquiring)
                {
                    c->acquiring = 0;
                    c->acquire_result = -ETIMEDOUT;
                    c->acquire_done = 1;
                }
                else
                {
                    log_failure("DHCP", "discover retries exhausted\n");
                }
                c->state = DHCP_STATE_IDLE;
            }
            else
            {
                if (c->retries == 0)
                    log_success("DHCP", "discover xid=0x%x\n",
                                (unsigned)c->xid);
                (void)dhcp_send_locked(c, dev, DHCP_MSG_DISCOVER, 0, 0, 0,
                                       1, 0);
                c->retries++;
                c->deadline_us = now + DHCP_DISCOVER_RETRY_US;
            }
        }
    }
    else if (c->state == DHCP_STATE_REQUESTING)
    {
        if (c->deadline_us == 0 || now >= c->deadline_us)
        {
            if (c->retries >= DHCP_MAX_REQUEST_RETRIES)
            {
                log_failure("DHCP", "request retries exhausted\n");
                dhcp_begin_select_locked(c, c->acquiring);
            }
            else
            {
                if (c->retries == 0)
                    log_success("DHCP", "request ip=%u.%u.%u.%u\n",
                                (unsigned)((c->offered_ip >> 24) & 0xFFu),
                                (unsigned)((c->offered_ip >> 16) & 0xFFu),
                                (unsigned)((c->offered_ip >> 8) & 0xFFu),
                                (unsigned)(c->offered_ip & 0xFFu));
                (void)dhcp_send_locked(c, dev, DHCP_MSG_REQUEST, 0,
                                       c->offered_ip, c->server_id, 1, 1);
                c->retries++;
                c->deadline_us = now + DHCP_REQUEST_RETRY_US;
            }
        }
    }
    else if (c->state == DHCP_STATE_RENEWING)
    {
        if (c->deadline_us == 0 || now >= c->deadline_us)
        {
            (void)dhcp_send_locked(c, dev, DHCP_MSG_REQUEST, c->lease_ip, 0,
                                   c->lease_server_id, 0, 0);
            c->retries++;
            c->deadline_us = now + DHCP_RENEW_RETRY_US;
        }
    }
    else if (c->state == DHCP_STATE_REBINDING)
    {
        if (c->deadline_us == 0 || now >= c->deadline_us)
        {
            (void)dhcp_send_locked(c, dev, DHCP_MSG_REQUEST, c->lease_ip, 0,
                                   0, 1, 0);
            c->retries++;
            c->deadline_us = now + DHCP_REBIND_RETRY_US;
        }
    }

    spin_unlock_irqrestore(&c->lock, flags);
}

void dhcp_get_info(csos_dhcp_info_t *out)
{
    uint64_t flags;
    uint64_t now;

    if (out == NULL)
        return;
    kernel_memset(out, 0, (uint32_t)sizeof(*out));
    flags = spin_lock_irqsave(&g_dhcp.lock);
    out->state = g_dhcp.state;
    if ((g_dhcp.state == DHCP_STATE_BOUND ||
         g_dhcp.state == DHCP_STATE_RENEWING ||
         g_dhcp.state == DHCP_STATE_REBINDING) &&
        g_dhcp.lease_ip != 0)
    {
        out->has_lease = 1;
        out->ip = g_dhcp.lease_ip;
        out->mask = g_dhcp.lease_mask;
        out->gw = g_dhcp.lease_gw;
        out->dns1 = g_dhcp.lease_dns1;
        out->dns2 = g_dhcp.lease_dns2;
        out->server_id = g_dhcp.lease_server_id;
        out->lease_sec = g_dhcp.lease_sec;
        now = monotonic_us();
        if (g_dhcp.lease_expiry_us > now)
        {
            uint64_t rem = (g_dhcp.lease_expiry_us - now) / 1000000ull;

            if (rem > 0xFFFFFFFFull)
                rem = 0xFFFFFFFFull;
            out->remaining_sec = (uint32_t)rem;
        }
    }
    spin_unlock_irqrestore(&g_dhcp.lock, flags);
}
