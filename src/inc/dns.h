#ifndef CSOS_DNS_H
#define CSOS_DNS_H

#include <stddef.h>
#include <stdint.h>

#define DNS_PORT 53u
#define DNS_MAX_QUERY 512u
#define DNS_MAX_RESPONSE 1024u

/* 构造一个查询 A 记录的 DNS 报文；成功返回报文长度，失败返回 -1 并设置 errno。 */
int dns_build_query(const char *name, uint16_t id, uint8_t *buf, size_t cap);

/* 解析 DNS 应答中的第一条 A 记录；成功返回 0，失败返回 -1 并设置 errno。 */
int dns_parse_response(const uint8_t *buf, size_t len, uint16_t id,
                       uint32_t *ip_be, uint32_t *ttl_sec);

/* 使用 netcfg 中配置的 dns1/dns2 解析域名为 IPv4（大端序数值）。
 * 成功返回 0，失败返回 -1 并设置 errno。 */
int dns_resolve(const char *name, uint32_t *ip_be);

#endif
