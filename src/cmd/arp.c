#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <arp.h>
#include "netutil.h"

int main(int argc, char *argv[])
{
    if (argc == 1)
    {
        csos_arpent_t ents[32];
        long n;
        long i;

        n = arp_table(ents, 32);
        if (n < 0)
        {
            printf("arp: table failed\n");
            exit(1);
        }
        if (n == 0)
            printf("arp: empty\n");
        for (i = 0; i < n; i++)
        {
            char ip[16];
            char mac[18];

            ip_str(ents[i].ip, ip);
            mac_str(ents[i].mac, mac);
            printf("%s at %s\n", ip, mac);
        }
        exit(0);
    }
    if (argc == 2)
    {
        uint32_t ip;
        uint8_t mac[6];
        char ips[16];
        char macs[18];

        if (ip_parse(argv[1], &ip) != 0)
        {
            printf("usage: arp [ip]\n");
            exit(1);
        }
        if (arp_resolve((unsigned long)ip, mac) != 0)
        {
            ip_str(ip, ips);
            printf("%s: incomplete\n", ips);
            exit(1);
        }
        ip_str(ip, ips);
        mac_str(mac, macs);
        printf("%s at %s\n", ips, macs);
        exit(0);
    }
    printf("usage: arp [ip]\n");
    exit(1);
}
