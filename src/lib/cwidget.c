#include <stddef.h>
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


uint32_t cw_icon_w(uint8_t icon, uint8_t cell_w)
{
    uint32_t s = cell_w / 8;

    if (s < 1)
        s = 1;
    switch (icon)
    {
    case CW_ICON_FOLDER:
    case CW_ICON_FILE:
        return 12 * s;
    case CW_ICON_DISK:
        return 14 * s;
    case CW_ICON_PC:
        return 14 * s;
    default:
        return 0;
    }
}

void cw_icon_paint(uint32_t x, uint32_t y, uint8_t icon, uint32_t c1,
                   uint32_t c2, uint32_t bg, uint8_t cell_w, uint8_t cell_h)
{
    uint32_t s = cell_w / 8;
    uint32_t oy;

    if (s < 1)
        s = 1;
    oy = cell_h > 12 * s ? (cell_h - 12 * s) / 2 : 0;
    switch (icon)
    {
    case CW_ICON_FOLDER:
        cw_fill(x, y + oy, 5 * s, 2 * s, c2);
        cw_fill(x, y + oy + 2 * s, 12 * s, 8 * s, c1);
        cw_fill(x, y + oy + 2 * s, 12 * s, s, c2);
        break;
    case CW_ICON_FILE:
        cw_fill(x + s, y + oy, 8 * s, 11 * s, c1);
        cw_fill(x + 6 * s, y + oy, 3 * s, 3 * s, bg);
        cw_fill(x + 6 * s, y + oy + s, 3 * s, 2 * s, c2);
        cw_fill(x + 6 * s, y + oy + 3 * s, 3 * s, s, c2);
        cw_fill(x + 2 * s, y + oy + 3 * s, 4 * s, s, c2);
        cw_fill(x + 2 * s, y + oy + 5 * s, 5 * s, s, c2);
        cw_fill(x + 2 * s, y + oy + 7 * s, 3 * s, s, c2);
        break;
    case CW_ICON_DISK:
        cw_fill(x, y + oy + s, 14 * s, 9 * s, c1);
        cw_fill(x, y + oy + s, 14 * s, s, c2);
        cw_fill(x + 11 * s, y + oy + 5 * s, 2 * s, 2 * s, c2);
        cw_fill(x + 2 * s, y + oy + 6 * s, 6 * s, s, c2);
        break;
    case CW_ICON_PC:
        cw_fill(x, y + oy, 14 * s, 9 * s, c1);
        cw_fill(x + 2 * s, y + oy + 2 * s, 10 * s, 5 * s, c2);
        cw_fill(x + 5 * s, y + oy + 9 * s, 4 * s, 2 * s, c1);
        cw_fill(x + 3 * s, y + oy + 11 * s, 8 * s, s, c1);
        break;
    default:
        break;
    }
}


void cw_row_init(cw_row_t *r, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                 uint8_t cell_w, uint8_t cell_h)
{
    if (r == NULL)
        return;
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
    r->text = NULL;
    r->sub = NULL;
    r->fg = 0x00E8E8E8u;
    r->fg_sel = 0x00FFFFFFu;
    r->base_sel = 0x000078D7u;
    r->base_hover = 0x0033333Cu;
    r->icon_c1 = 0x00CCCCCCu;
    r->icon_c2 = 0x00888888u;
    r->icon_bg = 0x000F0F12u;
    r->icon = CW_ICON_NONE;
    r->state = CW_ROW_IDLE;
    r->muted = 0;
    r->cell_w = cell_w < 8 ? 8 : cell_w;
    r->cell_h = cell_h < 16 ? 16 : cell_h;
}

static uint32_t cw_strlen(const char *s)
{
    uint32_t n = 0;

    if (s == NULL)
        return 0;
    while (s[n] != '\0')
        n++;
    return n;
}

/* UTF-8 单字解码：回字节数，cp 失败时为 '?'；永不回 0 */
static unsigned long cw_one(const char *s, unsigned long left,
                            uint32_t *cp_out)
{
    unsigned char b0;
    uint32_t cp;
    unsigned long need;
    unsigned long k;

    if (s == NULL || left == 0 || cp_out == NULL)
        return 1;
    b0 = (unsigned char)s[0];
    if (b0 < 0x80)
    {
        *cp_out = b0;
        return 1;
    }
    if ((b0 & 0xE0) == 0xC0)
    {
        cp = b0 & 0x1F;
        need = 2;
    }
    else if ((b0 & 0xF0) == 0xE0)
    {
        cp = b0 & 0x0F;
        need = 3;
    }
    else if ((b0 & 0xF8) == 0xF0)
    {
        cp = b0 & 0x07;
        need = 4;
    }
    else
    {
        *cp_out = '?';
        return 1;
    }
    if (need > left)
    {
        *cp_out = '?';
        return 1;
    }
    for (k = 1; k < need; k++)
    {
        if (((unsigned char)s[k] & 0xC0) != 0x80)
        {
            *cp_out = '?';
            return 1;
        }
        cp = (cp << 6) | ((unsigned char)s[k] & 0x3F);
    }
    if ((need == 2 && cp < 0x80) || (need == 3 && cp < 0x800) ||
        (need == 4 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
    {
        *cp_out = '?';
        return 1;
    }
    *cp_out = cp;
    return need;
}

/* 显示列数：ASCII 1，CJK 2（与 compositor 政策一致） */
static uint32_t cw_cells(uint32_t cp)
{
    if (cp < 0x80)
        return 1;
    return 2;
}

static uint32_t cw_disp_cells(const char *s, unsigned long n)
{
    unsigned long i = 0;
    uint32_t c = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb = cw_one(s + i, n - i, &cp);

        c += cw_cells(cp);
        i += nb;
    }
    return c;
}

/* maxcells 列内容纳的字节数（永不截断 UTF-8 序列） */
static unsigned long cw_fit_bytes(const char *s, unsigned long n,
                                  uint32_t maxcells)
{
    unsigned long i = 0;
    uint32_t c = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb = cw_one(s + i, n - i, &cp);
        uint32_t w = cw_cells(cp);

        if (c + w > maxcells)
            break;
        c += w;
        i += nb;
    }
    return i;
}

void cw_row_paint(const cw_row_t *r)
{
    uint32_t base;
    uint32_t fg;
    uint32_t pad;
    uint32_t tx;
    uint32_t tw;

    if (r == NULL || r->w == 0 || r->h == 0)
        return;
    pad = r->cell_w / 4;
    if (pad < 2)
        pad = 2;
    if (r->state == CW_ROW_SELECTED)
        base = r->base_sel;
    else if (r->state == CW_ROW_HOVER)
        base = r->base_hover;
    else
        base = r->icon_bg;
    fg = r->state == CW_ROW_SELECTED ? r->fg_sel : r->fg;
    if (r->muted || r->state == CW_ROW_DISABLED)
        fg = 0x00888888u;
    cw_fill(r->x, r->y, r->w, r->h, base);

    tx = r->x + pad;
    if (r->icon != CW_ICON_NONE)
    {
        cw_icon_paint(tx, r->y, r->icon, r->icon_c1, r->icon_c2, base,
                      (uint8_t)r->cell_w, (uint8_t)r->cell_h);
        tx += cw_icon_w(r->icon, (uint8_t)r->cell_w) + pad;
    }
    if (r->text != NULL)
    {
        unsigned long n = cw_strlen(r->text);
        uint32_t maxc = (r->x + r->w - tx) / r->cell_w;

        if (r->sub != NULL)
        {
            uint32_t subc = cw_disp_cells(r->sub, cw_strlen(r->sub));
            uint32_t subw = subc * r->cell_w + pad * 2;

            if (maxc * r->cell_w + tx + subw > r->x + r->w)
                maxc = (r->x + r->w - tx - subw) / r->cell_w;
        }
        n = cw_fit_bytes(r->text, n, maxc);
        cw_text(tx, r->y, fg, r->text, n);
        tw = cw_disp_cells(r->text, n) * r->cell_w;
    }
    else
        tw = 0;

    if (r->sub != NULL)
    {
        unsigned long n = cw_strlen(r->sub);
        uint32_t subc = cw_disp_cells(r->sub, n);
        uint32_t sx = r->x + r->w - subc * r->cell_w - pad;

        cw_text(sx, r->y, r->muted ? 0x00888888u : fg, r->sub, n);
        (void)tw;
    }
}

int cw_row_hit(const cw_row_t *r, uint32_t px, uint32_t py)
{
    if (r == NULL)
        return 0;
    return px >= r->x && px < r->x + r->w && py >= r->y && py < r->y + r->h;
}
