#ifndef CSOS_NET_ICMP_H
#define CSOS_NET_ICMP_H

#include <stdint.h>

#include <icmp.h>
#include <kernel/net/netdev.h>

#define ICMP_ECHO_REPLY 0u
#define ICMP_ECHO_REQUEST 8u
#define ICMP_ECHO_HDR_LEN 8u
#define ICMP_ECHO_PAYLOAD_LEN 56u
#define ICMP_ECHO_ID 0x4353u /* "CS" */

void icmp_init(void);

void icmp_on_frame(netdev_t *dev, uint8_t *f, uint32_t src_ip,
                   uint16_t icmp_off, uint16_t icmp_len,
                   uint8_t ttl, uint16_t total_len, uint64_t rx_us);

int icmp_ping(netdev_t *dev, uint32_t dst_ip, uint32_t timeout_ms,
              csos_pingres_t *out);

#endif
