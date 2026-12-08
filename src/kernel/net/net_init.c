#include <kernel/net/netdev.h>
#include <kernel/net/e1000.h>

void init_net_dev()
{
    netdev_registry_init();
    init_e1000();
}
