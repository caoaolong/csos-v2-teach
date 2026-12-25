#include <stddef.h>
#include <widgets/button.h>
#include <widgets/utf8.h>
#include <cwidget.h>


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

static uint32_t isqrt_u32(uint32_t v)
{
    uint32_t lo = 0;
    uint32_t hi = v < 65535u ? v : 65535u;

    while (lo < hi)
    {
        uint32_t mid = lo + (hi - lo + 1u) / 2u;

        if (mid <= v / mid)
            lo = mid;
        else
            hi = mid - 1u;
    }
    return lo;
}

/* 仅使用 cw_fill 绘制圆角矩形：逐行向内收缩两侧 */
static void fill_round(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                       uint32_t r, uint32_t color)
{
    uint32_t row;

    if (w == 0 || h == 0 || color == 0)
        return;
    if (r == 0 || r * 2u > w || r * 2u > h)
    {
        cw_fill(x, y, w, h, color);
        return;
    }
    for (row = 0; row < h; row++)
    {
        uint32_t dy = 0;
        uint32_t inset = 0;
        uint32_t span;

        if (row < r)
            dy = r - row - 1u;
        else if (row >= h - r)
            dy = row - (h - r);
        if (dy != 0)
        {
            uint32_t dx = isqrt_u32(r * r - dy * dy);

            inset = r - dx;
        }
        if (inset * 2u >= w)
            continue;
        span = w - 2u * inset;
        cw_fill(x + inset, y + row, span, 1, color);
    }
}

static void paint_label(const cw_button_t *b, uint32_t fg)
{
    uint32_t pad;
    uint32_t maxcells;
    uint32_t tw;
    uint32_t tx;
    uint32_t ty;
    unsigned long n;

    if (b->label == NULL || b->label[0] == '\0' || b->cell_w == 0)
        return;
    pad = 6u * (b->scale ? b->scale : 1u);
    maxcells = b->w > 2u * pad ? (b->w - 2u * pad) / b->cell_w : 0;
    if (maxcells == 0)
        return;
    n = cw_strlen(b->label);
    n = cw_fit_bytes(b->label, n, maxcells);
    if (n == 0)
        return;
    tw = cw_disp_cells(b->label, n) * b->cell_w;
    if (b->align == CW_BTN_ALIGN_LEFT)
        tx = b->x + pad;
    else
        tx = b->x + (b->w > tw ? (b->w - tw) / 2u : 0u);
    ty = b->y + (b->h > b->cell_h ? (b->h - b->cell_h) / 2u : 0u);
    cw_text(tx, ty, fg, b->label, n);
}

static void icon_close(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                       uint32_t color)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        uint32_t px;

        cw_fill(x + i, y + i, t, 1, color);
        px = x + n - t - i;
        if (i > n - t)
            px = x;
        cw_fill(px, y + i, t, 1, color);
    }
}

static void icon_min(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color)
{
    cw_fill(x, y + n / 2u - t / 2u, n, t, color);
}

static void icon_max(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color)
{
    cw_fill(x, y, n, t, color);
    cw_fill(x, y + n - t, n, t, color);
    cw_fill(x, y, t, n, color);
    cw_fill(x + n - t, y, t, n, color);
}

static void icon_restore(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                         uint32_t color, uint32_t face, uint32_t scale)
{
    uint32_t d = 2u * scale;
    uint32_t m;

    if (d * 2u >= n)
        d = n / 4u;
    m = n - d;
    icon_max(x + d, y, m, t, color);
    if (face != 0)
        cw_fill(x, y + d, m, m, face);
    icon_max(x, y + d, m, t, color);
}

static void icon_gear(uint32_t x, uint32_t y, uint32_t fg, uint32_t s)
{
    cw_fill(x, y + 2u * s, 12u * s, 2u * s, fg);
    cw_fill(x, y + 8u * s, 12u * s, 2u * s, fg);
    cw_fill(x, y + 2u * s, 2u * s, 8u * s, fg);
    cw_fill(x + 10u * s, y + 2u * s, 2u * s, 8u * s, fg);
    cw_fill(x + 5u * s, y, 2u * s, 2u * s, fg);
    cw_fill(x + 5u * s, y + 10u * s, 2u * s, 2u * s, fg);
    cw_fill(x, y + 5u * s, 2u * s, 2u * s, fg);
    cw_fill(x + 10u * s, y + 5u * s, 2u * s, 2u * s, fg);
    cw_fill(x + 5u * s, y + 5u * s, 2u * s, 2u * s, fg);
}

void cw_button_init(cw_button_t *b, uint32_t x, uint32_t y, uint32_t w,
                    uint32_t h, const char *label, uint8_t icon,
                    uint8_t cell_w, uint8_t cell_h, uint8_t scale)
{
    if (b == NULL)
        return;
    b->x = x;
    b->y = y;
    b->w = w;
    b->h = h;
    b->label = label;
    b->cell_w = cell_w < 1 ? 1 : cell_w;
    b->cell_h = cell_h < 1 ? 1 : cell_h;
    b->scale = scale < 1 ? 1 : scale;
    b->radius = 4u * b->scale;
    b->icon = icon;
    b->state = CW_BTN_STATE_IDLE;
    b->align = CW_BTN_ALIGN_CENTER;
    b->muted = 0;
    b->base = 0x002C2C2Cu;
    b->base_hover = shade(b->base, 12);
    b->base_pressed = shade(b->base, -16);
    b->base_disabled = shade(b->base, -10);
    b->fg = 0x00F3F3F3u;
    b->fg_hover = b->fg;
    b->fg_pressed = b->fg;
    b->fg_disabled = 0x00A0A0A0u;
}

void cw_button_set_state(cw_button_t *b, bool hover, bool pressed,
                         bool disabled)
{
    if (b == NULL)
        return;
    if (disabled)
        b->state = CW_BTN_STATE_DISABLED;
    else if (pressed)
        b->state = CW_BTN_STATE_PRESSED;
    else if (hover)
        b->state = CW_BTN_STATE_HOVER;
    else
        b->state = CW_BTN_STATE_IDLE;
}

void cw_button_paint(const cw_button_t *b)
{
    uint32_t face;
    uint32_t fg;
    uint32_t scale;
    uint32_t n;
    uint32_t t;
    uint32_t ix;
    uint32_t iy;

    if (b == NULL || b->w == 0 || b->h == 0)
        return;
    scale = b->scale ? b->scale : 1u;
    if (b->state == CW_BTN_STATE_DISABLED)
    {
        face = b->base_disabled;
        fg = b->fg_disabled;
    }
    else if (b->muted)
    {
        face = b->base != 0 ? shade(b->base, -10) : 0;
        fg = b->fg_disabled;
    }
    else if (b->state == CW_BTN_STATE_PRESSED)
    {
        face = b->base_pressed;
        fg = b->fg_pressed;
    }
    else if (b->state == CW_BTN_STATE_HOVER)
    {
        face = b->base_hover;
        fg = b->fg_hover;
    }
    else
    {
        face = b->base;
        fg = b->fg;
    }

    if (face != 0)
        fill_round(b->x, b->y, b->w, b->h, b->radius, face);

    if (b->icon == CW_BTN_ICON_TEXT)
    {
        paint_label(b, fg);
        return;
    }
    if (b->icon == CW_BTN_ICON_NONE)
        return;

    if (b->icon == CW_BTN_ICON_GEAR)
    {
        uint32_t gx = b->x + (b->w > 12u * scale ? (b->w - 12u * scale) / 2u : 0u);
        uint32_t gy = b->y + (b->h > 12u * scale ? (b->h - 12u * scale) / 2u : 0u);

        icon_gear(gx, gy, fg, scale);
        return;
    }

    n = 10u * scale;
    if (n + 4u * scale > b->w)
        n = b->w > 4u * scale ? b->w - 4u * scale : b->w;
    if (n + 4u * scale > b->h)
        n = b->h > 4u * scale ? b->h - 4u * scale : b->h;
    t = scale;
    if (t * 4u > n)
        t = n / 4u > 0 ? n / 4u : 1u;
    ix = b->x + (b->w > n ? (b->w - n) / 2u : 0u);
    iy = b->y + (b->h > n ? (b->h - n) / 2u : 0u);
    if (n < 4u)
        return;
    switch (b->icon)
    {
    case CW_BTN_ICON_CLOSE:
        icon_close(ix, iy, n, t, fg);
        break;
    case CW_BTN_ICON_MIN:
        icon_min(ix, iy, n, t, fg);
        break;
    case CW_BTN_ICON_MAX:
        icon_max(ix, iy, n, t, fg);
        break;
    case CW_BTN_ICON_RESTORE:
        icon_restore(ix, iy, n, t, fg, face, scale);
        break;
    default:
        break;
    }
}

int cw_button_hit(const cw_button_t *b, uint32_t px, uint32_t py)
{
    if (b == NULL || b->w == 0 || b->h == 0)
        return 0;
    return px >= b->x && px < b->x + b->w && py >= b->y &&
           py < b->y + b->h;
}
