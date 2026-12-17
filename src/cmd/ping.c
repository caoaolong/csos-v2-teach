#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <icmp.h>
#include <dns.h>
#include "netutil.h"

#define PING_COUNT 4
#define PING_TIMEOUT_MS 1000u

int main(int argc, char *argv[])
{
    uint32_t ip = 0u;
    char ips[16];
    const char *target = NULL;
    int is_domain = 0;
    int received = 0;
    int i;

    if (argc > 2)
    {
        printf("usage: ping [ip|host]\n");
        exit(1);
    }
    if (argc == 2)
    {
        target = argv[1];
        if (ip_parse(target, &ip) != 0)
        {
            if (dns_resolve(target, &ip) != 0)
            {
                if (errno == ENOENT)
                    printf("ping: %s: Name or service not known\n", target);
                else if (errno == ETIMEDOUT)
                    printf("ping: DNS lookup for %s timed out\n", target);
                else if (errno == ENETUNREACH)
                    printf("ping: DNS server unavailable\n");
                else
                    printf("ping: DNS lookup for %s failed\n", target);
                exit(1);
            }
            is_domain = 1;
        }
    }
    else
    {
        ip_parse("192.168.70.1", &ip); /* 默认 TAP 宿主侧 */
    }
    ip_str(ip, ips);
    if (is_domain)
        printf("PING %s (%s) 64 bytes of data\n", target, ips);
    else
        printf("PING %s 64 bytes of data\n", ips);
    for (i = 0; i < PING_COUNT; i++)
    {
        csos_pingres_t res;
        char from[16];

        if (ping((unsigned long)ip, &res, PING_TIMEOUT_MS) != 0)
        {
            if (errno == ENOENT || errno == ENODEV)
                printf("Destination Host Unreachable\n");
            else
                printf("Request timeout for icmp_seq %d\n", i + 1);
        }
        else
        {
            unsigned int ms;
            unsigned int frac;
            const char *pad;

            ip_str(res.ip, from);
            ms = res.rtt_us / 1000u;
            frac = res.rtt_us % 1000u;
            pad = frac < 10u ? "00" : (frac < 100u ? "0" : "");
            printf("64 bytes from %s: icmp_seq=%d ttl=%d time=%u.%s%u ms\n",
                   from, (int)res.seq, (int)res.ttl, ms, pad, frac);
            received++;
        }
        if (i + 1 < PING_COUNT)
            sleep(1000);
    }
    printf("--- %s ping statistics ---\n", target != NULL ? target : ips);
    printf("%d packets transmitted, %d received, %d%% packet loss\n",
           PING_COUNT, received, (PING_COUNT - received) * 100 / PING_COUNT);
    exit(0);
}
