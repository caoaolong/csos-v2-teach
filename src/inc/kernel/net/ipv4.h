#ifndef CSOS_NET_IPV4_H
#define CSOS_NET_IPV4_H

#include <stdint.h>

#include <kernel/net/eth.h>
#include <kernel/net/netdev.h>
#include <kernel/net/netcfg.h>

#define IPV4_HDR_LEN 20u
#define IPV4_PROTO_ICMP 1u
#define IPV4_PROTO_TCP 6u
#define IPV4_PROTO_UDP 17u
#define NET_FRAME_MAX 2048u

typedef struct cs_ipv4 cs_ipv4_t;

/* IPv4 协议层单例。当前 IP ID 仍由各发送者维护，后续可收敛到本结构。 */
struct cs_ipv4
{
    int (*fill_frame)(cs_ipv4_t *self, uint8_t *f, uint32_t cap,
                      const uint8_t src_mac[6], const uint8_t dst_mac[6],
                      uint32_t src_ip, uint32_t dst_ip, uint16_t ip_id,
                      uint8_t proto, uint8_t ttl, uint16_t payload_len);
    void (*reply_inplace)(cs_ipv4_t *self, uint8_t *f, uint8_t ihl,
                          uint8_t ttl);
    void (*input)(cs_ipv4_t *self, netdev_t *dev, uint8_t *f, uint64_t n,
                  uint64_t rx_us);
};

void cs_ipv4_init(cs_ipv4_t *self);

/* ---- 字节序与校验和：无状态公共工具，不挂到协议对象上 ---- */

uint16_t net_rd16(const uint8_t *p);
uint32_t net_rd32(const uint8_t *p);
void net_wr16(uint8_t *p, uint16_t v);
void net_wr32(uint8_t *p, uint32_t v);
uint16_t net_checksum(const uint8_t *p, uint32_t len, uint16_t init);

/* 兼容入口：内部转发到 g_ipv4 方法。 */
int ipv4_fill_frame(uint8_t *f, uint32_t cap, const uint8_t src_mac[6],
                    const uint8_t dst_mac[6], uint32_t src_ip,
                    uint32_t dst_ip, uint16_t ip_id, uint8_t proto,
                    uint8_t ttl, uint16_t payload_len);

void ipv4_reply_inplace(uint8_t *f, uint8_t ihl, uint8_t ttl);

void ipv4_on_frame(netdev_t *dev, uint8_t *f, uint64_t n, uint64_t rx_us);

#endif
