#include <stddef.h>
#include <widgets/input.h>
#include <widgets/utf8.h>
#include <cwidget.h>


void cw_input_init(cw_input_t *in, uint32_t x, uint32_t y, uint32_t w,
                   uint32_t h, char *buf, unsigned long cap,
                   uint8_t cell_w, uint8_t cell_h)
{
    if (in == NULL)
        return;
    in->x = x;
    in->y = y;
    in->w = w;
    in->h = h;
    in->buf = buf;
    in->cap = cap;
    in->len = 0;
    in->cursor = 0;
    if (buf != NULL && cap > 0)
    {
        /* 挂接调用方已有内容（预设值/上次输入），不清空 */
        buf[cap - 1] = '\0';
        while (in->len + 1 < cap && buf[in->len] != '\0')
            in->len++;
        in->cursor = in->len;
    }
    in->focused = 0;
    in->muted = 0;
    in->passwd = 0;
    in->fg = 0x00F3F3F3u;
    in->fg_dim = 0x00A0A0A0u;
    in->bg = 0x001E1E1Eu;
    in->border = 0x003C3C3Cu;
    in->cursor_c = 0x00FFFFFFu;
    in->cell_w = cell_w < 8 ? 8 : cell_w;
    in->cell_h = cell_h < 16 ? 16 : cell_h;
}

/* 显示起点（字节偏移），保证光标可见；尾部截断 */
static unsigned long in_offset(const cw_input_t *in, uint32_t vis)
{
    unsigned long cur_c;
    unsigned long start_c;
    unsigned long i = 0;
    unsigned long c = 0;

    if (in == NULL)
        return 0;
    cur_c = cw_disp_cells(in->buf, in->cursor);
    start_c = cur_c + 1 > vis ? cur_c + 1 - vis : 0;
    while (i < in->len)
    {
        uint32_t cp;
        unsigned long nb = cw_one(in->buf + i, in->len - i, &cp);

        if (c >= start_c)
            break;
        c += cw_cells(cp);
        i += nb;
    }
    return i;
}

void cw_input_paint(const cw_input_t *in)
{
    uint32_t pad;
    uint32_t b;
    uint32_t s;
    uint32_t tx;
    uint32_t ty;
    uint32_t tw;
    uint32_t vis;
    unsigned long off;
    unsigned long n;
    uint32_t fg;

    if (in == NULL || in->w == 0 || in->h == 0 || in->buf == NULL ||
        in->cap == 0)
        return;
    pad = in->cell_w / 4;
    if (pad < 2)
        pad = 2;
    s = in->cell_w / 8;
    if (s < 1)
        s = 1;
    b = in->border != 0 ? s : 0;
    if (in->w < 2 * (b + pad) + in->cell_w || in->h < in->cell_h)
    {
        /* 实在画不下：只填底 */
        cw_fill(in->x, in->y, in->w, in->h, in->bg);
        return;
    }
    if (b != 0 && in->h >= 2 * b + in->cell_h)
    {
        /* 高度充裕：描边 + 内边距 */
        cw_fill(in->x, in->y, in->w, b, in->border);
        cw_fill(in->x, in->y + in->h - b, in->w, b, in->border);
        cw_fill(in->x, in->y + b, b, in->h - 2 * b, in->border);
        cw_fill(in->x + in->w - b, in->y + b, b, in->h - 2 * b, in->border);
        cw_fill(in->x + b, in->y + b, in->w - 2 * b, in->h - 2 * b, in->bg);
        tx = in->x + b + pad;
        ty = in->y + b + (in->h - 2 * b - in->cell_h) / 2;
        tw = in->w - 2 * (b + pad);
    }
    else
    {
        /* 紧凑行（h == cell_h 的常规情形）：无边框，整行底色 + 文字顶格，
           与 cw_row 观感一致 */
        cw_fill(in->x, in->y, in->w, in->h, in->bg);
        tx = in->x + pad;
        ty = in->y + (in->h > in->cell_h ? (in->h - in->cell_h) / 2 : 0);
        tw = in->w > 2 * pad ? in->w - 2 * pad : 0;
    }
    if (tw < in->cell_w)
    {
        vis = 0;
    }
    else
    {
        vis = tw / in->cell_w;
    }
    off = in_offset(in, vis);
    n = cw_fit_bytes(in->buf + off, in->len - off, vis);
    fg = in->muted ? in->fg_dim : in->fg;
    if (in->passwd)
    {
        /* 密码回显：同等列数个 '*'（ASCII 恒 1 列） */
        unsigned long k;
        uint32_t cells = cw_disp_cells(in->buf + off, n);

        for (k = 0; k < cells && k * in->cell_w < tw; k++)
            cw_text(tx + (uint32_t)k * in->cell_w, ty, fg, "*", 1);
    }
    else
    {
        cw_text(tx, ty, fg, in->buf + off, n);
    }
    if (in->focused && !in->muted)
    {
        uint32_t cur_c = cw_disp_cells(in->buf + off,
                                       in->cursor > off ? in->cursor - off
                                                        : 0);
        uint32_t cx = tx + cur_c * in->cell_w;

        if (cx + 2 > tx + tw)
            cx = tx + tw > 2 ? tx + tw - 2 : tx;
        cw_fill(cx, ty, 2, in->cell_h, in->cursor_c);
    }
}

int cw_input_hit(const cw_input_t *in, uint32_t px, uint32_t py)
{
    if (in == NULL)
        return 0;
    return px >= in->x && px < in->x + in->w && py >= in->y &&
           py < in->y + in->h;
}

int cw_input_putc(cw_input_t *in, char c)
{
    unsigned long i;

    if (in == NULL || in->buf == NULL || in->cap == 0)
        return 0;
    if ((unsigned char)c < 0x20u || (unsigned char)c == 0x7Fu)
        return 0;
    if (in->len + 1 >= in->cap || in->cursor > in->len)
        return 0;
    for (i = in->len + 1; i > in->cursor; i--)
        in->buf[i] = in->buf[i - 1];
    in->buf[in->cursor] = c;
    in->len++;
    in->cursor++;
    return 1;
}

void cw_input_backspace(cw_input_t *in)
{
    unsigned long i;
    unsigned long nb = 1;

    if (in == NULL || in->cursor == 0 || in->cursor > in->len)
        return;
    /* 回退过 continuation 字节，找到字首 */
    i = in->cursor - 1;
    while (i > 0 && ((unsigned char)in->buf[i] & 0xC0) == 0x80)
        i--;
    nb = in->cursor - i;
    for (; i + nb <= in->len; i++)
        in->buf[i] = in->buf[i + nb];
    in->len -= nb;
    in->cursor -= nb;
}

void cw_input_delete(cw_input_t *in)
{
    unsigned long i;
    unsigned long nb;
    uint32_t cp;

    if (in == NULL || in->cursor >= in->len)
        return;
    nb = cw_one(in->buf + in->cursor, in->len - in->cursor, &cp);
    if (nb == 0)
        nb = 1;
    for (i = in->cursor; i + nb <= in->len; i++)
        in->buf[i] = in->buf[i + nb];
    in->len -= nb;
}

void cw_input_move_left(cw_input_t *in)
{
    unsigned long i;

    if (in == NULL || in->cursor == 0)
        return;
    i = in->cursor - 1;
    while (i > 0 && ((unsigned char)in->buf[i] & 0xC0) == 0x80)
        i--;
    in->cursor = i;
}

void cw_input_move_right(cw_input_t *in)
{
    uint32_t cp;
    unsigned long nb;

    if (in == NULL || in->cursor >= in->len)
        return;
    nb = cw_one(in->buf + in->cursor, in->len - in->cursor, &cp);
    if (nb == 0)
        nb = 1;
    in->cursor += nb;
    if (in->cursor > in->len)
        in->cursor = in->len;
}

void cw_input_clear(cw_input_t *in)
{
    if (in == NULL)
        return;
    in->len = 0;
    in->cursor = 0;
    if (in->buf != NULL && in->cap > 0)
        in->buf[0] = '\0';
}
