#ifndef CSOS_NETCFG_H
#define CSOS_NETCFG_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 运行时网络配置。IP 一律为大端序，与 ping/ARP 接口一致。
 * dhcp=1 表示由内核 DHCP 客户端获取租约并覆写 ip/mask/gw/dns。 */
typedef struct csos_netcfg
{
    uint32_t ip;
    uint32_t mask;
    uint32_t gw;
    uint32_t dns1;
    uint32_t dns2;
    uint8_t dhcp;
    uint8_t _pad[3];
} csos_netcfg_t;

#ifdef __cplusplus
}
#endif

#endif
