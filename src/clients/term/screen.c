#include "term.h"
#include <stdio.h>
#include <errno.h>

/* 网格 backing 与窗口几何：内容永远左上起排，留白只出现在右/下 */

uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww; /* 窗口像素宽 */
uint32_t g_wh; /* 窗口像素高 */
uint32_t g_cols;
uint32_t g_rows; /* 含底行状态行 */
uint32_t g_cx;
uint32_t g_cy;
uint32_t g_cw = COMP_FONT_W; /* 单元格像素宽 = 8*scale */
uint32_t g_ch = COMP_FONT_H; /* 单元格像素高 = 16*scale */
uint32_t g_ox;               /* 恒 0：左上对齐，不居中 */
uint32_t g_oy;

char g_screen[TERM_MAX_ROWS][TERM_MAX_COLS];

int g_mx; /* 状态行用的鼠标位置 */
int g_my;
uint32_t g_mbuttons;
uint32_t g_focused; /* compositor 告知的焦点状态 */

/* 最小 ANSI（SGR 前景色）：输出经 term_putc 过状态机，颜色逐格存入 g_attr */
static const uint32_t g_ansi_pal[8] = {
    0x00000000u, /* 30 黑 */
    0x00E05555u, /* 31 红 */
    0x0055DD55u, /* 32 绿 */
    0x00DDBB33u, /* 33 黄 */
    0x006666EEu, /* 34 蓝 */
    0x00CC66CCu, /* 35 品红 */
    0x0055CCCCu, /* 36 青 */
    0x00E8E8E8u, /* 37 白（=TERM_FG） */
};
uint32_t g_attr[TERM_MAX_ROWS][TERM_MAX_COLS];
uint32_t g_ansi_fg;
int g_ansi_st; /* 0 普通 1 见ESC 2 CSI 参数中 */
int g_ansi_params[8];
int g_ansi_n;

int g_cursor_on;
unsigned long g_tick;
unsigned long g_last_toggle;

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
    uint8_t p[14 + TERM_MAX_COLS];
    unsigned long i;

    if (n > TERM_MAX_COLS)
        n = TERM_MAX_COLS;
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

/* 网格转窗口像素 */
uint32_t cell_x(uint32_t cx)
{
    return g_ox + cx * g_cw;
}

uint32_t cell_y(uint32_t cy)
{
    return g_oy + cy * g_ch;
}

int draw_cell(uint32_t cx, uint32_t cy)
{
    if (cx >= g_cols || cy + 1 >= g_rows)
        return 0;
    /* 透明字形：先铺格底再写字，否则旧像素残留 */
    if (send_fill(cell_x(cx), cell_y(cy), g_cw, g_ch, TERM_BG) != 0)
        return -1;
    return send_text(cell_x(cx), cell_y(cy), g_attr[cy][cx],
                     &g_screen[cy][cx], 1);
}

/* 同色连段合并为一次 TEXT：先整行铺底（透明字形语义要求） */
int draw_row(uint32_t cy)
{
    uint32_t x = 0;

    if (cy + 1 >= g_rows)
        return 0;
    if (send_fill(cell_x(0), cell_y(cy), g_cols * g_cw, g_ch, TERM_BG) != 0)
        return -1;
    while (x < g_cols)
    {
        uint32_t c = g_attr[cy][x];
        uint32_t n = 1;

        while (x + n < g_cols && g_attr[cy][x + n] == c)
            n++;
        if (send_text(cell_x(x), cell_y(cy), c,
                      &g_screen[cy][x], n) != 0)
            return -1;
        x += n;
    }
    return 0;
}

int draw_status(void)
{
    char buf[TERM_MAX_COLS];
    unsigned long n = 0;
    int v;
    char num[12];
    int ni;
    int i;

    if (g_rows == 0)
        return 0;
    /* 状态行：mouse <x>,<y> btns */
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
                  g_ch, TERM_BG) != 0)
        return -1;
    for (i = 0; (unsigned long)i < n; i += TERM_MAX_COLS)
    {
        unsigned long m = n - (unsigned long)i;

        if (m > TERM_MAX_COLS)
            m = TERM_MAX_COLS;
        if (send_text(cell_x(0) + (uint32_t)((unsigned long)i * g_cw),
                      cell_y(g_rows - 1), TERM_DIM_FG,
                      buf + i, m) != 0)
            return -1;
    }
    return 0;
}

int cursor_hide(void)
{
    if (!g_cursor_on)
        return 0;
    g_cursor_on = 0;
    return draw_cell(g_cx, g_cy);
}

int cursor_show(void)
{
    uint32_t h;
    uint32_t y;

    if (g_cursor_on)
        return 0;
    if (g_cx >= g_cols || g_cy + 1 >= g_rows)
        return 0;
    h = g_cw >= 8 ? 2 * (g_cw / 8) : 2;
    if (h < 2)
        h = 2;
    if (h > g_ch)
        h = g_ch;
    y = cell_y(g_cy) + g_ch - h;
    if (send_fill(cell_x(g_cx), y, g_cw, h, TERM_FG) != 0)
        return -1;
    g_cursor_on = 1;
    return 0;
}

int full_redraw(void)
{
    uint32_t cy;
    uint32_t rx;
    uint32_t bw;

    g_cursor_on = 0; /* 整屏重写，光标条已失效 */
    /* 只清网格之外的余白条带（右/下不满一格处）：文本区由逐行重画
     * 完全覆盖，无需先整屏清黑（清黑是拖动闪烁的主因） */
    rx = cell_x(g_cols);
    bw = cell_y(g_rows);
    if (g_ww > 0 && rx < g_ww)
    {
        if (send_fill(rx, 0, g_ww - rx, g_wh, TERM_BG) != 0)
            return -1;
    }
    if (g_wh > 0 && bw < g_wh)
    {
        if (send_fill(0, bw, g_ww, g_wh - bw, TERM_BG) != 0)
            return -1;
    }
    for (cy = 0; cy + 1 < g_rows; cy++)
    {
        if (draw_row(cy) != 0)
            return -1;
    }
    return draw_status();
}

void scroll_up(void)
{
    uint32_t y;
    uint32_t x;

    for (y = 0; y + 2 < g_rows; y++)
    {
        for (x = 0; x < g_cols; x++)
            g_screen[y][x] = g_screen[y + 1][x];
        for (x = 0; x < TERM_MAX_COLS; x++)
            g_attr[y][x] = g_attr[y + 1][x];
    }
    for (x = 0; x < g_cols; x++)
        g_screen[g_rows - 2][x] = ' ';
    for (x = 0; x < TERM_MAX_COLS; x++)
        g_attr[g_rows - 2][x] = TERM_FG;
}

/* SGR 应用：0 复位，30-37 置前景；1 加粗等多余属性暂忽略 */
static void ansi_apply(void)
{
    int i;

    if (g_ansi_n == 0)
        g_ansi_fg = TERM_FG;
    for (i = 0; i <= g_ansi_n && i < 8; i++)
    {
        int p = g_ansi_params[i];

        if (p == 0)
            g_ansi_fg = TERM_FG;
        else if (p >= 30 && p <= 37)
            g_ansi_fg = g_ansi_pal[p - 30];
    }
}

/* ESC 序列消费：恒吞掉（不落屏不占光标），未知序列直接丢弃 */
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

/* CSI 收尾（SGR 之外）：2J 整屏清、H 定位、K 行清、A/B/C/D 移动 */
static int ansi_csi_final(char ch)
{
    unsigned char c = (unsigned char)ch;
    uint32_t y;
    uint32_t x;
    int p0;
    int k;

    if (c == 'J' && g_ansi_n == 0 && g_ansi_params[0] == 2)
    {
        /* 2J：整屏清 + home；行编辑状态当时必为空（仅外部程序能发出 ESC） */
        for (y = 0; y < TERM_MAX_ROWS; y++)
        {
            for (x = 0; x < TERM_MAX_COLS; x++)
            {
                g_screen[y][x] = ' ';
                g_attr[y][x] = TERM_FG;
            }
        }
        g_cx = 0;
        g_cy = 0;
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
        /* EL：清自光标至行尾（含光标格） */
        if (g_cy + 1 >= g_rows)
            return 0;
        for (x = g_cx; x < g_cols; x++)
        {
            g_screen[g_cy][x] = ' ';
            g_attr[g_cy][x] = TERM_FG;
        }
        if (g_cx >= g_cols)
            return 0;
        return send_fill(cell_x(g_cx), cell_y(g_cy),
                         (g_cols - g_cx) * g_cw, g_ch, TERM_BG);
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

int term_putc(char ch)
{
    if (g_ansi_st != 0)
        return ansi_feed(ch);
    if (ch == 0x1B)
    {
        g_ansi_st = 1;
        return 0;
    }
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
            scroll_up();
            return full_redraw();
        }
        return 0;
    }
    if (ch == '\b')
    {
        if (g_cx > 0)
        {
            g_cx--;
            g_screen[g_cy][g_cx] = ' ';
            g_attr[g_cy][g_cx] = TERM_FG;
            if (send_fill(cell_x(g_cx), cell_y(g_cy),
                          g_cw, g_ch, TERM_BG) != 0)
                return -1;
        }
        return 0;
    }
    if (ch == 0 || ch < 32)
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
            scroll_up();
            return full_redraw();
        }
    }
    return 0;
}

int term_puts(const char *s)
{
    while (*s != '\0')
    {
        if (term_putc(*s++) != 0)
            return -1;
    }
    return 0;
}

void term_reset(void)
{
    uint32_t y;
    uint32_t x;

    for (y = 0; y < TERM_MAX_ROWS; y++)
    {
        for (x = 0; x < TERM_MAX_COLS; x++)
        {
            g_screen[y][x] = ' ';
            g_attr[y][x] = TERM_FG;
        }
    }
    g_cx = 0;
    g_cy = 0;
    g_mx = 0;
    g_my = 0;
    g_mbuttons = 0;
    g_line_len = 0;
    g_cur = 0;
    g_vis_len = 0;
    g_lsx = 0;
    g_lsy = 0;
    g_hist_idx = -1;
    g_cursor_on = 0;
    g_last_toggle = g_tick;
    g_shift = 0;
    g_ctrl = 0;
    g_ansi_st = 0;
    g_ansi_fg = TERM_FG;
}

/* 空闲节拍：有输入保持实心可见并重启周期，否则按节拍闪烁。返回 0 正常，-1 需重连 */
int screen_tick(int has_input)
{
    g_tick++;
    if (has_input)
    {
        /* 有输入：保持实心可见，重启闪烁周期 */
        if (!g_cursor_on && cursor_show() != 0)
            return -1;
        g_last_toggle = g_tick;
        return 0;
    }
    if (g_tick - g_last_toggle >= CURSOR_BLINK_TICKS)
    {
        int r = g_cursor_on ? cursor_hide() : cursor_show();

        if (r != 0)
            return -1;
        g_last_toggle = g_tick;
    }
    return 0;
}
