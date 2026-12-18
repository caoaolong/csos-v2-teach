#ifndef CSOS_ARP_H
#define CSOS_ARP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

typedef struct csos_arpent
{
    uint32_t ip;
    uint8_t mac[6];
    uint8_t _pad[2];
} csos_arpent_t;

#ifdef __cplusplus
}
#endif

#endif
