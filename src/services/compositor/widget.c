#include "comp.h"
#include "widget.h"

/* 全局按钮组件实现：全部用整数运算画“圆�?+ 描边 + 高光”的扁平按钮�? * 颜色不做 alpha 混合（帧缓冲�?XRGB），明暗一律按百分比调色�?*/

/* 按百分比提亮/压暗（pct �?提亮，负=压暗�?*/
static uint32_t shade(uint32_t c, int pct)
{
    int r = (int)((c >> 16) & 0xFFu);
    int g = (int)((c >> 8) & 0xFFu);
    int b = (int)(c & 0xFFu);

    r += r * pct / 100;
    g += g * pct / 100;
    b += b * pct / 100;
    if (r < 0)
        r = 0;
    if (r > 255)
        r = 255;
    if (g < 0)
        g = 0;
    if (g > 255)
        g = 255;
    if (b < 0)
        b = 0;
    if (b > 255)
        b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* 圆角矩形填充：上�?rad 行按 45° 削角（整数、无浮点�?*/
static void bevel_fill(const comp_rect_t *r, uint32_t rad, uint32_t color,
                       const comp_rect_t *clip)
{
    uint32_t j;

    for (j = 0; j < r->h; j++)
    {
        uint32_t ins = 0;

        if (rad > 0)
        {
            if (j < rad)
                ins = rad - j;
            else if (j >= r->h - rad)
                ins = rad - (r->h - 1 - j);
        }
        if (r->w <= 2 * ins)
            continue;
        comp_fill_clip(r->x + ins, r->y + j, r->w - 2 * ins, 1, color, clip);
    }
}

/* 画按钮底：描�?+ 面色 + 内高�?内阴�?*/
static void paint_face(const comp_rect_t *r, uint32_t face, int pressed,
                       const comp_rect_t *clip)
{
    uint32_t rad = 3 * g_scale;
    uint32_t border;
    comp_rect_t inner;
    uint32_t x0;
    uint32_t x1;
    uint32_t y0;
    uint32_t y1;

    if (r->w < 4 || r->h < 4)
    {
        comp_fill_clip(r->x, r->y, r->w, r->h, face, clip);
        return;
    }
    if (rad * 2 >= r->w || rad * 2 >= r->h)
        rad = (r->w < r->h ? r->w : r->h) / 4;
    border = pressed ? shade(face, -32) : shade(face, 24);
    bevel_fill(r, rad, border, clip);
    inner.x = r->x + 1;
    inner.y = r->y + 1;
    inner.w = r->w - 2;
    inner.h = r->h - 2;
    bevel_fill(&inner, rad > 1 ? rad - 1 : 0, face, clip);

    /* 1px 内高光（�?左）与内阴影（下/右）：按下时互换，形成凹陷感 */
    if (inner.w <= 2 * rad + 2 || inner.h <= 2 * rad + 2)
        return;
    x0 = inner.x + rad;
    x1 = inner.x + inner.w - rad;
    y0 = inner.y + rad;
    y1 = inner.y + inner.h - rad;
    comp_fill_clip(x0, inner.y, x1 - x0, 1,
                   pressed ? shade(face, -22) : shade(face, 24), clip);
    comp_fill_clip(inner.x, y0, 1, y1 - y0,
                   pressed ? shade(face, -22) : shade(face, 24), clip);
    comp_fill_clip(x0, inner.y + inner.h - 1, x1 - x0, 1,
                   pressed ? shade(face, 24) : shade(face, -22), clip);
    comp_fill_clip(inner.x + inner.w - 1, y0, 1, y1 - y0,
                   pressed ? shade(face, 24) : shade(face, -22), clip);
}

static void icon_close(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                       uint32_t color, const comp_rect_t *clip)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        uint32_t px;

        comp_fill_clip(x + i, y + i, t, 1, color, clip);
        px = x + n - t - i;
        if (i > n - t)
            px = x;
        comp_fill_clip(px, y + i, t, 1, color, clip);
    }
}

static void icon_min(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color, const comp_rect_t *clip)
{
    comp_fill_clip(x, y + n / 2 - t / 2, n, t, color, clip);
}

static void icon_max(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color, const comp_rect_t *clip)
{
    comp_fill_clip(x, y, n, t, color, clip);
    comp_fill_clip(x, y + n - t, n, t, color, clip);
    comp_fill_clip(x, y, t, n, color, clip);
    comp_fill_clip(x + n - t, y, t, n, color, clip);
}

/* 还原图标：后框右上、前框左下；前框先填面色遮住后框重叠部分 */
static void icon_restore(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                         uint32_t color, uint32_t face,
                         const comp_rect_t *clip)
{
    uint32_t d = 2 * g_scale;
    uint32_t m;

    if (d * 2 >= n)
        d = n / 4;
    m = n - d;
    icon_max(x + d, y, m, t, color, clip);
    comp_fill_clip(x, y + d, m, m, face, clip);
    icon_max(x, y + d, m, t, color, clip);
}

static void paint_label(const button_t *b, uint32_t bg,
                        const comp_rect_t *clip)
{
    uint32_t pad = 6 * g_scale;
    uint32_t cw = COMP_FONT_W * g_scale;
    uint32_t ch = COMP_FONT_H * g_scale;
    uint32_t maxch;
    uint32_t x;
    uint32_t y;
    uint32_t i;

    if (b->label == NULL || cw == 0 || ch == 0)
        return;
    maxch = b->r.w > 2 * pad ? (b->r.w - 2 * pad) / cw : 0;
    x = b->r.x + pad;
    y = b->r.y + (b->r.h > ch ? (b->r.h - ch) / 2 : 0);
    for (i = 0; i < maxch && b->label[i] != '\0'; i++)
        comp_glyph_clip(x + i * cw, y, b->label[i], b->fg, bg, clip);
}

void btn_init(button_t *b, const comp_rect_t *r, uint8_t icon,
              const char *label, uint8_t style)
{
    b->r = *r;
    b->label = label;
    b->base = 0x00383840u;
    b->fg = COMP_FG_RGB;
    b->icon = icon;
    b->style = style;
    b->state = BTN_STATE_IDLE;
    b->danger = 0;
    b->muted = 0;
}

void btn_set_state(button_t *b, int hover, int pressed, int disabled)
{
    if (disabled)
        b->state = BTN_STATE_DISABLED;
    else if (pressed)
        b->state = BTN_STATE_PRESSED;
    else if (hover)
        b->state = BTN_STATE_HOVER;
    else
        b->state = BTN_STATE_IDLE;
}

void btn_paint(const button_t *b)
{
    comp_rect_t clip;
    uint32_t face;
    uint32_t n;
    uint32_t t;
    uint32_t ix;
    uint32_t iy;
    int pressed;

    if (b->r.w == 0 || b->r.h == 0)
        return;
    clip.x = 0;
    clip.y = 0;
    clip.w = g_width;
    clip.h = g_height;

    pressed = (b->state == BTN_STATE_PRESSED);
    face = b->base;
    if (b->muted)
        face = shade(face, -10);
    if (b->style == BTN_STYLE_CAPTION)
    {
        if (b->state == BTN_STATE_IDLE)
            face = 0; /* 常态透明：只留图标，悬停才浮出按钮面 */
        else if (b->danger)
            face = pressed ? 0x00B00E1Bu : 0x00E81123u;
        else
            face = shade(b->base, pressed ? -22 : 20);
    }
    else
    {
        if (b->state == BTN_STATE_HOVER)
            face = shade(face, 18);
        else if (pressed)
            face = shade(face, -18);
        else if (b->state == BTN_STATE_DISABLED)
            face = shade(face, -8);
    }
    if (face != 0)
        paint_face(&b->r, face, pressed, &clip);

    n = 10 * g_scale;
    if (n + 4 * g_scale > b->r.w)
        n = b->r.w > 4 * g_scale ? b->r.w - 4 * g_scale : b->r.w;
    if (n + 4 * g_scale > b->r.h)
        n = b->r.h > 4 * g_scale ? b->r.h - 4 * g_scale : b->r.h;
    t = g_scale < 1 ? 1 : g_scale;
    if (t * 4 > n)
        t = n / 4 > 0 ? n / 4 : 1;
    ix = b->r.x + (b->r.w > n ? (b->r.w - n) / 2 : 0);
    iy = b->r.y + (b->r.h > n ? (b->r.h - n) / 2 : 0);
    if (pressed)
        iy += g_scale;

    if (b->icon == BTN_ICON_TEXT)
    {
        paint_label(b, face != 0 ? face : b->base, &clip);
        return;
    }
    if (n < 4)
        return;
    switch (b->icon)
    {
    case BTN_ICON_CLOSE:
        icon_close(ix, iy, n, t, b->fg, &clip);
        break;
    case BTN_ICON_MIN:
        icon_min(ix, iy, n, t, b->fg, &clip);
        break;
    case BTN_ICON_MAX:
        icon_max(ix, iy, n, t, b->fg, &clip);
        break;
    case BTN_ICON_RESTORE:
        icon_restore(ix, iy, n, t, b->fg, face != 0 ? face : b->base, &clip);
        break;
    default:
        break;
    }
}

int btn_hit(const button_t *b, uint32_t x, uint32_t y)
{
    if (b->r.w == 0 || b->r.h == 0)
        return 0;
    return x >= b->r.x && x < b->r.x + b->r.w && y >= b->r.y &&
           y < b->r.y + b->r.h;
}
