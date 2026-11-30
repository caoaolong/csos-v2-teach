#include "comp.h"
#include "frame.h"

/* 窗框组件：标题栏 + 右上角三按钮（最小化/最大化/关闭）。
 * 按钮的视觉与命中都交给 widget.c，这里只负责“摆在哪、代表什么动作”。 */

/* 标题栏按钮边长：标题栏高减去上下各 4*scale 的边距 */
static uint32_t cap_side(void)
{
    uint32_t th = title_h();
    uint32_t side = th > 8 * g_scale ? th - 8 * g_scale : th;

    if (side > 20 * g_scale)
        side = 20 * g_scale;
    return side;
}

void frame_caption_rect(struct win *w, int id, comp_rect_t *r)
{
    uint32_t side = cap_side();
    uint32_t gap = 2 * g_scale;
    uint32_t m = 4 * g_scale;
    uint32_t need;
    uint32_t x;
    uint32_t y;

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (w == NULL || side == 0)
        return;
    /* 三钮 + 间距 + 右/上边距必须放得下，否则整组隐藏 */
    need = 3 * side + 2 * gap + m + COMP_BORDER;
    if (w->frame.w < need || w->frame.h < side + 2 * m + 2 * COMP_BORDER)
        return;
    x = w->frame.x + w->frame.w - COMP_BORDER - m - side; /* 关闭钮在最右 */
    if (id == CAP_MAX)
        x -= side + gap;
    else if (id == CAP_MIN)
        x -= 2 * (side + gap);
    else if (id != CAP_CLOSE)
        return;
    y = w->frame.y + COMP_BORDER + m;
    r->x = x;
    r->y = y;
    r->w = side;
    r->h = side;
}

void frame_caption_button(struct win *w, int id, button_t *b)
{
    comp_rect_t r;
    uint8_t icon;

    frame_caption_rect(w, id, &r);
    if (id == CAP_MIN)
        icon = BTN_ICON_MIN;
    else if (id == CAP_MAX)
        icon = w->maximized ? BTN_ICON_RESTORE : BTN_ICON_MAX;
    else
        icon = BTN_ICON_CLOSE;
    btn_init(b, &r, icon, NULL, BTN_STYLE_CAPTION);
    b->base = w->focused ? COMP_TITLE_ACTIVE : COMP_TITLE_IDLE;
    b->fg = w->focused ? COMP_FG_RGB : 0x00D0D0D0u;
    b->danger = (id == CAP_CLOSE) ? 1 : 0;
    btn_set_state(b, btn_hit(b, g_cx, g_cy),
                  g_btnwin == w && g_btnid == id, 0);
}

int frame_caption_at(struct win *w, uint32_t x, uint32_t y)
{
    int id;

    if (w == NULL || w->minimized)
        return CAP_NONE;
    for (id = CAP_MIN; id <= CAP_CLOSE; id++)
    {
        button_t b;

        frame_caption_button(w, id, &b);
        if (btn_hit(&b, x, y))
            return id;
    }
    return CAP_NONE;
}

int frame_hit(struct win *w, uint32_t x, uint32_t y)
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
    if (x < fx || x >= fx + fw || y < fy || y >= fy + fh)
        return FRAME_HIT_NONE;
    if (frame_caption_at(w, x, y) >= 0)
        return FRAME_HIT_CAPTION;
    if (!w->maximized)
    {
        /* 边角优先于边，边优先于标题栏/客户区 */
        grab = 6 * g_scale;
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
        /* 顶边归标题栏：拖拽移动 */
    }
    if (y < fy + COMP_BORDER + title_h())
        return FRAME_HIT_TITLE;
    return FRAME_HIT_CLIENT;
}

/* 标题栏内容：顶边 + 底色 + 标题文本 + 三按钮（调用方已藏光标） */
static void paint_caption_body(struct win *w)
{
    uint32_t color = w->focused ? COMP_TITLE_ACTIVE : COMP_TITLE_IDLE;
    uint32_t text_right;
    comp_rect_t clip;
    comp_rect_t mb;
    uint32_t i;
    button_t b;
    static const int ids[3] = {CAP_MIN, CAP_MAX, CAP_CLOSE};

    clip.x = 0;
    clip.y = 0;
    clip.w = g_width;
    clip.h = g_height;
    comp_fill_clip(w->frame.x, w->frame.y, w->frame.w, 1, color, &clip);

    clip.x = w->frame.x;
    clip.y = w->frame.y;
    clip.w = w->frame.w;
    clip.h = w->frame.h;
    if (w->frame.w > 2 && w->frame.h > 2)
        comp_fill_clip(w->frame.x + 1, w->frame.y + 1, w->frame.w - 2,
                       title_h(), color, &clip);

    /* 标题文本：给右侧按钮组留位 */
    frame_caption_rect(w, CAP_MIN, &mb);
    text_right = mb.w != 0 ? mb.x - 4 * g_scale
                           : w->frame.x + w->frame.w - 4 * g_scale;
    for (i = 0; i < 31 && w->title[i] != '\0'; i++)
    {
        uint32_t tx = w->frame.x + 2 + 8 * g_scale +
                      i * COMP_FONT_W * g_scale;

        if (tx + COMP_FONT_W * g_scale > text_right)
            break;
        comp_glyph_clip(tx, w->frame.y + 1 + 6 * g_scale, w->title[i],
                        w->focused ? COMP_FG_RGB : 0x00D0D0D0u, color,
                        &clip);
    }

    /* 三枚标题栏按钮（widget 组件统一画） */
    for (i = 0; i < 3; i++)
    {
        frame_caption_button(w, ids[i], &b);
        btn_paint(&b);
    }
}

void frame_paint(struct win *w)
{
    uint32_t color;
    comp_rect_t clip;

    if (w == NULL || w->minimized)
        return;
    cursor_paint(g_cx, g_cy, 1); /* 边框重画前先藏光标 */
    color = w->focused ? COMP_TITLE_ACTIVE : COMP_TITLE_IDLE;
    clip.x = 0;
    clip.y = 0;
    clip.w = g_width;
    clip.h = g_height;
    /* 左/右/下三边；顶边与标题栏由 paint_caption_body 一起画 */
    comp_fill_clip(w->frame.x, w->frame.y + w->frame.h - 1, w->frame.w, 1,
                   color, &clip);
    comp_fill_clip(w->frame.x, w->frame.y, 1, w->frame.h, color, &clip);
    comp_fill_clip(w->frame.x + w->frame.w - 1, w->frame.y, 1, w->frame.h,
                   color, &clip);
    paint_caption_body(w);
    cursor_paint(g_cx, g_cy, 0);
}

void frame_paint_caption(struct win *w)
{
    if (w == NULL || w->minimized)
        return;
    cursor_paint(g_cx, g_cy, 1);
    paint_caption_body(w);
    cursor_paint(g_cx, g_cy, 0);
}

/* 按签名只重画一个热区（标题栏或任务栏），不重铺桌面/客户区。
 * 标题栏签名里带的是窗口 seq（永不复用），通过 win_by_seq 回找；
 * 窗口已关则找不到，直接跳过。 */
static void hot_paint(long sig)
{
    if (sig >= 0x1000000L && sig < 0x2000000L)
    {
        unsigned long seq = (unsigned long)((sig - 0x1000000L) / 8);
        int id = (int)((sig - 0x1000000L) % 8);
        struct win *w;

        if (id < CAP_MIN || id > CAP_CLOSE)
            return;
        w = win_by_seq(seq);
        if (w != NULL)
            frame_paint_caption(w);
    }
    else if (sig >= 0x2000000L)
        repaint_taskbar();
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
    struct win *hw = hit_top(g_cx, g_cy);
    int id;
    int zi;

    if (hw != NULL)
    {
        id = frame_caption_at(hw, g_cx, g_cy);
        if (id >= 0)
            return 0x1000000L + (long)hw->seq * 8 + id;
    }
    if (in_taskbtn(g_cx, g_cy))
        return 0x2000000L;
    zi = winbtn_at(g_cx, g_cy);
    if (zi >= 0)
        return 0x3000000L + zi;
    return 0;
}
