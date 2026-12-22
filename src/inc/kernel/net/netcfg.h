#ifndef CSOS_NET_NETCFG_H
#define CSOS_NET_NETCFG_H

#include <stdint.h>
#include <netcfg.h>

/* 无 /etc/network.conf 或配置非法时的回退值：DHCP 自动获取，静态地址为 192.168.70.2/24，网关 .1 */
#define NETCFG_DEFAULT_IP ((uint32_t)0xC0A84602u)
#define NETCFG_DEFAULT_MASK ((uint32_t)0xFFFFFF00u)
#define NETCFG_DEFAULT_GW ((uint32_t)0xC0A84601u)
#define NETCFG_IP_TTL 64u

/* 启动时读取 /etc/network.conf；失败则保留默认值。须在 init_mounts() 之后调用。 */
void netcfg_init(void);

/* 取当前配置快照。 */
void netcfg_get(csos_netcfg_t *out);

/* 校验并原子替换运行时配置；成功 0，非法返回 -EINVAL。 */
int netcfg_apply(const csos_netcfg_t *in);

/* 运行时 getter：供收发路径读取本机地址/掩码/网关。 */
uint32_t netcfg_our_ip(void);
uint32_t netcfg_netmask(void);
uint32_t netcfg_gateway(void);

/* 计算下一跳：同网段取目的地址，否则取网关；网关为 0 返回 -ENETUNREACH。 */
int netcfg_next_hop(uint32_t dst_be, uint32_t *hop_be);

#endif
