#include <kernel/net/netdev.h>
#include <kernel/net/e1000.h>
#include <kernel/net/arp.h>
#include <kernel/net/icmp.h>

void init_net_dev()
{
    netdev_registry_init();
    arp_init();
    icmp_init();
    init_e1000();
}
