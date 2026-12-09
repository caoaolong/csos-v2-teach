#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <arp.h>

static const char g_hex[] = "0123456789abcdef";

static void mac_str(const uint8_t mac[6], char out[18])
{
    int i;

    for (i = 0; i < 6; i++)
    {
        out[i * 3] = g_hex[(mac[i] >> 4) & 0x0F];
        out[i * 3 + 1] = g_hex[mac[i] & 0x0F];
        out[i * 3 + 2] = i < 5 ? ':' : '\0';
    }
}

static void ip_str(uint32_t ip, char out[16])
{
    unsigned long a = (ip >> 24) & 0xFFu;
    unsigned long b = (ip >> 16) & 0xFFu;
    unsigned long c = (ip >> 8) & 0xFFu;
    unsigned long d = ip & 0xFFu;
    unsigned long v[4];
    int n = 0;
    int k;

    v[0] = a;
    v[1] = b;
    v[2] = c;
    v[3] = d;
    for (k = 0; k < 4; k++)
    {
        char rev[4];
        int m = 0;

        if (v[k] == 0)
            rev[m++] = '0';
        while (v[k] > 0)
        {
            rev[m++] = (char)('0' + v[k] % 10);
            v[k] /= 10;
        }
        while (m > 0)
            out[n++] = rev[--m];
        if (k < 3)
            out[n++] = '.';
    }
    out[n] = '\0';
}

static int parse_ip(const char *s, uint32_t *out)
{
    unsigned long v[4] = {0, 0, 0, 0};
    int k = 0;
    int digits = 0;

    if (s == NULL || out == NULL)
        return -1;
    for (;;)
    {
        char ch = *s++;

        if (ch >= '0' && ch <= '9')
        {
            v[k] = v[k] * 10 + (unsigned long)(ch - '0');
            if (v[k] > 255)
                return -1;
            digits++;
            continue;
        }
        if ((ch == '.' || ch == '\0') && digits > 0)
        {
            digits = 0;
            k++;
            if (ch == '\0')
                break;
            if (k > 3)
                return -1;
            continue;
        }
        return -1;
    }
    if (k != 4)
        return -1;
    *out = (uint32_t)((v[0] << 24) | (v[1] << 16) | (v[2] << 8) | v[3]);
    return 0;
}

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

        if (parse_ip(argv[1], &ip) != 0)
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
