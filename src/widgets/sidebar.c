#include <stddef.h>
#include <widgets/sidebar.h>
#include <widgets/row.h>
#include <cwidget.h>


void cw_sidebar_init(cw_sidebar_t *sb, uint32_t x, uint32_t y, uint32_t w,
                     uint32_t h, uint32_t side_w, uint8_t cell_w,
                     uint8_t cell_h)
{
    uint32_t div;

    if (sb == NULL)
        return;
    sb->x = x;
    sb->y = y;
    sb->w = w;
    sb->h = h;
    if (side_w > w)
        side_w = w;
    sb->side_w = side_w;
    sb->items = NULL;
    sb->icons = NULL;
    sb->nitems = 0;
    sb->sel = 0;
    sb->hover = -1;
    sb->side_bg = 0x001A1A22u;
    sb->divider = 0x0033333Cu;
    sb->fg = 0x00E8E8E8u;
    sb->fg_sel = 0x00FFFFFFu;
    sb->base_sel = 0x000078D7u;
    sb->base_hover = 0x0033333Cu;
    sb->icon_c1 = 0x00CCCCCCu;
    sb->icon_c2 = 0x00888888u;
    sb->cell_w = cell_w < 8 ? 8 : cell_w;
    sb->cell_h = cell_h < 16 ? 16 : cell_h;
    div = sb->cell_w / 8;
    if (div < 1)
        div = 1;
    sb->pane_x = x + side_w + (w > side_w ? div : 0);
    sb->pane_y = y;
    if (sb->pane_x >= x + w)
    {
        sb->pane_w = 0;
    }
    else
    {
        sb->pane_w = x + w - sb->pane_x;
    }
    sb->pane_h = h;
}

void cw_sidebar_paint(const cw_sidebar_t *sb)
{
    uint32_t div;
    unsigned long i;

    if (sb == NULL || sb->w == 0 || sb->h == 0 || sb->side_w == 0)
        return;
    cw_fill(sb->x, sb->y, sb->side_w, sb->h, sb->side_bg);
    div = sb->cell_w / 8;
    if (div < 1)
        div = 1;
    if (sb->side_w + div <= sb->w)
        cw_fill(sb->x + sb->side_w, sb->y, div, sb->h, sb->divider);
    for (i = 0; i < sb->nitems; i++)
    {
        cw_row_t r;
        uint32_t ry = sb->y + (uint32_t)i * sb->cell_h;

        if (ry + sb->cell_h > sb->y + sb->h)
            break;
        cw_row_init(&r, sb->x, ry, sb->side_w, sb->cell_h,
                    sb->cell_w, sb->cell_h);
        r.text = sb->items[i];
        r.icon = sb->icons != NULL ? sb->icons[i] : CW_ICON_NONE;
        r.icon_bg = sb->side_bg;
        r.icon_c1 = sb->icon_c1;
        r.icon_c2 = sb->icon_c2;
        r.fg = sb->fg;
        r.fg_sel = sb->fg_sel;
        r.base_sel = sb->base_sel;
        r.base_hover = sb->base_hover;
        r.state = (long)i == sb->sel    ? CW_ROW_SELECTED
                  : (long)i == sb->hover ? CW_ROW_HOVER
                                           : CW_ROW_IDLE;
        cw_row_paint(&r);
    }
}

long cw_sidebar_hit(const cw_sidebar_t *sb, uint32_t px, uint32_t py)
{
    long idx;

    if (sb == NULL)
        return -2;
    if (px < sb->x || px >= sb->x + sb->w || py < sb->y || py >= sb->y + sb->h)
        return -2;
    if (px >= sb->x + sb->side_w || sb->cell_h == 0)
        return -1;
    idx = (long)((py - sb->y) / sb->cell_h);
    if (idx < 0 || (unsigned long)idx >= sb->nitems)
        return -1;
    return idx;
}

void cw_sidebar_divider(const cw_sidebar_t *sb, uint32_t *x, uint32_t *w)
{
    uint32_t div;

    if (x != NULL)
        *x = 0;
    if (w != NULL)
        *w = 0;
    if (sb == NULL || sb->side_w == 0)
        return;
    div = sb->cell_w / 8;
    if (div < 1)
        div = 1;
    if (x != NULL)
        *x = sb->x + sb->side_w;
    if (w != NULL)
        *w = div;
}

int cw_sidebar_div_hit(const cw_sidebar_t *sb, uint32_t px, uint32_t py,
                       uint32_t grab)
{
    uint32_t dx;
    uint32_t dw;
    uint32_t x0;
    uint32_t x1;

    if (sb == NULL || sb->side_w == 0 || sb->w == 0 || sb->h == 0)
        return 0;
    cw_sidebar_divider(sb, &dx, &dw);
    x0 = dx > grab ? dx - grab : sb->x;
    x1 = dx + dw + grab;
    if (x1 > sb->x + sb->w)
        x1 = sb->x + sb->w;
    return px >= x0 && px < x1 && py >= sb->y && py < sb->y + sb->h;
}
