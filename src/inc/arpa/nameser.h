#ifndef CSOS_ARPA_NAMESER_H
#define CSOS_ARPA_NAMESER_H

#include <stdint.h>

#define NS_MAXDNAME 1025
#define MAXDNAME NS_MAXDNAME
#define MAXCDNAME 255
#define MAXLABEL 63
#define HFIXEDSZ 12

#define C_IN 1
#define T_A 1
#define T_NS 2
#define T_CNAME 5
#define T_SOA 6
#define T_PTR 12
#define T_MX 15
#define T_TXT 16
#define T_AAAA 28
#define T_SRV 33
#define T_DNAME 39
#define T_RRSIG 46
#define T_DNSKEY 48

typedef struct __ns_msg
{
    unsigned qdcount;
    unsigned ancount;
    unsigned nscount;
    unsigned arcount;
} ns_msg;

typedef struct
{
    unsigned id;
    unsigned qdcount;
    unsigned ancount;
    unsigned nscount;
    unsigned arcount;
} HEADER;

#endif
