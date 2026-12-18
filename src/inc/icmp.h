#ifndef CSOS_ICMP_H
#define CSOS_ICMP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

typedef struct csos_pingres
{
    uint32_t ip;     /* 响应来源 IP，大端序 */
    uint32_t rtt_us;  /* 往返时间，微秒 */
    uint16_t seq;
    uint16_t bytes;  /* ICMP 报文长度 */
    uint8_t ttl;
    uint8_t _pad[3];
} csos_pingres_t;

#ifdef __cplusplus
}
#endif

#endif
