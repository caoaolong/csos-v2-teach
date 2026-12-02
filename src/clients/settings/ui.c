#include "settings.h"
#include <stdio.h>
#include <errno.h>

/* 绘制：标题栏 + 分辨率候选行（cw_row 单选样式）+ 应用钮 + 状态行。
 * 候选表与 bochs 开机表对齐；驱动按显存 veto（ENOMEM 时状态行明示）。 */

uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww;
uint32_t g_wh;
uint32_t g_cols;
uint32_t g_rows;
uint32_t g_cw = COMP_FONT_W;
uint32_t g_ch = COMP_FONT_H;

long g_sel = 0;
char g_status[128];
int g_nrows = 0;

/* 应用钮命中区（paint 时记录，click 据此路由） */
static uint32_t g_apply_x0;
static uint32_t g_apply_y0;
static uint32_t g_apply_x1;
static uint32_t g_apply_y1;

static const uint32_t g_modes[][2] = {
    {1920, 1080},
    {1600, 900},
    {1280, 1024},
    {1280, 720},
    {1024, 768},
    {800, 600},
};
#define SET_NMODES_ARR (sizeof(g_modes) / sizeof(g_modes[0]))
/* 编译期核对：候选档数须与 settings.h 的 SET_NMODES 一致 */
typedef char set_nmodes_check[(SET_NMODES_ARR == SET_NMODES) ? 1 : -1];

void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    (void)send_fill(x, y, w, h, color);
}

void cw_text(uint32_t x, uint32_t y, uint32_t color,
             const char *s, unsigned long n)
{
    (void)send_text(x, y, color, s, n);
}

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
    uint8_t p[14 + 64];
    unsigned long i;

    if (n > 64)
        n = 64;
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

/* u32 转十进制（栈缓冲，调用方保证 12B） */
static unsigned long put_dec(char *out, uint32_t v)
{
    char rev[10];
    unsigned long n = 0;
    int ni = 0;

    if (v == 0)
        rev[ni++] = '0';
    while (v > 0)
    {
        rev[ni++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ni > 0)
        out[n++] = rev[--ni];
    return n;
}

static int draw_header(void)
{
    cw_panel_t p;

    cw_panel_init(&p, 0, 0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = 0x002A2A32u;
    p.hi = 0x00404048u;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    return send_text(4, 0, 0x00E8E8E8u, "Display", 7);
}

static int draw_modes(uint32_t y0)
{
    unsigned long i;

    for (i = 0; i < SET_NMODES; i++)
    {
        cw_row_t r;
        char label[32];
        unsigned long n = 0;
        int cur;

        cw_row_init(&r, 0, y0 + (uint32_t)i * g_ch, g_ww, g_ch,
                    (uint8_t)g_cw, (uint8_t)g_ch);
        r.icon_bg = SET_BG;
        label[n++] = (i == (unsigned long)g_sel) ? '*' : ' ';
        label[n++] = ' ';
        n += put_dec(label + n, g_modes[i][0]);
        label[n++] = 'x';
        n += put_dec(label + n, g_modes[i][1]);
        cur = (g_modes[i][0] == g_ww && g_modes[i][1] == g_wh);
        r.text = label;
        r.sub = cur ? "(current)" : NULL;
        r.fg = cur ? 0x0066CCFFu : 0x00E8E8E8u;
        r.state = (i == (unsigned long)g_sel) ? CW_ROW_SELECTED
                                              : CW_ROW_IDLE;
        cw_row_paint(&r);
        /* label 是栈缓冲：paint 内同步消费，返回即失效无妨 */
        (void)cur;
    }
    return 0;
}

static int draw_apply(uint32_t y0)
{
    cw_panel_t p;
    uint32_t bw = 12 * g_cw;
    uint32_t bh = g_ch;
    uint32_t bx = 4;

    if (bx + bw > g_ww)
        bw = g_ww > bx ? g_ww - bx : 0;
    cw_panel_init(&p, bx, y0, bw, bh, (uint8_t)g_cw);
    p.base = 0x00353540u;
    p.border = 0x00111118u;
    p.hi = 0x00404048u;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    g_apply_x0 = bx;
    g_apply_y0 = y0;
    g_apply_x1 = bx + bw;
    g_apply_y1 = y0 + bh;
    {
        const char *t = "Apply";
        unsigned long n = 0;

        while (t[n] != '\0')
            n++;
        {
            uint32_t tx = bx + (bw > n * g_cw ? (bw - n * g_cw) / 2 : 0);

            cw_text(tx, y0, 0x00FFFFFFu, t, n);
        }
    }
    return 0;
}

static int draw_status(uint32_t y0)
{
    cw_panel_t p;
    unsigned long n = 0;

    cw_panel_init(&p, 0, y0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = 0x002A2A32u;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    while (g_status[n] != '\0' && n + 1 < sizeof(g_status))
        n++;
    if (n == 0)
        return 0;
    return send_text(4, y0, 0x00888888u, g_status, n);
}

/* 内容行号：0=标题，1..N=候选，N+1=应用，N+2=状态 */
long ui_row_at(int cy)
{
    long r;

    if (cy < 0 || g_ch == 0)
        return -1;
    r = (long)((uint32_t)cy / g_ch);
    if (r < 0 || r > (long)SET_NMODES + 2)
        return -1;
    return r;
}

int ui_apply_at(int cx, int cy)
{
    uint32_t ux = (uint32_t)(cx < 0 ? 0 : cx);
    uint32_t uy = (uint32_t)(cy < 0 ? 0 : cy);

    return ux >= g_apply_x0 && ux < g_apply_x1 && uy >= g_apply_y0 &&
           uy < g_apply_y1;
}

int ui_do_apply(void)
{
    long r;

    if (g_sel < 0 || g_sel >= (long)SET_NMODES)
        return -1;
    r = modeset(g_modes[g_sel][0], g_modes[g_sel][1]);
    if (r == 0)
    {
        const char *m = "ok, rebuilding...";
        unsigned long i = 0;

        while (m[i] != '\0' && i + 1 < sizeof(g_status))
        {
            g_status[i] = m[i];
            i++;
        }
        g_status[i] = '\0';
        printf("settings: modeset %ux%u ok\n",
               g_modes[g_sel][0], g_modes[g_sel][1]);
        return 0;
    }
    {
        const char *m;

        if (errno == ENOMEM)
            m = "too big for video memory";
        else if (errno == ENODEV)
            m = "no modeset backend";
        else if (errno == EIO)
            m = "hardware refused";
        else
            m = "bad mode";
        {
            unsigned long i = 0;

            while (m[i] != '\0' && i + 1 < sizeof(g_status))
            {
                g_status[i] = m[i];
                i++;
            }
            g_status[i] = '\0';
        }
        printf("settings: modeset %ux%u failed errno=%d\n",
               g_modes[g_sel][0], g_modes[g_sel][1], errno);
        return 0; /* 留状态行展示，不重连 */
    }
}

int full_redraw(void)
{
    uint32_t y0;

    if (g_rows < 4)
        return -1;
    g_nrows = (int)SET_NMODES + 1;
    if (send_fill(0, 0, g_ww, g_wh, SET_BG) != 0)
        return -1;
    if (draw_header() != 0)
        return -1;
    y0 = g_ch;
    if (draw_modes(y0) != 0)
        return -1;
    if (draw_apply(y0 + (uint32_t)SET_NMODES * g_ch + g_ch / 2) != 0)
        return -1;
    if (draw_status((g_rows - 1) * g_ch) != 0)
        return -1;
    return 0;
}
