#include "comp.h"
#include "frame.h"
#include "i18n.h"

uint32_t frame_radius(const cs_window_t *w)
{
    uint32_t r;

    if (w == NULL || w->maximized)
        return 0;
    r = COMP_WIN_RADIUS * g_compositor.renderer.scale;
    if (r == 0)
        r = COMP_WIN_RADIUS;
    if (w->frame.w < r * 2u)
        r = w->frame.w / 2u;
    if (w->frame.h < r * 2u)
        r = w->frame.h / 2u;
    if (r > 16u * g_compositor.renderer.scale && g_compositor.renderer.scale >= 1)
        r = 8u * g_compositor.renderer.scale;
    return r;
}

int frame_contains_point(const cs_window_t *w, uint32_t x, uint32_t y)
{
    if (w == NULL || w->frame.w == 0 || w->frame.h == 0)
        return 0;
    return g_compositor.renderer.round_contains(&g_compositor.renderer, w->frame.x, w->frame.y, w->frame.w,
                               w->frame.h, frame_radius(w),
                               COMP_ROUND_ALL, x, y);
}

void frame_caption_rect(cs_window_t *w, int id, comp_rect_t *r)
{
    uint32_t bw = 44u * g_compositor.renderer.scale;
    uint32_t th = g_compositor.renderer.title_h(&g_compositor.renderer);
    uint32_t right;

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (w == NULL || bw == 0 || th == 0)
        return;
    if (id != CAP_MIN && id != CAP_MAX && id != CAP_CLOSE)
        return;
    if (w->frame.w < 3u * bw + 2u * (uint32_t)COMP_BORDER)
        return;
    right = w->frame.x + w->frame.w - COMP_BORDER;
    if (id == CAP_CLOSE)
        r->x = right - bw;
    else if (id == CAP_MAX)
        r->x = right - 2u * bw;
    else
        r->x = right - 3u * bw;
    r->y = w->frame.y + COMP_BORDER;
    r->w = bw;
    r->h = th;
}

void frame_caption_button(cs_window_t *w, int id, cw_button_t *b)
{
    comp_rect_t r;
    uint8_t icon;
    uint32_t s = g_compositor.renderer.scale < 1 ? 1 : g_compositor.renderer.scale;

    frame_caption_rect(w, id, &r);
    if (id == CAP_MIN)
        icon = CW_BTN_ICON_MIN;
    else if (id == CAP_MAX)
        icon = w->maximized ? CW_BTN_ICON_RESTORE : CW_BTN_ICON_MAX;
    else
        icon = CW_BTN_ICON_CLOSE;
    cw_button_init(b, r.x, r.y, r.w, r.h, NULL, icon,
                   (uint8_t)(COMP_FONT_W * s), (uint8_t)(COMP_FONT_H * s),
                   (uint8_t)s);
    b->base = 0;
    b->base_hover = id == CAP_CLOSE ? 0x00C42B1Cu : 0x002F2F2Fu;
    b->base_pressed = id == CAP_CLOSE ? 0x00A0121Au : 0x00242424u;
    b->base_disabled = 0;
    b->radius = 0;
    b->fg = w->focused ? COMP_FG_RGB : 0x00A8A8A8u;
    b->fg_hover = id == CAP_CLOSE ? 0x00FFFFFFu : b->fg;
    b->fg_pressed = id == CAP_CLOSE ? 0x00FFFFFFu : b->fg;
    b->fg_disabled = b->fg;
    cw_button_set_state(b, cw_button_hit(b, g_compositor.renderer.cx, g_compositor.renderer.cy),
                        g_compositor.desktop.button_window == w && g_compositor.desktop.button_id == id, 0);
}

/* 检测坐标落在哪个标题栏按钮上 */
int frame_caption_at(cs_window_t *w, uint32_t x, uint32_t y)
{
    int id;

    if (w == NULL || w->minimized)
        return CAP_NONE;
    for (id = CAP_MIN; id <= CAP_CLOSE; id++)
    {
        cw_button_t b;

        frame_caption_button(w, id, &b);
        if (cw_button_hit(&b, x, y))
            return id;
    }
    return CAP_NONE;
}

/* 判断位置是在窗口框架的哪个区域 */
int frame_hit(cs_window_t *w, uint32_t x, uint32_t y)
{
    uint32_t fx;
    uint32_t fy;
    uint32_t fw;
    uint32_t fh;
    uint32_t grab;

    if (w == NULL || w->minimized)
        return FRAME_HIT_NONE;
    fx = w->frame.x;
    fy = w->frame.y;
    fw = w->frame.w;
    fh = w->frame.h;
    if (!frame_contains_point(w, x, y))
        return FRAME_HIT_NONE;
    if (frame_caption_at(w, x, y) >= 0)
        return FRAME_HIT_CAPTION;
    if (!w->maximized)
    {
        grab = 6 * g_compositor.renderer.scale;
        if (grab < 4)
            grab = 4;
        if (fw > grab && fh > grab)
        {
            if (x < fx + grab && y < fy + grab)
                return FRAME_HIT_CORNER_TL;
            if (x >= fx + fw - grab && y < fy + grab)
                return FRAME_HIT_CORNER_TR;
            if (x < fx + grab && y >= fy + fh - grab)
                return FRAME_HIT_CORNER_BL;
            if (x >= fx + fw - grab && y >= fy + fh - grab)
                return FRAME_HIT_CORNER_BR;
        }
        if (fw > 2 * grab)
        {
            if (x < fx + grab)
                return FRAME_HIT_BORDER_L;
            if (x >= fx + fw - grab)
                return FRAME_HIT_BORDER_R;
        }
        if (fh > 2 * grab && y >= fy + fh - grab)
            return FRAME_HIT_BORDER_B;
    }
    if (y < fy + COMP_BORDER + g_compositor.renderer.title_h(&g_compositor.renderer))
        return FRAME_HIT_TITLE;
    return FRAME_HIT_CLIENT;
}

static void paint_caption_body(cs_window_t *w)
{
    uint32_t bg = w->focused ? COMP_TITLE_ACTIVE : COMP_TITLE_IDLE;
    uint32_t border = w->focused ? COMP_WIN_BORDER_ACTIVE
                                 : COMP_WIN_BORDER_IDLE;
    uint32_t text_fg = w->focused ? COMP_FG_RGB : 0x00A8A8A8u;
    uint32_t text_right;
    uint32_t title_total = COMP_BORDER + g_compositor.renderer.title_h(&g_compositor.renderer);
    uint32_t radius = frame_radius(w);
    uint32_t ch = COMP_FONT_H * g_compositor.renderer.scale;
    uint32_t ty;
    comp_rect_t clip;
    comp_rect_t mb;
    const char *title = comp_window_title(w->title);
    uint32_t i;
    cw_button_t b;
    static const int ids[3] = {CAP_MIN, CAP_MAX, CAP_CLOSE};

    clip.x = 0;
    clip.y = 0;
    clip.w = g_compositor.renderer.width;
    clip.h = g_compositor.renderer.height;
    g_compositor.renderer.fill_round_clip(&g_compositor.renderer, w->frame.x, w->frame.y, w->frame.w, title_total,
                         radius, COMP_ROUND_TOP, border, &clip);
    if (w->frame.w > 2 && title_total > 2)
        g_compositor.renderer.fill_round_clip(&g_compositor.renderer, w->frame.x + 1, w->frame.y + 1,
                             w->frame.w - 2, title_total - 2,
                             radius > 1 ? radius - 1 : 0,
                             COMP_ROUND_TOP, bg, &clip);

    frame_caption_rect(w, CAP_MIN, &mb);
    text_right = mb.w != 0 ? mb.x - 8 * g_compositor.renderer.scale
                           : w->frame.x + w->frame.w - 8 * g_compositor.renderer.scale;
    ty = w->frame.y + (title_total > ch ? (title_total - ch) / 2u : 0u);
    {
        unsigned long bi = 0;
        uint32_t dx = 0;
        uint32_t base = w->frame.x + 12 * g_compositor.renderer.scale;

        while (bi < 63 && title[bi] != '\0')
        {
            unsigned long left = 63 - bi;
            unsigned long nb = 1;
            uint32_t cw_one;

            /* 单字宽：按首字节 UTF-8 长度，不截断多字节序列 */
            {
                unsigned char b0 = (unsigned char)title[bi];

                if (b0 < 0x80)
                    nb = 1;
                else if ((b0 & 0xE0) == 0xC0)
                    nb = 2;
                else if ((b0 & 0xF0) == 0xE0)
                    nb = 3;
                else if ((b0 & 0xF8) == 0xF0)
                    nb = 4;
                else
                    nb = 1;
                if (nb > left)
                    nb = left;
            }
            cw_one = g_compositor.renderer.text_width(&g_compositor.renderer, title + bi, nb);
            if (base + dx + cw_one > text_right)
                break;
            g_compositor.renderer.text_clip(&g_compositor.renderer, base + dx, ty, title + bi, nb, text_fg, &clip);
            dx += cw_one;
            bi += nb;
        }
    }

    for (i = 0; i < 3; i++)
    {
        frame_caption_button(w, ids[i], &b);
        cw_button_paint(&b);
    }
}

void frame_paint(cs_window_t *w)
{
    uint32_t border;
    uint32_t radius;
    uint32_t y_start;
    uint32_t y_end;
    uint32_t j;
    comp_rect_t clip;

    if (w == NULL || w->minimized)
        return;
    border = w->focused ? COMP_WIN_BORDER_ACTIVE : COMP_WIN_BORDER_IDLE;
    radius = frame_radius(w);
    clip.x = 0;
    clip.y = 0;
    clip.w = g_compositor.renderer.width;
    clip.h = g_compositor.renderer.height;
    paint_caption_body(w);

    y_start = w->frame.y + COMP_BORDER + g_compositor.renderer.title_h(&g_compositor.renderer);
    y_end = w->frame.y + w->frame.h;
    for (j = y_start; j < y_end; j++)
    {
        uint32_t sx0;
        uint32_t sx1;

        if (!g_compositor.renderer.round_span(&g_compositor.renderer, w->frame.x, w->frame.y, w->frame.w,
                             w->frame.h, radius, COMP_ROUND_BOTTOM, j,
                             &sx0, &sx1))
            continue;
        if (j + 1u == y_end)
        {
            g_compositor.renderer.fill_clip(&g_compositor.renderer, sx0, j, sx1 - sx0, 1, border, &clip);
        }
        else
        {
            g_compositor.renderer.fill_clip(&g_compositor.renderer, sx0, j, 1, 1, border, &clip);
            if (sx1 > sx0 + 1u)
                g_compositor.renderer.fill_clip(&g_compositor.renderer, sx1 - 1u, j, 1, 1, border, &clip);
        }
    }
}

void frame_paint_caption(cs_window_t *w)
{
    if (w == NULL || w->minimized)
        return;
    paint_caption_body(w);
}

static void hot_paint(long sig)
{
    if (sig >= 0x1000000L && sig < 0x2000000L)
    {
        unsigned long seq = (unsigned long)((sig - 0x1000000L) / 8);
        int id = (int)((sig - 0x1000000L) % 8);
        cs_window_t *w;

        if (id < CAP_MIN || id > CAP_CLOSE)
            return;
        w = g_compositor.desktop.by_sequence(&g_compositor.desktop, seq);
        if (w != NULL)
            frame_paint_caption(w);
    }
    else if (sig >= 0x2000000L)
        g_compositor.taskbar.repaint(&g_compositor.taskbar);
}

void frame_hot_repaint(long old_sig, long new_sig)
{
    if (old_sig != 0)
        hot_paint(old_sig);
    if (new_sig != 0 && new_sig != old_sig)
        hot_paint(new_sig);
}

long frame_hot_sig(void)
{
    cs_window_t *hw = g_compositor.desktop.hit_test(&g_compositor.desktop, g_compositor.renderer.cx, g_compositor.renderer.cy);
    int id;
    int zi;

    if (hw != NULL)
    {
        id = frame_caption_at(hw, g_compositor.renderer.cx, g_compositor.renderer.cy);
        if (id >= 0)
            return 0x1000000L + (long)hw->seq * 8 + id;
    }
    zi = g_compositor.taskbar.win_at(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy);
    if (zi >= 0)
        return 0x3000000L + zi;
    if (g_compositor.taskbar.start_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
        return 0x4000000L;
    if (g_compositor.taskbar.ime_hit(&g_compositor.taskbar, g_compositor.renderer.cx, g_compositor.renderer.cy))
        return 0x5000000L;
    return 0;
}
