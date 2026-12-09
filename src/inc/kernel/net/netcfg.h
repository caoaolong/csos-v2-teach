#ifndef CSOS_NET_NETCFG_H
#define CSOS_NET_NETCFG_H

#include <stdint.h>

#define NETCFG_OUR_IP ((uint32_t)0xC0A84602u)  /* 192.168.70.2，大端序 */
#define NETCFG_PEER_IP ((uint32_t)0xC0A84601u) /* 192.168.70.1，TAP 宿主侧 */
#define NETCFG_IP_TTL 64u

#endif
