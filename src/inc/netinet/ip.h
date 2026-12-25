#ifndef CSOS_NETINET_IP_H
#define CSOS_NETINET_IP_H

#include <netinet/in.h>

#ifndef IPTOS_LOWDELAY
#define IPTOS_LOWDELAY 0x10
#define IPTOS_THROUGHPUT 0x08
#define IPTOS_RELIABILITY 0x04
#define IPTOS_MINCOST 0x02
#endif

#endif
