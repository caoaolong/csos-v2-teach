#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <arp.h>
#include <netinfo.h>
#include "netutil.h"

static const char *tcp_state_name(uint8_t st)
{
    switch (st)
    {
    case 0:
        return "CLOSED";
    case 1:
        return "LISTEN";
    case 2:
        return "SYN_SENT";
    case 3:
        return "SYN_RCVD";
    case 4:
        return "ESTABLISHED";
    case 5:
        return "FIN_WAIT_1";
    case 6:
        return "FIN_WAIT_2";
    case 7:
        return "CLOSE_WAIT";
    case 8:
        return "CLOSING";
    case 9:
        return "LAST_ACK";
    case 10:
        return "TIME_WAIT";
    default:
        return "UNKNOWN";
    }
}

static void format_addr(uint32_t ip, uint16_t port, char *out, size_t cap)
{
    char iptext[16];

    ip_str(ip, iptext);
    snprintf(out, cap, "%s:%u", iptext, (unsigned)port);
}

int main(int argc, char *argv[])
{
    csos_netstat_entry_t entries[CSOS_NETSTAT_MAX];
    csos_arpent_t arps[32];
    long n;
    long i;
    char local[32];
    char remote[32];

    if (argc > 1)
    {
        printf("usage: netstat\n");
        exit(1);
    }

    printf("Active TCP connections:\n");
    printf("%-6s %-24s %-24s %-12s %s\n", "Proto", "Local Address",
           "Foreign Address", "State", "RxQ");
    n = netstat_tcp(entries, CSOS_NETSTAT_MAX);
    if (n < 0)
    {
        printf("netstat: tcp snapshot failed\n");
        exit(1);
    }
    for (i = 0; i < n; i++)
    {
        format_addr(entries[i].local_ip, entries[i].local_port, local,
                    sizeof(local));
        format_addr(entries[i].remote_ip, entries[i].remote_port, remote,
                    sizeof(remote));
        printf("%-6s %-24s %-24s %-12s %u\n", "tcp", local, remote,
               tcp_state_name(entries[i].state),
               (unsigned)entries[i].rx_pending);
    }
    if (n == 0)
        printf("(none)\n");

    printf("\nActive UDP sockets:\n");
    printf("%-6s %-24s %-24s %-12s %s\n", "Proto", "Local Address",
           "Foreign Address", "State", "RxQ");
    n = netstat_udp(entries, CSOS_NETSTAT_MAX);
    if (n < 0)
    {
        printf("netstat: udp snapshot failed\n");
        exit(1);
    }
    for (i = 0; i < n; i++)
    {
        format_addr(entries[i].local_ip, entries[i].local_port, local,
                    sizeof(local));
        format_addr(entries[i].remote_ip, entries[i].remote_port, remote,
                    sizeof(remote));
        printf("%-6s %-24s %-24s %-12s %u\n", "udp", local, remote,
               entries[i].state ? "CONNECTED" : "UNCONN",
               (unsigned)entries[i].rx_pending);
    }
    if (n == 0)
        printf("(none)\n");

    printf("\nARP cache:\n");
    printf("%-16s %-8s %s\n", "Address", "HWtype", "Hardware addr");
    n = arp_table(arps, 32);
    if (n < 0)
    {
        printf("netstat: arp table failed\n");
        exit(1);
    }
    for (i = 0; i < n; i++)
    {
        char ip[16];
        char mac[18];

        ip_str(arps[i].ip, ip);
        mac_str(arps[i].mac, mac);
        printf("%-16s %-8s %s\n", ip, "ether", mac);
    }
    if (n == 0)
        printf("(empty)\n");
    return 0;
}
