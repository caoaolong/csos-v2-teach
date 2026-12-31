#ifndef CSOS_NETINET_IN_H
#define CSOS_NETINET_IN_H

#include <sys/socket.h>
#include <stdint.h>

#ifndef IPPORT_RESERVED
#define IPPORT_RESERVED 1024
#endif

#ifndef IPPROTO_IP
#define IPPROTO_IP 0
#endif
#ifndef IPPROTO_ICMP
#define IPPROTO_ICMP 1
#endif
#ifndef IPPROTO_TCP
#define IPPROTO_TCP 6
#endif
#ifndef IN_LOOPBACKNET
#define IN_LOOPBACKNET 127
#endif
#ifndef IN6_IS_ADDR_UNSPECIFIED
#define IN6_IS_ADDR_UNSPECIFIED(a) \
    (((const uint32_t *)(const void *)(a))[0] == 0 && \
     ((const uint32_t *)(const void *)(a))[1] == 0 && \
     ((const uint32_t *)(const void *)(a))[2] == 0 && \
     ((const uint32_t *)(const void *)(a))[3] == 0)
#define IN6_IS_ADDR_LOOPBACK(a) \
    (((const uint32_t *)(const void *)(a))[0] == 0 && \
     ((const uint32_t *)(const void *)(a))[1] == 0 && \
     ((const uint32_t *)(const void *)(a))[2] == 0 && \
     ((const uint32_t *)(const void *)(a))[3] == htonl(1))
#define IN6_IS_ADDR_LINKLOCAL(a) \
    ((((const uint8_t *)(const void *)(a))[0] == 0xfe) && \
     ((((const uint8_t *)(const void *)(a))[1] & 0xc0) == 0x80))
#define IN6_IS_ADDR_SITELOCAL(a) \
    ((((const uint8_t *)(const void *)(a))[0] == 0xfe) && \
     ((((const uint8_t *)(const void *)(a))[1] & 0xc0) == 0xc0))
#define IN6_IS_ADDR_MULTICAST(a) \
    (((const uint8_t *)(const void *)(a))[0] == 0xff)
#define IN6_IS_ADDR_V4MAPPED(a) \
    (((const uint32_t *)(const void *)(a))[0] == 0 && \
     ((const uint32_t *)(const void *)(a))[1] == 0 && \
     ((const uint32_t *)(const void *)(a))[2] == htonl(0x0000ffff))
#endif
#ifndef IPPROTO_UDP
#define IPPROTO_UDP 17
#endif
#ifndef IPPROTO_IPV6
#define IPPROTO_IPV6 41
#endif

#ifndef INET_ADDRSTRLEN
#define INET_ADDRSTRLEN 16
#endif
#ifndef INET6_ADDRSTRLEN
#define INET6_ADDRSTRLEN 46
#endif

#ifndef INADDR_ANY
#define INADDR_ANY ((in_addr_t)0x00000000u)
#endif
#ifndef INADDR_LOOPBACK
#define INADDR_LOOPBACK ((in_addr_t)0x7f000001u)
#endif
#ifndef INADDR_NONE
#define INADDR_NONE ((in_addr_t)0xffffffffu)
#endif
#ifndef INADDR_BROADCAST
#define INADDR_BROADCAST ((in_addr_t)0xffffffffu)
#endif

#ifndef IP_TOS
#define IP_TOS 1
#endif
#ifndef IP_TTL
#define IP_TTL 2
#endif
#ifndef IP_OPTIONS
#define IP_OPTIONS 4
#endif
#ifndef IPV6_V6ONLY
#define IPV6_V6ONLY 26
#endif
#ifndef IPV6_TCLASS
#define IPV6_TCLASS 67
#endif

struct ip_mreq
{
    struct in_addr imr_multiaddr;
    struct in_addr imr_interface;
};

#endif
