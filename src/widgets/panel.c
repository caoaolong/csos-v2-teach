#include <stddef.h>
#include <widgets/panel.h>
#include <cwidget.h>


void cw_panel_init(cw_panel_t *p, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, uint32_t cell)
{
    if (p == NULL)
        return;
    p->x = x;
    p->y = y;
    p->w = w;
    p->h = h;
    p->base = 0;
    p->border = 0;
    p->hi = 0;
    p->surround = 0;
    p->round = CW_PANEL_SQUARE;
    p->cell = cell < 8 ? 8 : cell;
}

void cw_panel_paint(const cw_panel_t *p)
{
    uint32_t rad;
    uint32_t s;

    if (p == NULL || p->w < 2 || p->h < 2)
        return;
    s = p->cell / 8;
    if (s < 1)
        s = 1;
    rad = p->round == CW_PANEL_ROUND ? 2 * s : 0;

    cw_fill(p->x, p->y, p->w, p->h, p->base);
    if (rad != 0 && p->surround != p->base)
    {
        uint32_t k = rad / 2;

        if (k == 0)
            k = 1;
        cw_fill(p->x, p->y, k, k, p->surround);
        cw_fill(p->x + k, p->y, k, 1, p->surround);
        cw_fill(p->x, p->y + k, 1, k, p->surround);
        cw_fill(p->x + p->w - k, p->y, k, k, p->surround);
        cw_fill(p->x + p->w - 2 * k, p->y, k, 1, p->surround);
        cw_fill(p->x + p->w - 1, p->y + k, 1, k, p->surround);
        cw_fill(p->x, p->y + p->h - k, k, k, p->surround);
        cw_fill(p->x + k, p->y + p->h - 1, k, 1, p->surround);
        cw_fill(p->x, p->y + p->h - 2 * k, 1, k, p->surround);
        cw_fill(p->x + p->w - k, p->y + p->h - k, k, k, p->surround);
        cw_fill(p->x + p->w - 2 * k, p->y + p->h - 1, k, 1, p->surround);
        cw_fill(p->x + p->w - 1, p->y + p->h - 2 * k, 1, k, p->surround);
    }
    if (p->border != 0)
    {
        uint32_t b = s;

        cw_fill(p->x, p->y, p->w, b, p->border);
        cw_fill(p->x, p->y + p->h - b, p->w, b, p->border);
        cw_fill(p->x, p->y + b, b, p->h - 2 * b, p->border);
        cw_fill(p->x + p->w - b, p->y + b, b, p->h - 2 * b, p->border);
    }
    if (p->hi != 0)
        cw_fill(p->x + rad, p->y + (p->border != 0 ? s : 0),
                p->w - 2 * rad, s, p->hi);
}
