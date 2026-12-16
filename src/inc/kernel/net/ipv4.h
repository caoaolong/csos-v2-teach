#ifndef CSOS_NET_IPV4_H
#define CSOS_NET_IPV4_H

#include <stdint.h>

#include <kernel/net/netdev.h>
#include <kernel/net/netcfg.h>

#define ETH_HDR_LEN 14u
#define ETH_MIN_FRAME_LEN 60u
#define ETH_TYPE_IPV4 0x0800u
#define ETH_TYPE_ARP 0x0806u
#define IPV4_HDR_LEN 20u
#define IPV4_PROTO_ICMP 1u
#define IPV4_PROTO_UDP 17u
#define NET_FRAME_MAX 2048u

/* ---- 字节序与校验和 ---- */

uint16_t net_rd16(const uint8_t *p);
uint32_t net_rd32(const uint8_t *p);
void net_wr16(uint8_t *p, uint16_t v);
void net_wr32(uint8_t *p, uint32_t v);
uint16_t net_checksum(const uint8_t *p, uint32_t len, uint16_t init);

/* payload 由调用方先写到 f + ETH_HDR_LEN + IPV4_HDR_LEN；返回帧长，失败 -1 */
int ipv4_fill_frame(uint8_t *f, uint32_t cap, const uint8_t src_mac[6],
                    const uint8_t dst_mac[6], uint32_t src_ip, uint32_t dst_ip,
                    uint16_t ip_id, uint8_t proto, uint8_t ttl,
                    uint16_t payload_len);

void ipv4_reply_inplace(uint8_t *f, uint8_t ihl, uint8_t ttl);

void ipv4_on_frame(netdev_t *dev, uint8_t *f, uint64_t n, uint64_t rx_us);

#endif
