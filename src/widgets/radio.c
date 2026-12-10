#include <stddef.h>
#include <widgets/radio.h>
#include <widgets/utf8.h>
#include <cwidget.h>


/* 整数开方（小半径圆用，逐次逼近即可） */
static uint32_t cw_isqrt(uint32_t v)
{
    uint32_t r = 0;

    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

/* 中点画圆（轮廓），单位坐标，s 为像素放大倍数 */
static void cw_ring_plot(uint32_t cx, uint32_t cy, int dx, int dy,
                         uint32_t s, uint32_t c)
{
    cw_fill(cx + (uint32_t)dx * s, cy + (uint32_t)dy * s, s, s, c);
    cw_fill(cx - (uint32_t)dx * s, cy + (uint32_t)dy * s, s, s, c);
    cw_fill(cx + (uint32_t)dx * s, cy - (uint32_t)dy * s, s, s, c);
    cw_fill(cx - (uint32_t)dx * s, cy - (uint32_t)dy * s, s, s, c);
    cw_fill(cx + (uint32_t)dy * s, cy + (uint32_t)dx * s, s, s, c);
    cw_fill(cx - (uint32_t)dy * s, cy + (uint32_t)dx * s, s, s, c);
    cw_fill(cx + (uint32_t)dy * s, cy - (uint32_t)dx * s, s, s, c);
    cw_fill(cx - (uint32_t)dy * s, cy - (uint32_t)dx * s, s, s, c);
}

static void cw_ring(uint32_t cx, uint32_t cy, uint32_t r, uint32_t s,
                    uint32_t c)
{
    int x = (int)r;
    int y = 0;
    int err = 1 - x;

    if (r == 0)
    {
        cw_fill(cx, cy, s, s, c);
        return;
    }
    while (x >= y)
    {
        cw_ring_plot(cx, cy, x, y, s, c);
        y++;
        if (err < 0)
        {
            err += 2 * y + 1;
        }
        else
        {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* 实心圆盘（设备像素坐标） */
static void cw_disc(uint32_t cx, uint32_t cy, uint32_t r, uint32_t c)
{
    int j;

    if (r == 0)
    {
        cw_fill(cx, cy, 1, 1, c);
        return;
    }
    for (j = -(int)r; j <= (int)r; j++)
    {
        uint32_t hw = cw_isqrt(r * r - (uint32_t)(j * j));

        cw_fill(cx - hw, (uint32_t)((int)cy + j), hw * 2 + 1, 1, c);
    }
}

void cw_radio_init(cw_radio_t *r, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, uint8_t cell_w, uint8_t cell_h)
{
    if (r == NULL)
        return;
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
    r->text = NULL;
    r->checked = 0;
    r->focused = 0;
    r->fg = 0x00E8E8E8u;
    r->ring = 0x00CCCCCCu;
    r->dot = 0x00FFFFFFu;
    r->bg = 0x00000000u;
    r->focus = 0x000078D7u;
    r->cell_w = cell_w < 8 ? 8 : cell_w;
    r->cell_h = cell_h < 16 ? 16 : cell_h;
}

void cw_radio_paint(const cw_radio_t *r)
{
    uint32_t pad;
    uint32_t s;
    uint32_t rad;
    uint32_t cx;
    uint32_t cy;
    uint32_t tx;

    if (r == NULL || r->w == 0 || r->h == 0)
        return;
    pad = r->cell_w / 4;
    if (pad < 2)
        pad = 2;
    s = r->cell_w / 8;
    if (s < 1)
        s = 1;
    rad = r->cell_h / 4;
    if (rad < 3)
        rad = 3;
    cx = r->x + pad + rad * s;
    cy = r->y + (r->h > 2 * rad * s ? (r->h - 2 * rad * s) / 2 : 0) +
         rad * s;
    if (r->focused && r->focus != 0)
    {
        /* 焦点框：1 像素描边 */
        cw_fill(r->x, r->y, r->w, 1, r->focus);
        cw_fill(r->x, r->y + r->h - 1, r->w, 1, r->focus);
        cw_fill(r->x, r->y, 1, r->h, r->focus);
        cw_fill(r->x + r->w - 1, r->y, 1, r->h, r->focus);
    }
    cw_ring(cx, cy, rad, s, r->ring);
    if (r->checked)
    {
        uint32_t dr = rad > 2 ? (rad - 2) * s : s;

        if (dr == 0)
            dr = s;
        cw_disc(cx, cy, dr, r->dot);
    }
    if (r->text != NULL)
    {
        unsigned long n = cw_strlen(r->text);

        tx = cx + rad * s + pad;
        if (tx < r->x + r->w)
        {
            uint32_t maxc = (r->x + r->w - tx) / r->cell_w;

            n = cw_fit_bytes(r->text, n, maxc);
            cw_text(tx, r->y + (r->h > r->cell_h ? (r->h - r->cell_h) / 2 : 0),
                    r->fg, r->text, n);
        }
    }
}

int cw_radio_hit(const cw_radio_t *r, uint32_t px, uint32_t py)
{
    if (r == NULL)
        return 0;
    return px >= r->x && px < r->x + r->w && py >= r->y && py < r->y + r->h;
}
