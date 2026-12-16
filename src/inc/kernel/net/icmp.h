#ifndef CSOS_NET_ICMP_H
#define CSOS_NET_ICMP_H

#include <stdint.h>

#include <icmp.h>
#include <kernel/net/netdev.h>
#include <kernel/spinlock.h>

#define ICMP_ECHO_REPLY 0u
#define ICMP_ECHO_REQUEST 8u
#define ICMP_ECHO_HDR_LEN 8u
#define ICMP_ECHO_PAYLOAD_LEN 56u
#define ICMP_ECHO_ID 0x4353u /* "CS" */

typedef struct cs_icmp_ping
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
} cs_icmp_ping_t;

typedef struct cs_icmp cs_icmp_t;

/* ICMP 单例：echo reply 无连接状态，主动 ping 只允许一个在途事务。 */
struct cs_icmp
{
    cs_icmp_ping_t slot;
    spinlock_t lock;
    uint16_t ping_seq;
    uint16_t ip_id;

    void (*init)(cs_icmp_t *self);
    void (*input)(cs_icmp_t *self, netdev_t *dev, uint8_t *frame,
                  uint32_t src_ip, uint16_t icmp_offset, uint16_t icmp_len,
                  uint8_t ttl, uint16_t total_len, uint64_t rx_us);
    int (*ping)(cs_icmp_t *self, netdev_t *dev, uint32_t dst_ip,
                uint32_t timeout_ms, csos_pingres_t *out);
};

void cs_icmp_init(cs_icmp_t *self);

/* 兼容入口。 */
void icmp_init(void);

void icmp_on_frame(netdev_t *dev, uint8_t *f, uint32_t src_ip,
                   uint16_t icmp_off, uint16_t icmp_len,
                   uint8_t ttl, uint16_t total_len, uint64_t rx_us);

int icmp_ping(netdev_t *dev, uint32_t dst_ip, uint32_t timeout_ms,
              csos_pingres_t *out);

#endif
