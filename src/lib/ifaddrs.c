#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netcfg.h>
#include <netinfo.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct sockaddr_in *ifaddrs_make_in(uint32_t ip_be)
{
    struct sockaddr_in *sa = (struct sockaddr_in *)calloc(1, sizeof(*sa));

    if (sa == NULL)
        return NULL;
    sa->sin_family = AF_INET;
    sa->sin_addr.s_addr = htonl(ip_be);
    return sa;
}

static void ifaddrs_free_node(struct ifaddrs *ifa)
{
    if (ifa == NULL)
        return;
    free(ifa->ifa_name);
    free(ifa->ifa_addr);
    free(ifa->ifa_netmask);
    free(ifa->ifa_broadaddr);
    free(ifa->ifa_data);
    free(ifa);
}

void freeifaddrs(struct ifaddrs *ifa)
{
    while (ifa != NULL)
    {
        struct ifaddrs *next = ifa->ifa_next;

        ifaddrs_free_node(ifa);
        ifa = next;
    }
}

int getifaddrs(struct ifaddrs **ifap)
{
    struct ifaddrs *head = NULL;
    struct ifaddrs *tail = NULL;
    csos_netdev_info_t devs[CSOS_NETDEV_MAX];
    csos_netcfg_t cfg;
    long ndev = 0;
    long i;

    if (ifap == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    *ifap = NULL;

    if (netcfg_get(&cfg) != 0)
        memset(&cfg, 0, sizeof(cfg));
    ndev = netdev_info(devs, CSOS_NETDEV_MAX);
    if (ndev < 0)
        ndev = 0;
    if (ndev > CSOS_NETDEV_MAX)
        ndev = CSOS_NETDEV_MAX;

    /* lo */
    {
        struct ifaddrs *ifa = (struct ifaddrs *)calloc(1, sizeof(*ifa));
        struct sockaddr_in *addr = ifaddrs_make_in(0x7f000001u);
        struct sockaddr_in *mask = ifaddrs_make_in(0xff000000u);

        if (ifa == NULL || addr == NULL || mask == NULL)
        {
            free(ifa);
            free(addr);
            free(mask);
            errno = ENOMEM;
            goto fail;
        }
        ifa->ifa_name = (char *)malloc(3);
        if (ifa->ifa_name == NULL)
        {
            free(ifa);
            free(addr);
            free(mask);
            errno = ENOMEM;
            goto fail;
        }
        memcpy(ifa->ifa_name, "lo", 3);
        ifa->ifa_flags = IFF_UP | IFF_RUNNING | IFF_LOOPBACK;
        ifa->ifa_addr = (struct sockaddr *)addr;
        ifa->ifa_netmask = (struct sockaddr *)mask;
        head = tail = ifa;
    }

    for (i = 0; i < ndev; i++)
    {
        struct ifaddrs *ifa = (struct ifaddrs *)calloc(1, sizeof(*ifa));
        size_t nlen = strlen(devs[i].name) + 1;

        if (ifa == NULL)
        {
            errno = ENOMEM;
            goto fail;
        }
        ifa->ifa_name = (char *)malloc(nlen);
        if (ifa->ifa_name == NULL)
        {
            free(ifa);
            errno = ENOMEM;
            goto fail;
        }
        memcpy(ifa->ifa_name, devs[i].name, nlen);
        ifa->ifa_flags = IFF_BROADCAST;
        if (devs[i].state == CSOS_NETDEV_UP)
            ifa->ifa_flags |= IFF_UP | IFF_RUNNING;

        if (i == 0 && cfg.ip != 0)
        {
            struct sockaddr_in *addr = ifaddrs_make_in(cfg.ip);
            struct sockaddr_in *mask = cfg.mask ? ifaddrs_make_in(cfg.mask) : NULL;
            struct sockaddr_in *brd = NULL;

            if (addr == NULL || (cfg.mask != 0 && mask == NULL))
            {
                free(addr);
                free(mask);
                ifaddrs_free_node(ifa);
                errno = ENOMEM;
                goto fail;
            }
            ifa->ifa_addr = (struct sockaddr *)addr;
            ifa->ifa_netmask = (struct sockaddr *)mask;
            if (mask != NULL)
                brd = ifaddrs_make_in(cfg.ip | ~cfg.mask);
            if (brd != NULL)
                ifa->ifa_broadaddr = (struct sockaddr *)brd;
        }

        tail->ifa_next = ifa;
        tail = ifa;
    }

    *ifap = head;
    return 0;

fail:
    freeifaddrs(head);
    return -1;
}
