#include "terminal.h"
#include <stdio.h>
#include <errno.h>
#include <time.h>


uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww;
uint32_t g_wh;
uint32_t g_cols;
uint32_t g_rows;
uint32_t g_cx;
uint32_t g_cy;
uint32_t g_cw = COMP_FONT_W;
uint32_t g_ch = COMP_FONT_H;
uint32_t g_ox;
uint32_t g_oy;

char g_screen[TERMINAL_MAX_ROWS][TERMINAL_MAX_COLS];

int g_mx;
int g_my;
uint32_t g_mbuttons;
uint32_t g_focused;

static const uint32_t g_ansi_pal[8] = {
    0x00000000u,
    0x00E05555u,
    0x0055DD55u,
    0x00DDBB33u,
    0x006666EEu,
    0x00CC66CCu,
    0x0055CCCCu,
    0x00E8E8E8u,
};
uint32_t g_attr[TERMINAL_MAX_ROWS][TERMINAL_MAX_COLS];
uint32_t g_ansi_fg;
int g_ansi_st;
int g_ansi_params[8];
int g_ansi_n;

bool g_cursor_on;
unsigned long g_tick;
unsigned long g_last_toggle;

/* 输出批次：外部命令输出时只更新本地网格/脏行，整批结束再发 IPC */
static int g_batch_active;
static int g_batch_scrolled;
static uint8_t g_batch_dirty[TERMINAL_MAX_ROWS];

#define TERMINAL_SCROLLBACK_LINES 256u
#define TERMINAL_SB_MIN_THUMB 12u
#define TERMINAL_SB_TRACK 0x00161616u
#define TERMINAL_SB_THUMB 0x00454545u
#define TERMINAL_SB_THUMB_HOVER 0x00626262u
#define TERMINAL_SB_THUMB_ACTIVE 0x007A7A7Au

static char g_sb_hist_text[TERMINAL_SCROLLBACK_LINES][TERMINAL_MAX_COLS];
static uint32_t g_sb_hist_attr[TERMINAL_SCROLLBACK_LINES][TERMINAL_MAX_COLS];
static uint32_t g_sb_hist_head;
static uint32_t g_sb_hist_count;
static uint32_t g_view_off;
static int g_sb_dragging;
static uint32_t g_sb_drag_off;
static int g_sb_hover;

int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint8_t p[20];

    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)w;
    p[9] = (uint8_t)(w >> 8);
    p[10] = (uint8_t)(w >> 16);
    p[11] = (uint8_t)(w >> 24);
    p[12] = (uint8_t)h;
    p[13] = (uint8_t)(h >> 8);
    p[14] = (uint8_t)(h >> 16);
    p[15] = (uint8_t)(h >> 24);
    p[16] = (uint8_t)color;
    p[17] = (uint8_t)(color >> 8);
    p[18] = (uint8_t)(color >> 16);
    p[19] = (uint8_t)(color >> 24);
    return (int)comp_send(g_cmdfd, COMP_MSG_FILL, p, sizeof(p));
}

int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n)
{
    uint8_t p[14 + TERMINAL_MAX_COLS];
    unsigned long i;

    if (n > TERMINAL_MAX_COLS)
        n = TERMINAL_MAX_COLS;
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)color;
    p[9] = (uint8_t)(color >> 8);
    p[10] = (uint8_t)(color >> 16);
    p[11] = (uint8_t)(color >> 24);
    p[12] = (uint8_t)n;
    p[13] = (uint8_t)(n >> 8);
    for (i = 0; i < n; i++)
        p[14 + i] = (uint8_t)s[i];
    return (int)comp_send(g_cmdfd, COMP_MSG_TEXT, p, 14 + n);
}

uint32_t cell_x(uint32_t cx)
{
    return g_ox + cx * g_cw;
}

uint32_t cell_y(uint32_t cy)
{
    return g_oy + cy * g_ch;
}

uint32_t terminal_sbw(void)
{
    return g_cw + g_cw / 2u;
}

static void history_push(const char *text, const uint32_t *attr)
{
    uint32_t slot;
    uint32_t x;

    if (g_sb_hist_count < TERMINAL_SCROLLBACK_LINES)
    {
        slot = (g_sb_hist_head + g_sb_hist_count) % TERMINAL_SCROLLBACK_LINES;
        g_sb_hist_count++;
    }
    else
    {
        slot = g_sb_hist_head;
        g_sb_hist_head = (g_sb_hist_head + 1u) % TERMINAL_SCROLLBACK_LINES;
    }
    for (x = 0; x < TERMINAL_MAX_COLS; x++)
    {
        if (x < g_cols)
        {
            g_sb_hist_text[slot][x] = text[x];
            g_sb_hist_attr[slot][x] = attr[x];
        }
        else
        {
            g_sb_hist_text[slot][x] = ' ';
            g_sb_hist_attr[slot][x] = TERMINAL_FG;
        }
    }
    if (g_view_off > 0 && g_view_off < TERMINAL_SCROLLBACK_LINES)
        g_view_off++;
}

static void screen_line_src(uint32_t cy, const char **text,
                            const uint32_t **attr)
{
    if (cy >= TERMINAL_MAX_ROWS)
        cy = TERMINAL_MAX_ROWS - 1u;
    if (g_view_off > 0)
    {
        uint32_t start = g_sb_hist_count > g_view_off
                             ? g_sb_hist_count - g_view_off
                             : 0;
        uint32_t idx = start + cy;

        if (idx < g_sb_hist_count)
        {
            uint32_t slot = (g_sb_hist_head + idx) %
                            TERMINAL_SCROLLBACK_LINES;

            *text = g_sb_hist_text[slot];
            *attr = g_sb_hist_attr[slot];
            return;
        }
        idx -= g_sb_hist_count;
        if (idx < TERMINAL_MAX_ROWS)
        {
            *text = g_screen[idx];
            *attr = g_attr[idx];
            return;
        }
    }
    *text = g_screen[cy];
    *attr = g_attr[cy];
}

/* UTF-8 单字解码（terminal 显示用；失败回 '?'，耗 1 字节） */
static unsigned long terminal_one(const char *s, unsigned long left,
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

static uint32_t terminal_cells(uint32_t cp)
{
    return cp < 0x80 ? 1 : 2;
}

/* 行内前 bcol 个字节的显示列数（CJK 按 2 列） */
static uint32_t terminal_row_cells(uint32_t cy, uint32_t bcol)
{
    unsigned long i = 0;
    uint32_t c = 0;
    const char *text;
    const uint32_t *attr;

    screen_line_src(cy, &text, &attr);
    if (cy >= TERMINAL_MAX_ROWS || bcol > g_cols)
        bcol = g_cols;
    while (i < bcol)
    {
        uint32_t cp;
        unsigned long nb = terminal_one(&text[i], bcol - i, &cp);

        c += terminal_cells(cp);
        i += nb;
    }
    return c;
}

static uint32_t terminal_row_px(uint32_t cy, uint32_t bcol)
{
    return g_ox + terminal_row_cells(cy, bcol) * g_cw;
}

static int terminal_row_has_cjk(uint32_t cy)
{
    uint32_t x;
    const char *text;
    const uint32_t *attr;

    if (cy >= TERMINAL_MAX_ROWS)
        return 0;
    screen_line_src(cy, &text, &attr);
    for (x = 0; x < g_cols; x++)
    {
        if ((unsigned char)text[x] >= 0x80)
            return 1;
    }
    return 0;
}

int draw_row(uint32_t cy);

int draw_cell(uint32_t cx, uint32_t cy)
{
    const char *text;
    const uint32_t *attr;

    if (cx >= g_cols || cy + 1 >= g_rows)
        return 0;
    /* CJK 行按整行重画：单字节重发会截断多字节序列 */
    if (terminal_row_has_cjk(cy))
        return draw_row(cy);
    screen_line_src(cy, &text, &attr);
    if (send_fill(cell_x(cx), cell_y(cy), g_cw, g_ch, TERMINAL_BG) != 0)
        return -1;
    return send_text(cell_x(cx), cell_y(cy), attr[cx], &text[cx], 1);
}

static int draw_row_ex(uint32_t cy, int fill_bg)
{
    unsigned long x = 0;
    uint32_t cells = 0;
    int any = 0;
    const char *text;
    const uint32_t *attr;

    if (cy + 1 >= g_rows)
        return 0;
    screen_line_src(cy, &text, &attr);
    for (x = 0; x < g_cols; x++)
    {
        if (text[x] != ' ')
        {
            any = 1;
            break;
        }
    }
    if (fill_bg)
    {
        if (send_fill(cell_x(0), cell_y(cy), g_cols * g_cw, g_ch,
                      TERMINAL_BG) != 0)
            return -1;
    }
    /* 整窗已铺背景时，全空行无需再发一条空文本 */
    if (!any)
        return 0;
    x = 0;
    while (x < g_cols)
    {
        uint32_t c = attr[x];
        unsigned long j = x;
        uint32_t gcells = 0;

        /* 按字符分组（不截断 UTF-8 序列），同属性合并发送 */
        while (j < g_cols)
        {
            uint32_t cp;
            unsigned long nb = terminal_one(&text[j], g_cols - j, &cp);

            if (attr[j] != c)
                break;
            /* 序列跨越组边界时整体归入当前组，避免截断 */
            gcells += terminal_cells(cp);
            j += nb;
            if (j < g_cols && attr[j] != c)
            {
                /* 预读下一字符首字节：若为续字节则继续吞入 */
                if ((unsigned char)text[j] >= 0x80 &&
                    (unsigned char)text[j] < 0xC0)
                    continue;
                break;
            }
        }
        if (j == x)
        {
            x++;
            cells++;
            continue;
        }
        if (send_text(g_ox + cells * g_cw, cell_y(cy), c,
                      &text[x], j - x) != 0)
            return -1;
        cells += gcells;
        x = j;
    }
    return 0;
}

int draw_row(uint32_t cy)
{
    return draw_row_ex(cy, 1);
}

int draw_status(void)
{
    char buf[TERMINAL_MAX_COLS];
    unsigned long n = 0;
    int v;
    char num[12];
    int ni;
    int i;

    if (g_rows == 0)
        return 0;
    buf[n++] = 'm';
    buf[n++] = 'o';
    buf[n++] = 'u';
    buf[n++] = 's';
    buf[n++] = 'e';
    buf[n++] = ' ';
    v = g_mx;
    if (v < 0)
    {
        buf[n++] = '-';
        v = -v;
    }
    ni = 0;
    if (v == 0)
        num[ni++] = '0';
    while (v > 0)
    {
        num[ni++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ni > 0)
        buf[n++] = num[--ni];
    buf[n++] = ',';
    v = g_my;
    if (v < 0)
    {
        buf[n++] = '-';
        v = -v;
    }
    ni = 0;
    if (v == 0)
        num[ni++] = '0';
    while (v > 0)
    {
        num[ni++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ni > 0)
        buf[n++] = num[--ni];
    buf[n++] = ' ';
    buf[n++] = 'b';
    buf[n++] = (char)('0' + (g_mbuttons & 7));
    while (n < g_cols)
        buf[n++] = ' ';
    if (send_fill(cell_x(0), cell_y(g_rows - 1), g_cols * g_cw,
                  g_ch, TERMINAL_BG) != 0)
        return -1;
    for (i = 0; (unsigned long)i < n; i += TERMINAL_MAX_COLS)
    {
        unsigned long m = n - (unsigned long)i;

        if (m > TERMINAL_MAX_COLS)
            m = TERMINAL_MAX_COLS;
        if (send_text(cell_x(0) + (uint32_t)((unsigned long)i * g_cw),
                      cell_y(g_rows - 1), TERMINAL_DIM_FG,
                      buf + i, m) != 0)
            return -1;
    }
    return 0;
}

static void scrollbar_geom(uint32_t *x_out, uint32_t *w_out,
                           uint32_t *h_out, uint32_t *ty_out,
                           uint32_t *th_out)
{
    uint32_t x;
    uint32_t w;
    uint32_t h;
    uint32_t content_rows;
    uint32_t edge_margin;
    uint32_t ty = 0;
    uint32_t th = 0;

    content_rows = g_rows > 1 ? g_rows - 1u : 1u;
    x = g_cols * g_cw;
    if (x > g_ww)
        x = g_ww;
    w = g_ww > x ? g_ww - x : 0;
    /* 避开 compositor 右侧 6px 窗口缩放抓取区 */
    edge_margin = g_cw * 6u / 8u;
    if (w > edge_margin)
        w -= edge_margin;
    else
        w = 0;
    h = content_rows * g_ch;
    if (h > g_wh)
        h = g_wh;
    if (h > 0)
    {
        if (g_sb_hist_count == 0)
        {
            th = h;
            ty = 0;
        }
        else
        {
            uint64_t total = (uint64_t)g_sb_hist_count + content_rows;
            uint64_t v = (uint64_t)h * content_rows / total;
            uint32_t minth = TERMINAL_SB_MIN_THUMB;
            uint32_t travel;
            uint32_t pos;

            if (minth > h)
                minth = h;
            if (v < minth)
                v = minth;
            if (v > h)
                v = h;
            th = (uint32_t)v;
            travel = h - th;
            pos = g_sb_hist_count > g_view_off
                      ? g_sb_hist_count - g_view_off
                      : 0;
            ty = travel == 0
                     ? 0
                     : (uint32_t)((uint64_t)travel * pos / g_sb_hist_count);
        }
    }
    if (x_out != NULL)
        *x_out = x;
    if (w_out != NULL)
        *w_out = w;
    if (h_out != NULL)
        *h_out = h;
    if (ty_out != NULL)
        *ty_out = ty;
    if (th_out != NULL)
        *th_out = th;
}

int draw_scrollbar(void)
{
    uint32_t x, w, h, ty, th;
    uint32_t thumb_color;
    uint32_t pad;
    uint32_t tx, tw;

    if (g_ww == 0 || g_rows < 2 || g_cols == 0)
        return 0;
    scrollbar_geom(&x, &w, &h, &ty, &th);
    if (w == 0 || h == 0)
        return 0;
    if (g_sb_hist_count == 0)
        thumb_color = 0x002E2E2Eu;
    else if (g_sb_dragging)
        thumb_color = TERMINAL_SB_THUMB_ACTIVE;
    else if (g_sb_hover)
        thumb_color = TERMINAL_SB_THUMB_HOVER;
    else
        thumb_color = TERMINAL_SB_THUMB;
    if (send_fill(x, 0, w, h, TERMINAL_SB_TRACK) != 0)
        return -1;
    pad = w > 4 ? 2u : 0u;
    tx = x + pad;
    tw = w > pad * 2u ? w - pad * 2u : w;
    if (tw == 0)
        return 0;
    if (th > pad * 2u)
    {
        if (send_fill(tx, ty + pad, tw, th - pad * 2u, thumb_color) != 0)
            return -1;
    }
    else
    {
        if (send_fill(tx, ty, tw, th, thumb_color) != 0)
            return -1;
    }
    return 0;
}

int screen_scroll_by(int lines)
{
    int64_t target = (int64_t)g_view_off + (int64_t)lines;

    if (target < 0)
        target = 0;
    if (target > (int64_t)g_sb_hist_count)
        target = (int64_t)g_sb_hist_count;
    if ((uint32_t)target == g_view_off)
        return 0;
    if (g_cursor_on && cursor_hide() != 0)
        return -1;
    g_view_off = (uint32_t)target;
    return full_redraw();
}

static int scrollbar_hit(int mx, int my, uint32_t *local_y,
                         uint32_t *x_out, uint32_t *w_out, uint32_t *h_out,
                         uint32_t *ty_out, uint32_t *th_out)
{
    int lx = mx - (int)g_wx;
    int ly = my - (int)g_wy;
    uint32_t x, w, h, ty, th;

    if (lx < 0 || ly < 0)
        return 0;
    scrollbar_geom(&x, &w, &h, &ty, &th);
    if (w == 0 || h == 0 || (uint32_t)lx < x || (uint32_t)lx >= x + w ||
        (uint32_t)ly >= h)
        return 0;
    if (local_y != NULL)
        *local_y = (uint32_t)ly;
    if (x_out != NULL)
        *x_out = x;
    if (w_out != NULL)
        *w_out = w;
    if (h_out != NULL)
        *h_out = h;
    if (ty_out != NULL)
        *ty_out = ty;
    if (th_out != NULL)
        *th_out = th;
    return 1;
}

int screen_pointer_move(int mx, int my)
{
    int hit;
    uint32_t ly = 0;

    if (g_sb_dragging && (g_mbuttons & 1u) == 0)
        g_sb_dragging = 0;
    if (g_sb_dragging)
    {
        uint32_t x, w, h, ty, th;

        scrollbar_geom(&x, &w, &h, &ty, &th);
        if (h > th && g_sb_hist_count > 0)
        {
            int ly_s = my - (int)g_wy;
            int64_t target;
            uint32_t travel = h - th;
            uint32_t pos;
            uint32_t off;

            if (ly_s < 0)
                ly_s = 0;
            target = (int64_t)ly_s - (int64_t)g_sb_drag_off;
            if (target < 0)
                target = 0;
            if (target > (int64_t)travel)
                target = (int64_t)travel;
            pos = (uint32_t)((uint64_t)target * g_sb_hist_count / travel);
            off = g_sb_hist_count - pos;
            if (off != g_view_off)
            {
                if (g_cursor_on && cursor_hide() != 0)
                    return -1;
                g_view_off = off;
                if (full_redraw() != 0)
                    return -1;
            }
        }
        return 0;
    }
    hit = scrollbar_hit(mx, my, &ly, NULL, NULL, NULL, NULL, NULL);
    (void)ly;
    if ((hit != 0) != (g_sb_hover != 0))
    {
        g_sb_hover = hit ? 1 : 0;
        return draw_scrollbar();
    }
    return 0;
}

int screen_pointer_button(int pressed, int mx, int my)
{
    uint32_t ly = 0;
    uint32_t x, w, h, ty, th;
    int hit;

    if (!pressed)
    {
        if (g_sb_dragging)
        {
            g_sb_dragging = 0;
            return draw_scrollbar();
        }
        return 0;
    }
    hit = scrollbar_hit(mx, my, &ly, &x, &w, &h, &ty, &th);
    if (!hit)
        return 0;
    if (ly >= ty && ly < ty + th)
    {
        g_sb_dragging = 1;
        g_sb_hover = 1;
        g_sb_drag_off = ly - ty;
        return draw_scrollbar();
    }
    if (g_sb_hist_count == 0)
        return 0;
    {
        int page = g_rows > 2 ? (int)(g_rows - 2u) : 1;

        if (ly < ty)
            return screen_scroll_by(page);
        return screen_scroll_by(-page);
    }
}

int cursor_hide(void)
{
    if (!g_cursor_on)
        return 0;
    g_cursor_on = 0;
    if (g_view_off > 0)
        return 0;
    return draw_cell(g_cx, g_cy);
}

int cursor_show(void)
{
    uint32_t h;
    uint32_t y;

    if (g_cursor_on || g_view_off > 0)
        return 0;
    if (g_cx >= g_cols || g_cy + 1 >= g_rows)
        return 0;
    h = g_cw >= 8 ? 2 * (g_cw / 8) : 2;
    if (h < 2)
        h = 2;
    if (h > g_ch)
        h = g_ch;
    y = cell_y(g_cy) + g_ch - h;
    /* 光标 x 按显示列折算（CJK 行近似，文档注明） */
    if (send_fill(terminal_row_px(g_cy, g_cx), y, g_cw, h, TERMINAL_FG) != 0)
        return -1;
    g_cursor_on = 1;
    return 0;
}

int full_redraw(void)
{
    uint32_t cy;
    int rc = 0;

    g_cursor_on = 0;
    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    /* 整个客户区只发一条 FILL 铺底，代替每行一条 FILL + 空行文本：
       消息数从 2×行数 降到 1+有字行数，避免一次性写满 cmd 管道 */
    if (g_ww > 0 && g_wh > 0)
    {
        if (send_fill(0, 0, g_ww, g_wh, TERMINAL_BG) != 0)
        {
            rc = -1;
            goto out;
        }
    }
    for (cy = 0; cy + 1 < g_rows; cy++)
    {
        if (draw_row_ex(cy, 0) != 0)
        {
            rc = -1;
            goto out;
        }
    }
    if (draw_status() != 0 || draw_scrollbar() != 0)
        rc = -1;
out:
    if (comp_end_frame(g_cmdfd) != 0)
        return -1;
    return rc;
}

/* 清屏快路径：一条整窗 FILL 代替逐行重画（full_redraw 会在 clear 时
   发近百条消息，阻塞写满 cmd 管道，表现为终端长时间无响应）。 */
int screen_clear(void)
{
    uint32_t y;
    uint32_t x;
    int rc = 0;

    for (y = 0; y < TERMINAL_MAX_ROWS; y++)
    {
        for (x = 0; x < TERMINAL_MAX_COLS; x++)
        {
            g_screen[y][x] = ' ';
            g_attr[y][x] = TERMINAL_FG;
        }
    }
    g_cx = 0;
    g_cy = 0;
    g_view_off = 0;
    g_cursor_on = 0;
    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    if (g_ww > 0 && g_wh > 0)
    {
        if (send_fill(0, 0, g_ww, g_wh, TERMINAL_BG) != 0)
        {
            rc = -1;
            goto out;
        }
    }
    if (draw_status() != 0 || draw_scrollbar() != 0)
        rc = -1;
out:
    if (comp_end_frame(g_cmdfd) != 0)
        return -1;
    return rc;
}

static void scroll_arrays(void)
{
    uint32_t y;
    uint32_t x;

    history_push(g_screen[0], g_attr[0]);
    for (y = 0; y + 2 < g_rows; y++)
    {
        for (x = 0; x < g_cols; x++)
            g_screen[y][x] = g_screen[y + 1][x];
        for (x = 0; x < TERMINAL_MAX_COLS; x++)
            g_attr[y][x] = g_attr[y + 1][x];
    }
    for (x = 0; x < g_cols; x++)
        g_screen[g_rows - 2][x] = ' ';
    for (x = 0; x < g_cols; x++)
        g_attr[g_rows - 2][x] = TERMINAL_FG;
}

int scroll_up(void)
{
    comp_scroll_t s;

    scroll_arrays();
    /* 直接让 compositor 在窗口后备缓冲里上滚一个字符行并清底，
       不再整屏 full_redraw（整屏重画会发数十帧，卡住事件循环） */
    s.x = 0;
    s.y = 0;
    s.w = g_cols * g_cw;
    s.h = (g_rows > 1) ? (g_rows - 1) * g_ch : 0;
    s.dy = g_ch;
    s.color = TERMINAL_BG;
    if (s.w == 0 || s.h == 0)
        return 0;
    if (comp_scroll_up(g_cmdfd, &s) != 0)
        return -1;
    return draw_scrollbar();
}

static void ansi_apply(void)
{
    int i;

    if (g_ansi_n == 0)
        g_ansi_fg = TERMINAL_FG;
    for (i = 0; i <= g_ansi_n && i < 8; i++)
    {
        int p = g_ansi_params[i];

        if (p == 0)
            g_ansi_fg = TERMINAL_FG;
        else if (p >= 30 && p <= 37)
            g_ansi_fg = g_ansi_pal[p - 30];
    }
}

static int ansi_csi_final(char ch);

static int ansi_feed(char ch)
{
    unsigned char c = (unsigned char)ch;

    if (g_ansi_st == 1)
    {
        if (c == '[')
        {
            g_ansi_st = 2;
            g_ansi_n = 0;
            g_ansi_params[0] = 0;
        }
        else
            g_ansi_st = 0;
        return 0;
    }
    if (c == '?' || c == '>' || c == '!')
        return 0; /* private CSI prefix: swallow and keep parsing */
    if (c >= '0' && c <= '9')
    {
        if (g_ansi_n < 8)
            g_ansi_params[g_ansi_n] =
                g_ansi_params[g_ansi_n] * 10 + (int)(c - '0');
        return 0;
    }
    if (c == ';')
    {
        if (g_ansi_n < 7)
        {
            g_ansi_n++;
            g_ansi_params[g_ansi_n] = 0;
        }
        return 0;
    }
    if (c == 'm')
        ansi_apply();
    else if (ansi_csi_final(c) != 0)
    {
        g_ansi_st = 0;
        return -1;
    }
    g_ansi_st = 0;
    return 0;
}

static int ansi_csi_final(char ch)
{
    unsigned char c = (unsigned char)ch;
    uint32_t y;
    uint32_t x;
    int p0;
    int k;

    if (c == 'J' && g_ansi_n == 0 && g_ansi_params[0] == 2)
    {
        for (y = 0; y < TERMINAL_MAX_ROWS; y++)
        {
            for (x = 0; x < TERMINAL_MAX_COLS; x++)
            {
                g_screen[y][x] = ' ';
                g_attr[y][x] = TERMINAL_FG;
            }
        }
        g_cx = 0;
        g_cy = 0;
        if (g_batch_active)
        {
            g_batch_scrolled = 1;
            return 0;
        }
        return full_redraw();
    }
    if (c == 'H')
    {
        int r = g_ansi_n >= 1 ? g_ansi_params[0] : 1;
        int col = g_ansi_n >= 2 ? g_ansi_params[1] : 1;

        if (r < 1)
            r = 1;
        if (col < 1)
            col = 1;
        if (cursor_hide() != 0)
            return -1;
        g_cy = (uint32_t)(r - 1);
        g_cx = (uint32_t)(col - 1);
        if (g_cy + 1 >= g_rows && g_rows >= 2)
            g_cy = g_rows - 2;
        if (g_cx >= g_cols && g_cols > 0)
            g_cx = g_cols - 1;
        return 0;
    }
    if (c == 'K')
    {
        if (g_cy + 1 >= g_rows)
            return 0;
        for (x = g_cx; x < g_cols; x++)
        {
            g_screen[g_cy][x] = ' ';
            g_attr[g_cy][x] = TERMINAL_FG;
        }
        if (g_batch_active)
        {
            if (g_cy < TERMINAL_MAX_ROWS)
                g_batch_dirty[g_cy] = 1;
            return 0;
        }
        if (g_cx >= g_cols)
            return 0;
        return send_fill(cell_x(g_cx), cell_y(g_cy),
                         (g_cols - g_cx) * g_cw, g_ch, TERMINAL_BG);
    }
    if (c == 'A' || c == 'B' || c == 'C' || c == 'D')
    {
        p0 = g_ansi_n == 0 ? 0 : g_ansi_params[0];
        k = p0 <= 0 ? 1 : p0;
        if (cursor_hide() != 0)
            return -1;
        if (c == 'A')
            g_cy = g_cy > (uint32_t)k ? g_cy - (uint32_t)k : 0;
        else if (c == 'B')
        {
            g_cy += (uint32_t)k;
            if (g_cy + 1 >= g_rows && g_rows >= 2)
                g_cy = g_rows - 2;
        }
        else if (c == 'C')
        {
            g_cx += (uint32_t)k;
            if (g_cx >= g_cols && g_cols > 0)
                g_cx = g_cols - 1;
        }
        else
            g_cx = g_cx > (uint32_t)k ? g_cx - (uint32_t)k : 0;
        return 0;
    }
    return 0;
}

static int terminal_putc_batch(char ch)
{
    if (ch == '\n')
    {
        g_cx = 0;
        g_cy++;
        if (g_cy + 1 >= g_rows)
        {
            g_cy = g_rows - 2;
            scroll_arrays();
            g_batch_scrolled = 1;
        }
        return 0;
    }
    if (ch == '\r')
    {
        g_cx = 0;
        return 0;
    }
    if (ch == '\b')
    {
        if (g_cx > 0)
        {
            g_cx--;
            g_screen[g_cy][g_cx] = ' ';
            g_attr[g_cy][g_cx] = TERMINAL_FG;
            if (g_cy < TERMINAL_MAX_ROWS)
                g_batch_dirty[g_cy] = 1;
        }
        return 0;
    }
    if (ch == 0 || (unsigned char)ch < 32)
        return 0;
    g_screen[g_cy][g_cx] = ch;
    g_attr[g_cy][g_cx] = g_ansi_fg;
    if (g_cy < TERMINAL_MAX_ROWS)
        g_batch_dirty[g_cy] = 1;
    g_cx++;
    if (g_cx >= g_cols)
    {
        g_cx = 0;
        g_cy++;
        if (g_cy + 1 >= g_rows)
        {
            g_cy = g_rows - 2;
            scroll_arrays();
            g_batch_scrolled = 1;
        }
    }
    return 0;
}

int terminal_batch_begin(void)
{
    if (g_batch_active)
        return 0;
    if (g_cursor_on)
    {
        if (cursor_hide() != 0)
            return -1;
    }
    g_batch_active = 1;
    g_batch_scrolled = 0;
    memset(g_batch_dirty, 0, sizeof(g_batch_dirty));
    return 0;
}

int terminal_batch_end(void)
{
    uint32_t cy;
    int any = 0;
    int rc = 0;

    if (!g_batch_active)
        return 0;
    g_batch_active = 0;
    if (g_batch_scrolled)
    {
        g_batch_scrolled = 0;
        memset(g_batch_dirty, 0, sizeof(g_batch_dirty));
        return full_redraw();
    }
    for (cy = 0; cy + 1 < g_rows && cy < TERMINAL_MAX_ROWS; cy++)
    {
        if (g_batch_dirty[cy] != 0)
        {
            any = 1;
            break;
        }
    }
    if (!any)
    {
        memset(g_batch_dirty, 0, sizeof(g_batch_dirty));
        return 0;
    }
    g_cursor_on = 0;
    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    for (cy = 0; cy + 1 < g_rows && cy < TERMINAL_MAX_ROWS; cy++)
    {
        if (g_batch_dirty[cy] == 0)
            continue;
        if (draw_row(cy) != 0)
        {
            rc = -1;
            break;
        }
    }
    memset(g_batch_dirty, 0, sizeof(g_batch_dirty));
    if (comp_end_frame(g_cmdfd) != 0)
        return -1;
    return rc;
}

static int screen_exit_scrollback(void)
{
    if (g_view_off == 0)
        return 0;
    g_view_off = 0;
    if (g_batch_active)
    {
        g_batch_scrolled = 1;
        return 0;
    }
    return full_redraw();
}

int terminal_putc(char ch)
{
    if (screen_exit_scrollback() != 0)
        return -1;
    /* ANSI 序列只在本地更新状态/网格，不打断当前输出批次 */
    if (g_ansi_st != 0)
        return ansi_feed(ch);
    if (ch == 0x1B)
    {
        g_ansi_st = 1;
        return 0;
    }
    if (g_batch_active)
        return terminal_putc_batch(ch);
    if (g_cursor_on)
    {
        g_cursor_on = 0;
        if (draw_cell(g_cx, g_cy) != 0)
            return -1;
    }
    if (ch == '\n')
    {
        g_cx = 0;
        g_cy++;
        if (g_cy + 1 >= g_rows)
        {
            g_cy = g_rows - 2;
            return scroll_up();
        }
        return 0;
    }
    if (ch == '\r')
    {
        g_cx = 0;
        return 0;
    }
    if (ch == '\b')
    {
        if (g_cx > 0)
        {
            g_cx--;
            g_screen[g_cy][g_cx] = ' ';
            g_attr[g_cy][g_cx] = TERMINAL_FG;
            if (send_fill(cell_x(g_cx), cell_y(g_cy),
                          g_cw, g_ch, TERMINAL_BG) != 0)
                return -1;
        }
        return 0;
    }
    if (ch == 0 || (unsigned char)ch < 32)
        return 0;
    g_screen[g_cy][g_cx] = ch;
    g_attr[g_cy][g_cx] = g_ansi_fg;
    if (draw_cell(g_cx, g_cy) != 0)
        return -1;
    g_cx++;
    if (g_cx >= g_cols)
    {
        g_cx = 0;
        g_cy++;
        if (g_cy + 1 >= g_rows)
        {
            g_cy = g_rows - 2;
            return scroll_up();
        }
    }
    return 0;
}

int terminal_puts(const char *s)
{
    int own = 0;

    if (!g_batch_active)
    {
        if (terminal_batch_begin() != 0)
            return -1;
        own = 1;
    }
    while (*s != '\0')
    {
        if (terminal_putc(*s++) != 0)
        {
            if (own)
                (void)terminal_batch_end();
            return -1;
        }
    }
    if (own && terminal_batch_end() != 0)
        return -1;
    return 0;
}

void terminal_reset(void)
{
    uint32_t y;
    uint32_t x;

    for (y = 0; y < TERMINAL_MAX_ROWS; y++)
    {
        for (x = 0; x < TERMINAL_MAX_COLS; x++)
        {
            g_screen[y][x] = ' ';
            g_attr[y][x] = TERMINAL_FG;
        }
    }
    g_cx = 0;
    g_cy = 0;
    g_mx = 0;
    g_my = 0;
    g_mbuttons = 0;
    g_sb_hist_head = 0;
    g_sb_hist_count = 0;
    g_view_off = 0;
    g_sb_dragging = 0;
    g_sb_drag_off = 0;
    g_sb_hover = 0;
    g_cursor_on = 0;
    g_tick = 0;
    g_last_toggle = 0;
    g_ansi_st = 0;
    g_ansi_fg = TERMINAL_FG;
    g_batch_active = 0;
    g_batch_scrolled = 0;
    memset(g_batch_dirty, 0, sizeof(g_batch_dirty));
}

static unsigned long terminal_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long)(ts.tv_sec * 1000L + ts.tv_nsec / 1000000L);
}

int screen_tick(int has_input)
{
    unsigned long now = terminal_now_ms();

    if (g_last_toggle == 0)
        g_last_toggle = now;
    if (has_input)
    {
        if (!g_cursor_on && cursor_show() != 0)
            return -1;
        g_last_toggle = now;
        return 0;
    }
    if (now - g_last_toggle >= 500UL)
    {
        int r = g_cursor_on ? cursor_hide() : cursor_show();

        if (r != 0)
            return -1;
        g_last_toggle = now;
    }
    return 0;
}
