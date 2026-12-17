#ifndef CSOS_NET_DHCP_H
#define CSOS_NET_DHCP_H

#include <stdint.h>

#include <kernel/net/netdev.h>
#include <netinfo.h>

#define DHCP_CLIENT_PORT 68u
#define DHCP_SERVER_PORT 67u

/* 初始化 DHCP 客户端状态；由网络协议栈初始化流程调用。 */
void dhcp_init(void);

/* 同步执行一次 DORA（发现/提供/请求/确认），成功后更新运行时 netcfg。
 * 成功返回 0，失败返回负 errno。会在等待租约期间轮询收包。 */
int dhcp_acquire(void);

/* 停止租约续期与重试（切换到静态配置时调用）。 */
void dhcp_stop(void);

/* 由 net_input_tick() 在每个收包周期调用，驱动重传和续租定时器。 */
void dhcp_tick(void);

/* IPv4 层判断是否应放行该目的地址（发现/请求阶段的广播或单播应答）。 */
int dhcp_accept_ipv4_dst(uint32_t dst_ip_be);

/* UDP 层把发往客户端端口 68 的报文交给 DHCP 客户端。 */
void dhcp_on_udp(netdev_t *dev, const uint8_t *frame, uint32_t src_ip_be,
                 uint16_t src_port, uint16_t dst_port,
                 const uint8_t *payload, uint16_t payload_len);

/* 取 DHCP 租约/状态快照，供只读信息接口使用。 */
void dhcp_get_info(csos_dhcp_info_t *out);

#endif
