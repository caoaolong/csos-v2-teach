#ifndef CSOS_NETINFO_H
#define CSOS_NETINFO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define CSOS_NETDEV_NAME_MAX 16
#define CSOS_NETDEV_MAX 4
#define CSOS_NETSTAT_MAX 32

#define CSOS_NETDEV_UNINIT 0u
#define CSOS_NETDEV_READY 1u
#define CSOS_NETDEV_UP 2u

#define CSOS_DHCP_IDLE 0u
#define CSOS_DHCP_SELECTING 1u
#define CSOS_DHCP_REQUESTING 2u
#define CSOS_DHCP_BOUND 3u
#define CSOS_DHCP_RENEWING 4u
#define CSOS_DHCP_REBINDING 5u

typedef struct csos_netdev_info
{
    char name[CSOS_NETDEV_NAME_MAX];
    uint8_t mac[6];
    uint8_t state;
    uint8_t _pad[1];
    uint64_t tx_packets;
    uint64_t rx_packets;
    uint64_t tx_dropped;
    uint64_t rx_dropped;
} csos_netdev_info_t;

typedef struct csos_dhcp_info
{
    uint8_t state;
    uint8_t has_lease;
    uint8_t _pad[2];
    uint32_t ip;
    uint32_t mask;
    uint32_t gw;
    uint32_t dns1;
    uint32_t dns2;
    uint32_t server_id;
    uint32_t lease_sec;
    uint32_t remaining_sec;
} csos_dhcp_info_t;

/* 单个 TCP/UDP 控制块快照；state 对 TCP 是 tcp_state_t，对 UDP 是 connected。 */
typedef struct csos_netstat_entry
{
    uint32_t local_ip;
    uint32_t remote_ip;
    uint16_t local_port;
    uint16_t remote_port;
    uint8_t state;
    uint8_t _pad[1];
    uint16_t rx_pending;
} csos_netstat_entry_t;

#ifdef __cplusplus
}
#endif

#endif
