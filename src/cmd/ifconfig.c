#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <netcfg.h>
#include <dns.h>
#include "netutil.h"

static void print_ip(const char *label, uint32_t ip)
{
    char buf[16];

    printf("%s", label);
    if (ip == 0)
    {
        printf("(none)\n");
        return;
    }
    ip_str(ip, buf);
    printf("%s\n", buf);
}

int main(int argc, char *argv[])
{
    csos_netcfg_t cfg;
    uint32_t servers[2];
    int nservers;
    int i;

    if (argc > 2)
    {
        printf("usage: ifconfig\n");
        exit(1);
    }
    if (netcfg_get(&cfg) != 0)
    {
        printf("ifconfig: netcfg_get failed\n");
        exit(1);
    }

    printf("net0: flags=UP\n");
    print_ip("    inet ", cfg.ip);
    print_ip("    netmask ", cfg.mask);
    print_ip("    gateway ", cfg.gw);
    print_ip("    dns1 ", cfg.dns1);
    print_ip("    dns2 ", cfg.dns2);
    printf("    mode: %s\n", cfg.dhcp ? "DHCP" : "static");

    nservers = dns_get_servers(servers);
    printf("    effective dns:");
    if (nservers == 0)
    {
        printf(" (none)\n");
    }
    else
    {
        for (i = 0; i < nservers; i++)
        {
            char buf[16];

            ip_str(servers[i], buf);
            printf(" %s", buf);
        }
        printf("\n");
    }
    return 0;
}
