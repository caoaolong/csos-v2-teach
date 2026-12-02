#include <kernel/gpu/display.h>
#include <stddef.h>

/* 当前显示后端注册的两个可选动作；NULL 表示该动作无需执行 */
static void (*g_wait_vblank)(void);
static void (*g_flush)(void);

void display_set_ops(void (*wait_vblank)(void), void (*flush)(void))
{
    g_wait_vblank = wait_vblank;
    g_flush = flush;
}

void display_wait_vblank(void)
{
    if (g_wait_vblank != NULL)
        g_wait_vblank();
}

void display_flush(void)
{
    if (g_flush != NULL)
        g_flush();
}
