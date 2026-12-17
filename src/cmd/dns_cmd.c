#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <netcfg.h>
#include <dns.h>
#include "netutil.h"
#include "dns_cmd.h"

static void print_ip_or_none(uint32_t ip)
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

static void print_current_dns(void)
{
    csos_netcfg_t cfg;
    uint32_t servers[2];
    int n;
    int i;

    printf("DNS1: ");
    if (netcfg_get(&cfg) == 0)
        print_ip_or_none(cfg.dns1);
    else
        printf("(unavailable)");
    printf("\nDNS2: ");
    if (netcfg_get(&cfg) == 0)
        print_ip_or_none(cfg.dns2);
    else
        printf("(unavailable)");
    printf("\nEffective DNS:");
    n = dns_get_servers(servers);
    if (n == 0)
    {
        printf(" (none)\n");
        return;
    }
    for (i = 0; i < n; i++)
    {
        char buf[16];

        ip_str(servers[i], buf);
        printf(" %s", buf);
    }
    printf("\n");
}

static const char *dns_error_text(int e)
{
    switch (e)
    {
    case ENOENT:
        return "Name or service not known";
    case ETIMEDOUT:
        return "DNS query timed out";
    case ENETUNREACH:
        return "No DNS server available/unreachable";
    case EINVAL:
        return "Invalid hostname";
    case EMSGSIZE:
        return "DNS response too large";
    case EBADMSG:
        return "Malformed DNS response";
    default:
        return "DNS query failed";
    }
}

static void print_name_dot(const char *name)
{
    printf("%s.", name != NULL && name[0] != '\0' ? name : "?");
}

static int parse_dns_server_arg(const char *arg, uint32_t *ip)
{
    const char *p = arg;

    if (p == NULL || p[0] == '\0')
        return -1;
    if (p[0] == '@')
        p++;
    if (dns_parse_ipv4(p, ip) != 0 || *ip == 0 || *ip == 0xFFFFFFFFu)
        return -1;
    return 0;
}

static void print_usage(int dig_mode)
{
    if (dig_mode)
        printf("usage: dig [@server] <host>\n");
    else
        printf("usage: nslookup <host> [dns-server]\n");
}

int dns_cmd_main(int argc, char *argv[], int dig_mode)
{
    csos_dns_result_t res;
    uint32_t servers[2];
    char server_str[16];
    int nservers;
    uint32_t i;
    const char *host = NULL;
    uint32_t override_ip = 0;
    int has_override = 0;
    int argi;
    int rc;

    for (argi = 1; argi < argc; argi++)
    {
        const char *a = argv[argi];

        if (a[0] == '@')
        {
            if (has_override || parse_dns_server_arg(a, &override_ip) != 0)
            {
                printf("%s: bad DNS server '%s'\n",
                       dig_mode ? "dig" : "nslookup", a);
                print_usage(dig_mode);
                return 1;
            }
            has_override = 1;
        }
        else if (host == NULL)
        {
            host = a;
        }
        else if (!has_override &&
                 parse_dns_server_arg(a, &override_ip) == 0)
        {
            has_override = 1;
        }
        else
        {
            print_usage(dig_mode);
            return 1;
        }
    }
    if (host == NULL)
    {
        print_current_dns();
        print_usage(dig_mode);
        return 1;
    }

    print_current_dns();
    if (has_override)
    {
        char obuf[16];

        ip_str(override_ip, obuf);
        printf("Query DNS: %s\n", obuf);
    }
    if (has_override)
        rc = dns_query_server(override_ip, host, &res);
    else
        rc = dns_query(host, &res);
    if (rc != 0)
    {
        int e = errno;

        printf("%s: %s: %s (errno=%d)\n",
               dig_mode ? "dig" : "nslookup", host, dns_error_text(e), e);
        return 1;
    }

    if (has_override)
    {
        ip_str(override_ip, server_str);
    }
    else
    {
        nservers = dns_get_servers(servers);
        if (nservers > 0)
            ip_str(servers[0], server_str);
        else
            strcpy(server_str, "0.0.0.0");
    }

    if (dig_mode)
    {
        printf("\n; <<>> csos dig <<>> %s\n", host);
        printf(";; SERVER: %s#%u\n", server_str, (unsigned)DNS_PORT);
        printf(";; QUESTION SECTION:\n;%s. IN A\n", host);
        printf(";; ANSWER SECTION:\n");
        for (i = 0; i < res.cname_count; i++)
        {
            print_name_dot(res.cnames[i].name);
            printf("\t%u\tIN\tCNAME\t", (unsigned)res.cnames[i].ttl_sec);
            print_name_dot(res.cnames[i].target);
            printf("\n");
        }
        for (i = 0; i < res.addr_count; i++)
        {
            char buf[16];

            print_name_dot(res.addrs[i].name[0] != '\0'
                               ? res.addrs[i].name
                               : host);
            ip_str(res.addrs[i].ip_be, buf);
            printf("\t%u\tIN\tA\t%s\n", (unsigned)res.addrs[i].ttl_sec,
                   buf);
        }
        return 0;
    }

    printf("\nServer:  %s\n", server_str);
    printf("Address: %s#%u\n\n", server_str, (unsigned)DNS_PORT);
    printf("Name:    %s\n", host);
    for (i = 0; i < res.cname_count; i++)
    {
        printf("CNAME:   %s -> %s\n", res.cnames[i].name,
               res.cnames[i].target);
    }
    for (i = 0; i < res.addr_count; i++)
    {
        char buf[16];

        ip_str(res.addrs[i].ip_be, buf);
        printf("Address: %s (ttl %u)\n", buf,
               (unsigned)res.addrs[i].ttl_sec);
    }
    return 0;
}
