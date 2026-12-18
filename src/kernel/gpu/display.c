#include <kernel/gpu/display.h>
#include <stddef.h>

static void (*g_wait_vblank)(void);
static void (*g_flush)(void);
static void (*g_flush_rect)(uint32_t x, uint32_t y, uint32_t w, uint32_t h);

void display_set_ops(void (*wait_vblank)(void), void (*flush)(void),
                     void (*flush_rect)(uint32_t x, uint32_t y, uint32_t w,
                                        uint32_t h))
{
    g_wait_vblank = wait_vblank;
    g_flush = flush;
    g_flush_rect = flush_rect;
}

/* 等待显示器垂直消隐 */
void display_wait_vblank(void)
{
    if (g_wait_vblank != NULL)
        g_wait_vblank();
}

/* 刷新显示 */
void display_flush(void)
{
    if (g_flush != NULL)
        g_flush();
}

/* 局部刷新：只传输并刷新指定矩形；无局部刷新实现时退化为整屏刷新 */
void display_flush_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (g_flush_rect != NULL)
        g_flush_rect(x, y, w, h);
    else if (g_flush != NULL)
        g_flush();
}
