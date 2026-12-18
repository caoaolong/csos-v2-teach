#ifndef CSOS_DNS_H
#define CSOS_DNS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>

#define DNS_PORT 53u
#define DNS_MAX_QUERY 512u
#define DNS_MAX_RESPONSE 2048u
#define DNS_MAX_ADDRS 6u
#define DNS_MAX_CNAMES 4u
#define DNS_NAME_MAX 256u

typedef struct csos_dns_addr
{
    char name[DNS_NAME_MAX];
    uint32_t ip_be;
    uint32_t ttl_sec;
} csos_dns_addr_t;

typedef struct csos_dns_cname
{
    char name[DNS_NAME_MAX];
    char target[DNS_NAME_MAX];
    uint32_t ttl_sec;
    uint32_t _pad;
} csos_dns_cname_t;

typedef struct csos_dns_result
{
    uint32_t addr_count;
    uint32_t cname_count;
    csos_dns_addr_t addrs[DNS_MAX_ADDRS];
    csos_dns_cname_t cnames[DNS_MAX_CNAMES];
} csos_dns_result_t;

/* 严格解析 a.b.c.d，成功返回 0 并写大端序数值。 */
int dns_parse_ipv4(const char *s, uint32_t *ip_be);

/* 构造一个查询 A 记录的 DNS 报文；成功返回报文长度，失败返回 -1 并设置 errno。 */
int dns_build_query(const char *name, uint16_t id, uint8_t *buf, size_t cap);

/* 解析 DNS 应答；成功返回 0 并写第一条 A 记录，失败返回 -1 并设置 errno。 */
int dns_parse_response(const uint8_t *buf, size_t len, uint16_t id,
                       uint32_t *ip_be, uint32_t *ttl_sec);

/* 解析全部 CNAME / A 记录；成功返回 0，失败返回 -1 并设置 errno。 */
int dns_parse_response_all(const uint8_t *buf, size_t len, uint16_t id,
                           csos_dns_result_t *out);

/* 获取当前生效的 DNS 服务器（优先 /etc/resolv.conf，否则 netcfg）。返回数量 0..2。 */
int dns_get_servers(uint32_t servers[2]);

/* 直接向 DNS 服务器查询（不走 hosts/cache；支持 UDP 及 TC 后的 TCP 回退）。 */
int dns_query(const char *name, csos_dns_result_t *out);

/* 直接向指定 DNS 服务器（IPv4 大端序）查询，支持 UDP 及 TC 后的 TCP 回退。 */
int dns_query_server(uint32_t server_ip, const char *name,
                     csos_dns_result_t *out);

/* 完整解析流程：数值 IP / /etc/hosts / DNS 缓存 / 网络查询，并写回缓存。 */
int dns_resolve_ex(const char *name, csos_dns_result_t *out);

/* 兼容接口：返回第一条 A 记录。 */
int dns_resolve(const char *name, uint32_t *ip_be);

/* 清空 DNS 缓存。 */
void dns_cache_clear(void);

#ifdef __cplusplus
}
#endif

#endif
