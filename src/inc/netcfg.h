#ifndef CSOS_NETCFG_H
#define CSOS_NETCFG_H

#include <stdint.h>

/* 运行时网络配置。IP 一律为大端序，与 ping/ARP 接口一致。
 * dhcp=1 表示希望使用 DHCP；客户端尚未实现时内核仍按静态字段工作。 */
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

#endif
