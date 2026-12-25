#include "comp.h"
#include "cursor.h"
#include "desktop.h"
#include "frame.h"
#include "menu.h"
#include <gfx/cursors/arrow.h>
#include <gfx/cursors/ibeam.h>
#include <gfx/cursors/hand.h>
#include <gfx/cursors/move.h>
#include <gfx/cursors/ew.h>
#include <gfx/cursors/ns.h>
#include <gfx/cursors/nesw.h>
#include <gfx/cursors/nwse.h>

/* 光标作为独立 overlay：只在 present_frame() 时叠加到前台缓冲区，
 * 不修改场景缓冲区 g_px，因此各绘制路径不再需要擦/画光标。 */

/* 共享协议里的形状编号必须与这里枚举顺序一致 */
typedef char cursor_shape_id_check[(COMP_CURSOR_COUNT == CURSOR_SHAPE_COUNT) ? 1 : -1];

struct cursor_shape
{
    const uint32_t *px;
    uint32_t w;
    uint32_t h;
    int hx;
    int hy;
};

static const struct cursor_shape g_shapes[CURSOR_SHAPE_COUNT] = {
    {CURSOR_ARROW, CURSOR_ARROW_WIDTH, CURSOR_ARROW_HEIGHT,
     CURSOR_ARROW_HOTSPOT_X, CURSOR_ARROW_HOTSPOT_Y},
    {CURSOR_IBEAM, CURSOR_IBEAM_WIDTH, CURSOR_IBEAM_HEIGHT,
     CURSOR_IBEAM_HOTSPOT_X, CURSOR_IBEAM_HOTSPOT_Y},
    {CURSOR_HAND, CURSOR_HAND_WIDTH, CURSOR_HAND_HEIGHT,
     CURSOR_HAND_HOTSPOT_X, CURSOR_HAND_HOTSPOT_Y},
    {CURSOR_MOVE, CURSOR_MOVE_WIDTH, CURSOR_MOVE_HEIGHT,
     CURSOR_MOVE_HOTSPOT_X, CURSOR_MOVE_HOTSPOT_Y},
    {CURSOR_EW, CURSOR_EW_WIDTH, CURSOR_EW_HEIGHT,
     CURSOR_EW_HOTSPOT_X, CURSOR_EW_HOTSPOT_Y},
    {CURSOR_NS, CURSOR_NS_WIDTH, CURSOR_NS_HEIGHT,
     CURSOR_NS_HOTSPOT_X, CURSOR_NS_HOTSPOT_Y},
    {CURSOR_NESW, CURSOR_NESW_WIDTH, CURSOR_NESW_HEIGHT,
     CURSOR_NESW_HOTSPOT_X, CURSOR_NESW_HOTSPOT_Y},
    {CURSOR_NWSE, CURSOR_NWSE_WIDTH, CURSOR_NWSE_HEIGHT,
     CURSOR_NWSE_HOTSPOT_X, CURSOR_NWSE_HOTSPOT_Y},
};

/* 即将要渲染的鼠标状态 */
static int g_cursor_cur = CURSOR_SHAPE_ARROW;

/* 把当前光标叠加到目标缓冲区。dst 通常是前台显存/最终呈现缓冲区；
 * 透明像素（0）跳过，不保存背景。 */
void cursor_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                    uint32_t height, uint32_t cx, uint32_t cy)
{
    const struct cursor_shape *s = &g_shapes[g_cursor_cur];
    int ox = (int)cx - s->hx;
    int oy = (int)cy - s->hy;
    uint32_t i;
    uint32_t j;

    if (dst == NULL)
        return;
    for (j = 0; j < s->h; j++)
    {
        int y = oy + (int)j;

        if (y < 0 || y >= (int)height)
            continue;
        for (i = 0; i < s->w; i++)
        {
            int x = ox + (int)i;
            uint32_t c;

            if (x < 0 || x >= (int)width)
                continue;
            c = s->px[j * s->w + i];
            if (c != 0)
                dst[(unsigned long)y * stride + (uint32_t)x] = c;
        }
    }
}

void cursor_current_rect(comp_rect_t *out)
{
    const struct cursor_shape *s = &g_shapes[g_cursor_cur];
    int x0;
    int y0;
    int x1;
    int y1;

    if (out == NULL)
        return;
    x0 = (int)g_cx - s->hx;
    y0 = (int)g_cy - s->hy;
    x1 = x0 + (int)s->w;
    y1 = y0 + (int)s->h;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (int)g_width)
        x1 = (int)g_width;
    if (y1 > (int)g_height)
        y1 = (int)g_height;
    if (x1 <= x0 || y1 <= y0)
    {
        out->x = 0;
        out->y = 0;
        out->w = 0;
        out->h = 0;
        return;
    }
    out->x = (uint32_t)x0;
    out->y = (uint32_t)y0;
    out->w = (uint32_t)(x1 - x0);
    out->h = (uint32_t)(y1 - y0);
}

void cursor_init()
{
    g_cursor_cur = CURSOR_SHAPE_ARROW;
}

void cursor_invalidate()
{
    /* 光标位置/形状变化：让主循环重新 present 一次 */
    g_dirty = 1;
}

static int resize_shape(int hit)
{
    if (hit == FRAME_HIT_BORDER_L || hit == FRAME_HIT_BORDER_R)
        return CURSOR_SHAPE_EW;
    if (hit == FRAME_HIT_BORDER_B)
        return CURSOR_SHAPE_NS;
    if (hit == FRAME_HIT_CORNER_TL || hit == FRAME_HIT_CORNER_BR)
        return CURSOR_SHAPE_NWSE;
    return CURSOR_SHAPE_NESW;
}

static int cursor_pick()
{
    cs_window_t *w;

    if (g_resizewin != NULL)
        return resize_shape(g_resize_mode);
    if (g_dragwin != NULL || g_desktop_icons.drag_active(&g_desktop_icons))
        return CURSOR_SHAPE_MOVE;
    if (menu_is_open())
        return CURSOR_SHAPE_ARROW;
    w = hit_top(g_cx, g_cy);
    if (w != NULL)
    {
        int hit = frame_hit(w, g_cx, g_cy);

        if (hit == FRAME_HIT_CAPTION)
            return CURSOR_SHAPE_HAND;
        if (hit == FRAME_HIT_CLIENT)
        {
            if (w->cursor_hint < COMP_CURSOR_COUNT)
                return (int)w->cursor_hint;
            return CURSOR_SHAPE_ARROW;
        }
        if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
            return resize_shape(hit);
        return CURSOR_SHAPE_ARROW;
    }
    if (g_settings_btn.hit(&g_settings_btn, g_cx, g_cy))
        return CURSOR_SHAPE_HAND;
    if (winbtn_at(g_cx, g_cy) >= 0)
        return CURSOR_SHAPE_HAND;
    return CURSOR_SHAPE_ARROW;
}

void cursor_update()
{
    int s = cursor_pick();

    if (s == g_cursor_cur)
        return;
    g_cursor_cur = s;
    g_dirty = 1;
}
