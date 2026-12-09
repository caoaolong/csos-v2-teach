#ifndef CSOS_CMD_NETUTIL_H
#define CSOS_CMD_NETUTIL_H

#include <stdint.h>

static inline void mac_str(const uint8_t mac[6], char out[18])
{
    const char hex[] = "0123456789abcdef";
    int i;

    for (i = 0; i < 6; i++)
    {
        out[i * 3] = hex[(mac[i] >> 4) & 0x0F];
        out[i * 3 + 1] = hex[mac[i] & 0x0F];
        out[i * 3 + 2] = i < 5 ? ':' : '\0';
    }
}

static inline void ip_str(uint32_t ip, char out[16])
{
    unsigned long v[4];
    int n = 0;
    int k;
    int m;

    v[0] = (ip >> 24) & 0xFFu;
    v[1] = (ip >> 16) & 0xFFu;
    v[2] = (ip >> 8) & 0xFFu;
    v[3] = ip & 0xFFu;
    for (k = 0; k < 4; k++)
    {
        char rev[4];

        m = 0;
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

static inline int ip_parse(const char *s, uint32_t *out)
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

#endif
