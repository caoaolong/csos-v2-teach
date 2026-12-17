#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <netcfg.h>
#include "netutil.h"

static void ip_text(uint32_t ip, char out[16])
{
    ip_str(ip, out);
}

int main(int argc, char *argv[])
{
    csos_netcfg_t cfg;
    char dst[16];
    char gw[16];
    char mask[16];
    char net[16];
    uint32_t network;

    if (argc > 1)
    {
        printf("usage: route\n");
        exit(1);
    }
    if (netcfg_get(&cfg) != 0)
    {
        printf("route: netcfg_get failed\n");
        exit(1);
    }

    printf("Kernel IP routing table\n");
    printf("%-16s %-16s %-16s %-6s %s\n", "Destination", "Gateway",
           "Genmask", "Flags", "Iface");

    ip_text(0, dst);
    ip_text(cfg.gw, gw);
    ip_text(0, mask);
    if (cfg.gw != 0)
        printf("%-16s %-16s %-16s %-6s %s\n", dst, gw, mask, "UG", "net0");

    network = cfg.ip & cfg.mask;
    ip_text(network, net);
    ip_text(0, gw);
    ip_text(cfg.mask, mask);
    printf("%-16s %-16s %-16s %-6s %s\n", net, gw, mask, "U", "net0");

    if (cfg.gw == 0)
    {
        printf("\nDefault gateway: none\n");
    }
    else
    {
        ip_text(cfg.gw, gw);
        printf("\nDefault gateway: %s\n", gw);
    }
    return 0;
}
