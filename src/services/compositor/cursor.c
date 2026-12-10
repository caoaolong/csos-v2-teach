#include "comp.h"
#include "cursor.h"
#include "frame.h"
#include <gfx/cursors/arrow.h>
#include <gfx/cursors/ibeam.h>
#include <gfx/cursors/hand.h>
#include <gfx/cursors/move.h>
#include <gfx/cursors/ew.h>
#include <gfx/cursors/ns.h>
#include <gfx/cursors/nesw.h>
#include <gfx/cursors/nwse.h>


#define CURSOR_SAVE_W 32
#define CURSOR_SAVE_H 32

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

static uint32_t g_cursor_save[CURSOR_SAVE_W * CURSOR_SAVE_H];
static bool g_cursor_visible;
static uint32_t g_cursor_px;
static uint32_t g_cursor_py;
static int g_cursor_drawn;
static int g_cursor_cur = CURSOR_SHAPE_ARROW;

static void restore_at(uint32_t cx, uint32_t cy, int shape)
{
    const struct cursor_shape *s = &g_shapes[shape];
    int ox = (int)cx - s->hx;
    int oy = (int)cy - s->hy;
    uint32_t i;
    uint32_t j;

    for (j = 0; j < s->h; j++)
    {
        int y = oy + (int)j;

        if (y < 0 || y >= (int)g_height)
            continue;
        for (i = 0; i < s->w; i++)
        {
            int x = ox + (int)i;

            if (x < 0 || x >= (int)g_width)
                continue;
            g_px[(unsigned long)y * g_stride + (uint32_t)x] =
                g_cursor_save[j * CURSOR_SAVE_W + i];
        }
    }
}

static void draw_at(uint32_t cx, uint32_t cy, int shape)
{
    const struct cursor_shape *s = &g_shapes[shape];
    int ox = (int)cx - s->hx;
    int oy = (int)cy - s->hy;
    uint32_t i;
    uint32_t j;

    for (j = 0; j < s->h; j++)
    {
        int y = oy + (int)j;

        if (y < 0 || y >= (int)g_height)
            continue;
        for (i = 0; i < s->w; i++)
        {
            int x = ox + (int)i;
            unsigned long at;
            uint32_t c;

            if (x < 0 || x >= (int)g_width)
                continue;
            at = (unsigned long)y * g_stride + (uint32_t)x;
            g_cursor_save[j * CURSOR_SAVE_W + i] = g_px[at];
            c = s->px[j * s->w + i];
            if (c != 0)
                g_px[at] = c;
        }
    }
}

void cursor_init(void)
{
    g_cursor_visible = 0;
    g_cursor_drawn = CURSOR_SHAPE_ARROW;
    g_cursor_cur = CURSOR_SHAPE_ARROW;
}

void cursor_invalidate(void)
{
    g_cursor_visible = 0;
}

void cursor_paint(uint32_t cx, uint32_t cy, int erase)
{
    if (erase)
    {
        if (!g_cursor_visible)
            return;
        restore_at(g_cursor_px, g_cursor_py, g_cursor_drawn);
        g_cursor_visible = 0;
        g_dirty = 1;
        return;
    }
    if (g_cursor_visible)
    {
        if (cx == g_cursor_px && cy == g_cursor_py &&
            g_cursor_cur == g_cursor_drawn)
            return;
        restore_at(g_cursor_px, g_cursor_py, g_cursor_drawn);
    }
    draw_at(cx, cy, g_cursor_cur);
    g_cursor_px = cx;
    g_cursor_py = cy;
    g_cursor_drawn = g_cursor_cur;
    g_cursor_visible = 1;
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

static int cursor_pick(void)
{
    struct win *w;

    if (g_resizewin != NULL)
        return resize_shape(g_resize_mode);
    if (g_dragwin != NULL)
        return CURSOR_SHAPE_MOVE;
    w = hit_top(g_cx, g_cy);
    if (w != NULL)
    {
        int hit = frame_hit(w, g_cx, g_cy);

        if (hit == FRAME_HIT_CAPTION)
            return CURSOR_SHAPE_HAND;
        if (hit == FRAME_HIT_CLIENT)
        {
            /* 客户区形状由客户端按自身控件命中上报；未上报时用普通箭头，
             * 避免文件列表等全被当作文本区显示 I 型光标 */
            if (w->cursor_hint < COMP_CURSOR_COUNT)
                return (int)w->cursor_hint;
            return CURSOR_SHAPE_ARROW;
        }
        if (FRAME_HIT_IS_RESIZE(hit) && !w->maximized)
            return resize_shape(hit);
        return CURSOR_SHAPE_ARROW;
    }
    if (in_settings_btn(g_cx, g_cy))
        return CURSOR_SHAPE_HAND;
    if (winbtn_at(g_cx, g_cy) >= 0)
        return CURSOR_SHAPE_HAND;
    return CURSOR_SHAPE_ARROW;
}

void cursor_update(void)
{
    int s = cursor_pick();

    if (s == g_cursor_cur)
        return;
    cursor_paint(g_cx, g_cy, 1);
    g_cursor_cur = s;
    cursor_paint(g_cx, g_cy, 0);
}
