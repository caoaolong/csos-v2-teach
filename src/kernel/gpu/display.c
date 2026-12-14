#include <kernel/gpu/display.h>
#include <stddef.h>

static void (*g_wait_vblank)();
static void (*g_flush)();

void display_set_ops(void (*wait_vblank)(), void (*flush)())
{
    g_wait_vblank = wait_vblank;
    g_flush = flush;
}

/* 等待显示器垂直消隐 */
void display_wait_vblank()
{
    if (g_wait_vblank != NULL)
        g_wait_vblank();
}

/* 刷新显示 */
void display_flush()
{
    if (g_flush != NULL)
        g_flush();
}
