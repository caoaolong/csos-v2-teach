#include <kernel/net/netdev.h>
#include <kernel/net/e1000.h>
#include <kernel/net/net_stack.h>

void init_net_dev()
{
    netdev_registry_init();
    net_stack_init();
    init_e1000();
}
