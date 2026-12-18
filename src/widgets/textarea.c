#include <stddef.h>
#include <widgets/textarea.h>
#include <widgets/utf8.h>
#include <cwidget.h>


static unsigned long ta_line_start(const cw_textarea_t *t, unsigned long line)
{
    unsigned long i = 0;
    unsigned long l = 0;

    if (t == NULL || t->buf == NULL)
        return 0;
    while (i < t->len && l < line)
    {
        if (t->buf[i] == '\n')
            l++;
        i++;
    }
    return i;
}

static unsigned long ta_line_end(const cw_textarea_t *t, unsigned long line)
{
    unsigned long i = ta_line_start(t, line);

    if (t == NULL || t->buf == NULL)
        return 0;
    while (i < t->len && t->buf[i] != '\n')
        i++;
    return i;
}

unsigned long cw_textarea_line_count(const cw_textarea_t *t)
{
    unsigned long i;
    unsigned long n = 1;

    if (t == NULL || t->buf == NULL)
        return 1;
    for (i = 0; i < t->len; i++)
    {
        if (t->buf[i] == '\n')
            n++;
    }
    return n;
}

static uint32_t ta_line_cells(const cw_textarea_t *t, unsigned long start,
                              unsigned long end)
{
    unsigned long i = start;
    uint32_t cells = 0;

    while (i < end)
    {
        uint32_t cp;
        unsigned long nb = cw_one(t->buf + i, end - i, &cp);

        if (nb == 0)
            nb = 1;
        cells += cw_cells(cp);
        i += nb;
    }
    return cells;
}

static void ta_cursor_line_col(const cw_textarea_t *t, unsigned long *line_out,
                               uint32_t *col_out)
{
    unsigned long i;
    unsigned long line = 0;
    unsigned long line_start = 0;
    uint32_t col = 0;

    if (line_out != NULL)
        *line_out = 0;
    if (col_out != NULL)
        *col_out = 0;
    if (t == NULL || t->buf == NULL)
        return;
    for (i = 0; i < t->cursor && i < t->len; i++)
    {
        if (t->buf[i] == '\n')
        {
            line++;
            line_start = i + 1;
        }
    }
    col = ta_line_cells(t, line_start, i);
    if (line_out != NULL)
        *line_out = line;
    if (col_out != NULL)
        *col_out = col;
}

void cw_textarea_get_cursor(const cw_textarea_t *t, unsigned long *line,
                            unsigned long *col)
{
    uint32_t c = 0;

    ta_cursor_line_col(t, line, &c);
    if (col != NULL)
        *col = c;
}

static void ta_metrics(const cw_textarea_t *t, uint32_t *tx, uint32_t *ty,
                       uint32_t *tw, uint32_t *th, uint32_t *cols,
                       uint32_t *rows)
{
    uint32_t s;
    uint32_t b;
    uint32_t pad;
    uint32_t inner_x;
    uint32_t inner_y;
    uint32_t inner_w;
    uint32_t inner_h;
    uint32_t text_w;
    uint32_t sbw;

    if (tx != NULL)
        *tx = 0;
    if (ty != NULL)
        *ty = 0;
    if (tw != NULL)
        *tw = 0;
    if (th != NULL)
        *th = 0;
    if (cols != NULL)
        *cols = 1;
    if (rows != NULL)
        *rows = 1;
    if (t == NULL || t->w == 0 || t->h == 0)
        return;
    s = t->cell_w / 8;
    if (s < 1)
        s = 1;
    pad = t->cell_w / 4;
    if (pad < 2)
        pad = 2;
    b = t->border != 0 ? s : 0;
    inner_x = t->x + b;
    inner_y = t->y + b;
    inner_w = t->w > 2 * b ? t->w - 2 * b : 0;
    inner_h = t->h > 2 * b ? t->h - 2 * b : 0;
    if (inner_w > 2 * pad)
    {
        inner_x += pad;
        inner_w -= 2 * pad;
    }
    else
    {
        inner_x = t->x;
        inner_w = 0;
    }
    if (inner_h > 2 * pad)
    {
        inner_y += pad;
        inner_h -= 2 * pad;
    }
    else
    {
        inner_y = t->y;
        inner_h = 0;
    }
    /* 右侧预留滚动条宽度（轨道/滑块只占最右 s 像素，再留 s 像素间隔） */
    sbw = 2 * s;
    text_w = inner_w > sbw ? inner_w - sbw : 0;
    if (tx != NULL)
        *tx = inner_x;
    if (ty != NULL)
        *ty = inner_y;
    if (tw != NULL)
        *tw = inner_w;
    if (th != NULL)
        *th = inner_h;
    if (cols != NULL)
        *cols = text_w / t->cell_w > 0 ? text_w / t->cell_w : 1;
    if (rows != NULL)
        *rows = inner_h / t->cell_h > 0 ? inner_h / t->cell_h : 1;
}

static unsigned long ta_offset_for_col(const cw_textarea_t *t,
                                       unsigned long line, uint32_t col)
{
    unsigned long start = ta_line_start(t, line);
    unsigned long end = ta_line_end(t, line);
    unsigned long pos = start;
    uint32_t cur = 0;

    while (pos < end)
    {
        uint32_t cp;
        unsigned long nb = cw_one(t->buf + pos, end - pos, &cp);
        uint32_t w;

        if (nb == 0)
            nb = 1;
        w = cw_cells(cp);
        if (cur + w > col)
            break;
        cur += w;
        pos += nb;
    }
    return pos;
}

static void ta_clamp(cw_textarea_t *t)
{
    unsigned long total;
    unsigned long line;
    unsigned long start;
    unsigned long end;
    uint32_t col;
    uint32_t line_cells;
    uint32_t rows;
    uint32_t cols;
    unsigned long max_top;

    if (t == NULL || t->buf == NULL)
        return;
    if (t->cursor > t->len)
        t->cursor = t->len;
    total = cw_textarea_line_count(t);
    ta_metrics(t, NULL, NULL, NULL, NULL, &cols, &rows);
    ta_cursor_line_col(t, &line, &col);
    if (line < t->top_line)
        t->top_line = line;
    if (line >= t->top_line + rows)
        t->top_line = line >= rows - 1 ? line - rows + 1 : 0;
    max_top = total > rows ? total - rows : 0;
    if (t->top_line > max_top)
        t->top_line = max_top;
    start = ta_line_start(t, line);
    end = ta_line_end(t, line);
    line_cells = ta_line_cells(t, start, end);
    if (line_cells <= cols)
        t->left_col = 0;
    else
    {
        if (col < t->left_col)
            t->left_col = col;
        if (col >= t->left_col + cols)
            t->left_col = col - cols + 1;
        if (t->left_col + cols > line_cells)
            t->left_col = line_cells > cols ? line_cells - cols : 0;
    }
}

void cw_textarea_init(cw_textarea_t *t, uint32_t x, uint32_t y, uint32_t w,
                      uint32_t h, char *buf, unsigned long cap,
                      uint8_t cell_w, uint8_t cell_h)
{
    if (t == NULL)
        return;
    t->x = x;
    t->y = y;
    t->w = w;
    t->h = h;
    t->buf = buf;
    t->cap = cap;
    t->len = 0;
    t->cursor = 0;
    t->top_line = 0;
    t->left_col = 0;
    if (buf != NULL && cap > 0)
    {
        buf[cap - 1] = '\0';
        while (t->len + 1 < cap && buf[t->len] != '\0')
            t->len++;
        t->cursor = 0;
    }
    t->focused = 1;
    t->muted = 0;
    t->fg = 0x00F3F3F3u;
    t->fg_dim = 0x00A0A0A0u;
    t->bg = 0x00191919u;
    t->border = 0x003A3A3Au;
    t->cursor_c = 0x00FFFFFFu;
    t->sb_bg = 0x00282828u;
    t->sb_fg = 0x00606060u;
    t->cell_w = cell_w < 8 ? 8 : cell_w;
    t->cell_h = cell_h < 16 ? 16 : cell_h;
    ta_clamp(t);
}

void cw_textarea_set_text(cw_textarea_t *t, const char *s, unsigned long n)
{
    unsigned long i;
    unsigned long out = 0;

    if (t == NULL || t->buf == NULL || t->cap == 0)
        return;
    if (s != NULL)
    {
        for (i = 0; i < n && out + 1 < t->cap; i++)
        {
            unsigned char c = (unsigned char)s[i];

            if (c == '\0')
                break;
            if (c == '\r')
            {
                if (i + 1 < n && s[i + 1] == '\n')
                    i++;
                t->buf[out++] = '\n';
            }
            else if (c == '\t')
            {
                unsigned long k;

                for (k = 0; k < 4 && out + 1 < t->cap; k++)
                    t->buf[out++] = ' ';
            }
            else if (c < 0x20 && c != '\n')
            {
                t->buf[out++] = ' ';
            }
            else
            {
                t->buf[out++] = (char)c;
            }
        }
    }
    t->buf[out] = '\0';
    t->len = out;
    t->cursor = 0;
    t->top_line = 0;
    t->left_col = 0;
    ta_clamp(t);
}

void cw_textarea_clear(cw_textarea_t *t)
{
    if (t == NULL)
        return;
    if (t->buf != NULL && t->cap > 0)
        t->buf[0] = '\0';
    t->len = 0;
    t->cursor = 0;
    t->top_line = 0;
    t->left_col = 0;
}

void cw_textarea_paint(cw_textarea_t *t)
{
    uint32_t tx;
    uint32_t ty;
    uint32_t tw;
    uint32_t th;
    uint32_t cols;
    uint32_t rows;
    uint32_t s;
    uint32_t b;
    uint32_t row;
    unsigned long total;
    unsigned long line;
    unsigned long c_line;
    uint32_t c_col;
    uint32_t text_w;

    if (t == NULL || t->buf == NULL || t->w == 0 || t->h == 0)
        return;
    s = t->cell_w / 8;
    if (s < 1)
        s = 1;
    b = t->border != 0 ? s : 0;
    cw_fill(t->x, t->y, t->w, t->h, t->bg);
    if (b != 0 && t->w >= 2 * b && t->h >= 2 * b)
    {
        cw_fill(t->x, t->y, t->w, b, t->border);
        cw_fill(t->x, t->y + t->h - b, t->w, b, t->border);
        cw_fill(t->x, t->y + b, b, t->h - 2 * b, t->border);
        cw_fill(t->x + t->w - b, t->y + b, b, t->h - 2 * b, t->border);
    }
    ta_clamp(t);
    ta_metrics(t, &tx, &ty, &tw, &th, &cols, &rows);
    if (tw == 0 || th == 0)
        return;
    total = cw_textarea_line_count(t);
    text_w = tw > 2 * s ? tw - 2 * s : 0;
    for (row = 0; row < rows; row++)
    {
        unsigned long start;
        unsigned long end;
        unsigned long skip;
        unsigned long show_start;
        unsigned long show_n;
        uint32_t cells = 0;
        uint32_t left = t->left_col;

        line = t->top_line + row;
        if (line >= total)
            break;
        start = ta_line_start(t, line);
        end = ta_line_end(t, line);
        skip = 0;
        while (start + skip < end)
        {
            uint32_t cp;
            unsigned long nb = cw_one(t->buf + start + skip,
                                      end - (start + skip), &cp);
            uint32_t w;

            if (nb == 0)
                nb = 1;
            w = cw_cells(cp);
            if (cells + w > left)
                break;
            cells += w;
            skip += nb;
        }
        show_start = start + skip;
        show_n = cw_fit_bytes(t->buf + show_start, end - show_start, cols);
        if (show_n > 0)
            cw_text(tx, ty + row * t->cell_h,
                    t->muted ? t->fg_dim : t->fg,
                    t->buf + show_start, show_n);
    }
    ta_cursor_line_col(t, &c_line, &c_col);
    if (t->focused && !t->muted && c_line >= t->top_line &&
        c_line < t->top_line + rows && c_col >= t->left_col &&
        c_col < t->left_col + cols)
    {
        uint32_t cw = 2 * s;
        uint32_t cx;
        uint32_t cy;

        if (cw > t->cell_w)
            cw = t->cell_w;
        cx = tx + (c_col - t->left_col) * t->cell_w;
        cy = ty + (uint32_t)(c_line - t->top_line) * t->cell_h;
        cw_fill(cx, cy, cw, t->cell_h, t->cursor_c);
    }
    if (total > rows && text_w > 0)
    {
        uint32_t track_h = rows * t->cell_h;
        uint32_t thumb_h;
        uint32_t thumb_y;
        uint32_t sbx = tx + tw - s;

        cw_fill(sbx, ty, s, track_h, t->sb_bg);
        thumb_h = (uint32_t)(((unsigned long)track_h * rows) / total);
        if (thumb_h < t->cell_h)
            thumb_h = t->cell_h;
        if (thumb_h > track_h)
            thumb_h = track_h;
        thumb_y = ty;
        if (total > rows && track_h > thumb_h)
            thumb_y = ty + (uint32_t)(((unsigned long)(track_h - thumb_h) *
                                       t->top_line) /
                                      (total - rows));
        cw_fill(sbx, thumb_y, s, thumb_h, t->sb_fg);
    }
}

int cw_textarea_hit(const cw_textarea_t *t, uint32_t px, uint32_t py)
{
    if (t == NULL)
        return 0;
    return px >= t->x && px < t->x + t->w && py >= t->y && py < t->y + t->h;
}

void cw_textarea_set_cursor_at(cw_textarea_t *t, uint32_t px, uint32_t py)
{
    uint32_t tx;
    uint32_t ty;
    uint32_t tw;
    uint32_t th;
    uint32_t cols;
    uint32_t rows;
    unsigned long total;
    unsigned long line;
    uint32_t col;

    if (t == NULL || t->buf == NULL)
        return;
    ta_clamp(t);
    ta_metrics(t, &tx, &ty, &tw, &th, &cols, &rows);
    total = cw_textarea_line_count(t);
    if (py < ty)
        line = t->top_line;
    else
        line = t->top_line + (py - ty) / t->cell_h;
    if (line >= total)
        line = total > 0 ? total - 1 : 0;
    if (px < tx)
        col = t->left_col;
    else
        col = t->left_col + (px - tx) / t->cell_w;
    t->cursor = ta_offset_for_col(t, line, col);
    ta_clamp(t);
}

static int ta_insert_bytes(cw_textarea_t *t, const char *s, unsigned long n)
{
    unsigned long i;

    if (t == NULL || t->buf == NULL || t->cap == 0 || s == NULL || n == 0)
        return 0;
    if (t->cursor > t->len || t->len + n >= t->cap)
        return 0;
    for (i = t->len + 1; i > t->cursor; i--)
        t->buf[i - 1 + n] = t->buf[i - 1];
    for (i = 0; i < n; i++)
        t->buf[t->cursor + i] = s[i];
    t->len += n;
    t->cursor += n;
    t->buf[t->len] = '\0';
    ta_clamp(t);
    return 1;
}

int cw_textarea_putc(cw_textarea_t *t, char c)
{
    if (c == '\n')
        return ta_insert_bytes(t, "\n", 1);
    if (c == '\t')
    {
        static const char spaces[4] = {' ', ' ', ' ', ' '};
        unsigned long i;

        if (t == NULL || t->buf == NULL || t->cap == 0 ||
            t->cursor > t->len || t->len + 4 >= t->cap)
            return 0;
        for (i = 0; i < 4; i++)
        {
            if (!ta_insert_bytes(t, &spaces[i], 1))
                return 0;
        }
        return 1;
    }
    if ((unsigned char)c < 0x20 || (unsigned char)c == 0x7F)
        return 0;
    return ta_insert_bytes(t, &c, 1);
}

void cw_textarea_backspace(cw_textarea_t *t)
{
    unsigned long i;
    unsigned long nb;
    unsigned long j;

    if (t == NULL || t->buf == NULL || t->cursor == 0 || t->cursor > t->len)
        return;
    i = t->cursor - 1;
    while (i > 0 && ((unsigned char)t->buf[i] & 0xC0) == 0x80)
        i--;
    nb = t->cursor - i;
    for (j = i; j + nb <= t->len; j++)
        t->buf[j] = t->buf[j + nb];
    t->len -= nb;
    t->cursor = i;
    ta_clamp(t);
}

void cw_textarea_delete(cw_textarea_t *t)
{
    uint32_t cp;
    unsigned long nb;
    unsigned long j;

    if (t == NULL || t->buf == NULL || t->cursor >= t->len)
        return;
    nb = cw_one(t->buf + t->cursor, t->len - t->cursor, &cp);
    if (nb == 0)
        nb = 1;
    for (j = t->cursor; j + nb <= t->len; j++)
        t->buf[j] = t->buf[j + nb];
    t->len -= nb;
    ta_clamp(t);
}

void cw_textarea_move_left(cw_textarea_t *t)
{
    if (t == NULL || t->buf == NULL || t->cursor == 0)
        return;
    if (t->cursor > t->len)
        t->cursor = t->len;
    if (t->cursor == 0)
        return;
    t->cursor--;
    while (t->cursor > 0 && ((unsigned char)t->buf[t->cursor] & 0xC0) == 0x80)
        t->cursor--;
    ta_clamp(t);
}

void cw_textarea_move_right(cw_textarea_t *t)
{
    uint32_t cp;
    unsigned long nb;

    if (t == NULL || t->buf == NULL || t->cursor >= t->len)
        return;
    nb = cw_one(t->buf + t->cursor, t->len - t->cursor, &cp);
    if (nb == 0)
        nb = 1;
    t->cursor += nb;
    if (t->cursor > t->len)
        t->cursor = t->len;
    ta_clamp(t);
}

static void ta_move_line(cw_textarea_t *t, long delta)
{
    unsigned long total;
    unsigned long line;
    uint32_t col;
    long target;

    if (t == NULL || t->buf == NULL)
        return;
    total = cw_textarea_line_count(t);
    ta_cursor_line_col(t, &line, &col);
    target = (long)line + delta;
    if (target < 0)
        target = 0;
    if ((unsigned long)target >= total)
        target = total > 0 ? (long)total - 1 : 0;
    t->cursor = ta_offset_for_col(t, (unsigned long)target, col);
    ta_clamp(t);
}

void cw_textarea_move_up(cw_textarea_t *t)
{
    ta_move_line(t, -1);
}

void cw_textarea_move_down(cw_textarea_t *t)
{
    ta_move_line(t, 1);
}

void cw_textarea_home(cw_textarea_t *t)
{
    unsigned long line;
    uint32_t col;

    if (t == NULL || t->buf == NULL)
        return;
    ta_cursor_line_col(t, &line, &col);
    t->cursor = ta_line_start(t, line);
    ta_clamp(t);
}

void cw_textarea_end(cw_textarea_t *t)
{
    unsigned long line;
    uint32_t col;

    if (t == NULL || t->buf == NULL)
        return;
    ta_cursor_line_col(t, &line, &col);
    t->cursor = ta_line_end(t, line);
    ta_clamp(t);
}

void cw_textarea_page_up(cw_textarea_t *t)
{
    uint32_t cols;
    uint32_t rows;
    long delta;

    ta_metrics(t, NULL, NULL, NULL, NULL, &cols, &rows);
    delta = rows > 1 ? (long)rows - 1 : 1;
    ta_move_line(t, -delta);
}

void cw_textarea_page_down(cw_textarea_t *t)
{
    uint32_t cols;
    uint32_t rows;
    long delta;

    ta_metrics(t, NULL, NULL, NULL, NULL, &cols, &rows);
    delta = rows > 1 ? (long)rows - 1 : 1;
    ta_move_line(t, delta);
}
