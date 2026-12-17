#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <netcfg.h>
#include <dns.h>
#include <netinfo.h>
#include "netutil.h"

static void print_ip_value(uint32_t ip)
{
    char buf[16];

    if (ip == 0)
    {
        printf("(none)");
        return;
    }
    ip_str(ip, buf);
    printf("%s", buf);
}

static void print_ip_line(const char *label, uint32_t ip)
{
    printf("%s", label);
    print_ip_value(ip);
    printf("\n");
}

static const char *dhcp_state_name(uint8_t st)
{
    switch (st)
    {
    case CSOS_DHCP_IDLE:
        return "idle";
    case CSOS_DHCP_SELECTING:
        return "selecting";
    case CSOS_DHCP_REQUESTING:
        return "requesting";
    case CSOS_DHCP_BOUND:
        return "bound";
    case CSOS_DHCP_RENEWING:
        return "renewing";
    case CSOS_DHCP_REBINDING:
        return "rebinding";
    default:
        return "unknown";
    }
}

int main(int argc, char *argv[])
{
    csos_netcfg_t cfg;
    csos_netdev_info_t devs[CSOS_NETDEV_MAX];
    csos_dhcp_info_t dhcp;
    uint32_t servers[2];
    int nservers;
    long ndev;
    long i;

    if (argc > 1)
    {
        printf("usage: ifconfig\n");
        exit(1);
    }
    if (netcfg_get(&cfg) != 0)
    {
        printf("ifconfig: netcfg_get failed\n");
        exit(1);
    }

    ndev = netdev_info(devs, CSOS_NETDEV_MAX);
    if (ndev < 0)
        ndev = 0;
    for (i = 0; i < ndev; i++)
    {
        char mac[18];
        const char *state = "UNINIT";

        if (devs[i].state == CSOS_NETDEV_UP)
            state = "UP";
        else if (devs[i].state == CSOS_NETDEV_READY)
            state = "READY";
        mac_str(devs[i].mac, mac);
        printf("%s: flags=%s state=%s\n", devs[i].name,
               devs[i].state == CSOS_NETDEV_UP ? "UP" : "DOWN", state);
        printf("    mac %s\n", mac);
        printf("    RX packets %llu dropped %llu\n",
               (unsigned long long)devs[i].rx_packets,
               (unsigned long long)devs[i].rx_dropped);
        printf("    TX packets %llu dropped %llu\n",
               (unsigned long long)devs[i].tx_packets,
               (unsigned long long)devs[i].tx_dropped);
    }
    if (ndev == 0)
        printf("net0: no network device\n");

    print_ip_line("    inet ", cfg.ip);
    print_ip_line("    netmask ", cfg.mask);
    print_ip_line("    gateway ", cfg.gw);
    print_ip_line("    dns1 ", cfg.dns1);
    print_ip_line("    dns2 ", cfg.dns2);
    printf("    mode: %s\n", cfg.dhcp ? "DHCP" : "static");

    if (dhcp_info(&dhcp) == 0)
    {
        printf("    dhcp state: %s\n", dhcp_state_name(dhcp.state));
        if (dhcp.has_lease)
        {
            printf("    dhcp lease: ");
            print_ip_value(dhcp.ip);
            printf(" mask ");
            print_ip_value(dhcp.mask);
            printf("\n");
            printf("    dhcp server: ");
            print_ip_value(dhcp.server_id);
            printf(", lease %u s, remaining %u s\n",
                   (unsigned)dhcp.lease_sec,
                   (unsigned)dhcp.remaining_sec);
            printf("    dhcp dns: ");
            print_ip_value(dhcp.dns1);
            printf(", ");
            print_ip_value(dhcp.dns2);
            printf("\n");
        }
    }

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
