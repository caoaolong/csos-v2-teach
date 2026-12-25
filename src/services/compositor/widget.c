#include "comp.h"
#include "widget.h"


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

static void paint_flat_face(const comp_rect_t *r, uint32_t radius,
                            uint32_t face, const comp_rect_t *clip)
{
    if (face == 0 || r->w == 0 || r->h == 0)
        return;
    if (radius == 0)
        g_compositor.renderer.fill_clip(&g_compositor.renderer, r->x, r->y, r->w, r->h, face, clip);
    else
        g_compositor.renderer.fill_round_clip(&g_compositor.renderer, r->x, r->y, r->w, r->h, radius,
                             COMP_ROUND_ALL, face, clip);
}

static void icon_close(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                       uint32_t color, const comp_rect_t *clip)
{
    uint32_t i;

    for (i = 0; i < n; i++)
    {
        uint32_t px;

        g_compositor.renderer.fill_clip(&g_compositor.renderer, x + i, y + i, t, 1, color, clip);
        px = x + n - t - i;
        if (i > n - t)
            px = x;
        g_compositor.renderer.fill_clip(&g_compositor.renderer, px, y + i, t, 1, color, clip);
    }
}

static void icon_min(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color, const comp_rect_t *clip)
{
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + n / 2 - t / 2, n, t, color, clip);
}

static void icon_max(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                     uint32_t color, const comp_rect_t *clip)
{
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y, n, t, color, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + n - t, n, t, color, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y, t, n, color, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + n - t, y, t, n, color, clip);
}

static void icon_restore(uint32_t x, uint32_t y, uint32_t n, uint32_t t,
                         uint32_t color, uint32_t face,
                         const comp_rect_t *clip)
{
    uint32_t d = 2 * g_compositor.renderer.scale;
    uint32_t m;

    if (d * 2 >= n)
        d = n / 4;
    m = n - d;
    icon_max(x + d, y, m, t, color, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + d, m, m, face, clip);
    icon_max(x, y + d, m, t, color, clip);
}

static void icon_gear(uint32_t x, uint32_t y, uint32_t fg,
                      const comp_rect_t *clip)
{
    uint32_t s = g_compositor.renderer.scale < 1 ? 1 : g_compositor.renderer.scale;

    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + 2 * s, 12 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + 8 * s, 12 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + 2 * s, 2 * s, 8 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + 10 * s, y + 2 * s, 2 * s, 8 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + 5 * s, y, 2 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + 5 * s, y + 10 * s, 2 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y + 5 * s, 2 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + 10 * s, y + 5 * s, 2 * s, 2 * s, fg, clip);
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x + 5 * s, y + 5 * s, 2 * s, 2 * s, fg, clip);
}

static void paint_label(const cs_button_t *b, const comp_rect_t *clip)
{
    uint32_t pad = 6 * g_compositor.renderer.scale;
    uint32_t cw = COMP_FONT_W * g_compositor.renderer.scale;
    uint32_t ch = COMP_FONT_H * g_compositor.renderer.scale;
    uint32_t maxw;
    uint32_t x;
    uint32_t y;
    unsigned long bi = 0;

    if (b->label == NULL || cw == 0 || ch == 0)
        return;
    maxw = b->r.w > 2 * pad ? b->r.w - 2 * pad : 0;
    x = b->r.x + pad;
    y = b->r.y + (b->r.h > ch ? (b->r.h - ch) / 2 : 0);
    while (maxw > 0 && b->label[bi] != '\0')
    {
        unsigned char b0 = (unsigned char)b->label[bi];
        unsigned long nb = 1;
        uint32_t wone;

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
        wone = g_compositor.renderer.text_width(&g_compositor.renderer, b->label + bi, nb);
        if (wone == 0 || wone > maxw)
            break;
        g_compositor.renderer.text_clip(&g_compositor.renderer, x, y, b->label + bi, nb, b->fg, clip);
        x += wone;
        maxw -= wone;
        bi += nb;
    }
}

static void button_init_impl(cs_button_t *b, const comp_rect_t *r,
                             uint8_t icon, const char *label, uint8_t style)
{
    b->r = *r;
    b->label = label;
    b->base = 0x002C2C2Cu;
    b->fg = COMP_FG_RGB;
    b->icon = icon;
    b->style = style;
    b->state = BTN_STATE_IDLE;
    b->danger = 0;
    b->muted = 0;
}

static void button_set_state_impl(cs_button_t *b, int hover, int pressed,
                                  int disabled)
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

static void button_paint_impl(const cs_button_t *b)
{
    comp_rect_t clip;
    uint32_t face;
    uint32_t radius;
    uint32_t icon_fg;
    uint32_t n;
    uint32_t t;
    uint32_t ix;
    uint32_t iy;
    int pressed;

    if (b->r.w == 0 || b->r.h == 0)
        return;
    clip.x = 0;
    clip.y = 0;
    clip.w = g_compositor.renderer.width;
    clip.h = g_compositor.renderer.height;

    pressed = (b->state == BTN_STATE_PRESSED);
    face = b->base;
    radius = 4u * g_compositor.renderer.scale;
    if (b->muted)
        face = shade(face, -10);
    if (b->style == BTN_STYLE_CAPTION)
    {
        radius = 0;
        if (b->state == BTN_STATE_IDLE)
            face = 0;
        else if (b->danger)
            face = pressed ? 0x00A0121Au : 0x00C42B1Cu;
        else
            face = pressed ? 0x00242424u : 0x002F2F2Fu;
    }
    else if (b->style == BTN_STYLE_SETTINGS)
    {
        radius = 5u * g_compositor.renderer.scale;
        if (b->state == BTN_STATE_IDLE)
            face = 0;
        else if (b->state == BTN_STATE_HOVER)
            face = 0x00353535u;
        else if (pressed)
            face = 0x00212121u;
        else if (b->state == BTN_STATE_DISABLED)
            face = 0;
    }
    else
    {
        if (b->style != BTN_STYLE_CAPTION)
            radius = 5u * g_compositor.renderer.scale;
        if (b->state == BTN_STATE_HOVER)
            face = shade(face, 12);
        else if (pressed)
            face = shade(face, -16);
        else if (b->state == BTN_STATE_DISABLED)
            face = shade(face, -10);
    }
    paint_flat_face(&b->r, radius, face, &clip);

    icon_fg = b->fg;
    if (b->danger && (b->state == BTN_STATE_HOVER || pressed))
        icon_fg = 0x00FFFFFFu;
    if (b->icon == BTN_ICON_GEAR)
    {
        uint32_t s = g_compositor.renderer.scale < 1 ? 1 : g_compositor.renderer.scale;
        uint32_t gx = b->r.x + (b->r.w > 12 * s ? (b->r.w - 12 * s) / 2 : 0);
        uint32_t gy = b->r.y + (b->r.h > 12 * s ? (b->r.h - 12 * s) / 2 : 0);

        icon_gear(gx, gy, icon_fg, &clip);
        return;
    }

    n = 10 * g_compositor.renderer.scale;
    if (n + 4 * g_compositor.renderer.scale > b->r.w)
        n = b->r.w > 4 * g_compositor.renderer.scale ? b->r.w - 4 * g_compositor.renderer.scale : b->r.w;
    if (n + 4 * g_compositor.renderer.scale > b->r.h)
        n = b->r.h > 4 * g_compositor.renderer.scale ? b->r.h - 4 * g_compositor.renderer.scale : b->r.h;
    t = g_compositor.renderer.scale < 1 ? 1 : g_compositor.renderer.scale;
    if (t * 4 > n)
        t = n / 4 > 0 ? n / 4 : 1;
    ix = b->r.x + (b->r.w > n ? (b->r.w - n) / 2 : 0);
    iy = b->r.y + (b->r.h > n ? (b->r.h - n) / 2 : 0);
    if (b->icon == BTN_ICON_TEXT)
    {
        paint_label(b, &clip);
        return;
    }
    if (n < 4)
        return;
    switch (b->icon)
    {
    case BTN_ICON_CLOSE:
        icon_close(ix, iy, n, t, icon_fg, &clip);
        break;
    case BTN_ICON_MIN:
        icon_min(ix, iy, n, t, icon_fg, &clip);
        break;
    case BTN_ICON_MAX:
        icon_max(ix, iy, n, t, icon_fg, &clip);
        break;
    case BTN_ICON_RESTORE:
        icon_restore(ix, iy, n, t, icon_fg, face != 0 ? face : b->base, &clip);
        break;
    default:
        break;
    }
}

static int button_hit_impl(const cs_button_t *b, uint32_t x, uint32_t y)
{
    if (b->r.w == 0 || b->r.h == 0)
        return 0;
    return x >= b->r.x && x < b->r.x + b->r.w && y >= b->r.y &&
           y < b->r.y + b->r.h;
}

void cs_button_init(cs_button_t *self, const comp_rect_t *r, uint8_t icon,
                    const char *label, uint8_t style)
{
    self->init = button_init_impl;
    self->set_state = button_set_state_impl;
    self->paint = button_paint_impl;
    self->hit = button_hit_impl;
    button_init_impl(self, r, icon, label, style);
}
