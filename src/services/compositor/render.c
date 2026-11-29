#include "comp.h"
#include "widget.h"
#include "font.h"
#include <gfx/cursor.h>

#define COMP_TITLE_H 28 /* 未缩放标题栏高，实际乘 g_scale */
#define TASKBAR_H 28         /* 未缩放任务栏高，实际乘 g_scale */
#define DESK_STRIPE 0x00161B21u  /* 壁纸暗纹 */
#define TASKBAR_BG 0x002A2A30u   /* 任务栏底 */
#define TASKBTN_FACE 0x00383840u /* 任务栏按钮面 */

#define WINBTN_LABEL_MAX 10 /* 任务栏标签最多显示字符数 */

uint32_t *g_px;
uint32_t g_stride;
uint32_t g_width;
uint32_t g_height;
uint32_t g_scale = 1; /* 字号整数倍率：DPI>140 用 2x，上限 2 */
uint32_t g_phys_w_mm; /* 显示器物理宽（EDID，0=未知） */
uint32_t g_cx;
uint32_t g_cy;
uint32_t g_max_x;
uint32_t g_max_y;

/* 光标下像素保存区：erase 时恢复原像素，不涂底色 */
/* g_cursor_px/py 记录绘制位置：paint 同位重复调用直接返回，保证幂等 */
static uint32_t g_cursor_save[CURSOR_WIDTH * CURSOR_HEIGHT];
static int g_cursor_visible;
static uint32_t g_cursor_px;
static uint32_t g_cursor_py;

/* 帧缓冲与字号初始化：DPI>140 用 2x；无物理尺寸按高度保底；光标居中 */
void render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                 uint32_t phys_w_mm)
{
    g_px = px;
    g_stride = stride;
    g_width = w;
    g_height = h;
    g_phys_w_mm = phys_w_mm;
    g_scale = 1;
    if (g_phys_w_mm != 0 && g_width != 0)
    {
        if ((uint64_t)254 * (uint64_t)g_width >
            (uint64_t)1400 * (uint64_t)g_phys_w_mm)
            g_scale = 2;
    }
    else if (g_height >= 1600)
    {
        g_scale = 2;
    }
    g_cx = g_width / 2;
    g_cy = g_height / 2;
    /* 热点钳制：光标左上点在屏内即可，保证屏上每点都可点到 */
    g_max_x = g_width > 0 ? g_width - 1 : 0;
    g_max_y = g_height > 0 ? g_height - 1 : 0;
    /* 首屏铺底，避免 handshake 间隙显示显存残像 */
    {
        uint32_t x;
        uint32_t y;

        for (y = 0; y < g_height; y++)
        {
            for (x = 0; x < g_width; x++)
                g_px[(unsigned long)y * g_stride + x] = COMP_BG_RGB;
        }
    }
}

void cursor_paint(uint32_t cx, uint32_t cy, int erase)
{
    uint32_t i;
    uint32_t j;

    if (erase)
    {
        if (!g_cursor_visible)
            return;
        cx = g_cursor_px; /* 在绘制处恢复，与传入坐标无关 */
        cy = g_cursor_py;
        for (j = 0; j < CURSOR_HEIGHT; j++)
        {
            uint32_t at;

            if (cy + j >= g_height)
                break;
            for (i = 0; i < CURSOR_WIDTH; i++)
            {
                if (cx + i >= g_width)
                    break;
                at = (unsigned long)(cy + j) * g_stride + cx + i;
                g_px[at] = g_cursor_save[j * CURSOR_WIDTH + i];
            }
        }
        g_cursor_visible = 0;
        return;
    }
    if (g_cursor_visible)
    {
        if (cx == g_cursor_px && cy == g_cursor_py)
            return;                                /* 已画在此处，保存区仍有效 */
        cursor_paint(g_cursor_px, g_cursor_py, 1); /* 先清旧处再画新处 */
    }
    for (j = 0; j < CURSOR_HEIGHT; j++)
    {
        uint32_t at;
        uint32_t c;

        if (cy + j >= g_height)
            break;
        for (i = 0; i < CURSOR_WIDTH; i++)
        {
            if (cx + i >= g_width)
                break;
            at = (unsigned long)(cy + j) * g_stride + cx + i;
            g_cursor_save[j * CURSOR_WIDTH + i] = g_px[at];
            c = CURSOR[j * CURSOR_WIDTH + i];
            if (c != 0)
                g_px[at] = c;
        }
    }
    g_cursor_px = cx;
    g_cursor_py = cy;
    g_cursor_visible = 1;
}

/* 任务栏高（像素） */
uint32_t taskbar_h(void)
{
    return TASKBAR_H * g_scale;
}

void clear_screen(void)
{
    g_cursor_visible = 0; /* 整屏重写，保存区失效 */
    paint_desktop_rect(0, 0, g_width, g_height);
}

uint32_t clamp_u32(int v, uint32_t max)
{
    if (v < 0)
        return 0;
    if ((uint32_t)v > max)
        return max;
    return (uint32_t)v;
}

/* 指定裁剪区画实心矩形（坐标为屏坐标；按钮/窗框组件共用） */
void comp_fill_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t color, const comp_rect_t *clip)
{
    uint32_t i;
    uint32_t j;
    uint32_t x0 = x < clip->x ? clip->x : x;
    uint32_t y0 = y < clip->y ? clip->y : y;
    uint32_t x1 = x + w > clip->x + clip->w ? clip->x + clip->w : x + w;
    uint32_t y1 = y + h > clip->y + clip->h ? clip->y + clip->h : y + h;

    if (x1 <= x0 || y1 <= y0)
        return;
    if (x0 >= g_width || y0 >= g_height)
        return;
    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
    for (j = y0; j < y1; j++)
    {
        for (i = x0; i < x1; i++)
            g_px[(unsigned long)j * g_stride + i] = color;
    }
}

/* 窗口内裁剪画实心矩形（当前服务窗口 g_curw） */
void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    if (g_curw == NULL)
        return;
    comp_fill_clip(x, y, w, h, color, &g_curw->win);
}

/* 在指定裁剪区画一个字形（按 g_scale 放大；按钮/窗框组件共用） */
void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     uint32_t bg, const comp_rect_t *clip)
{
    const uint8_t *g = comp_font_glyph(ch);
    uint32_t r;
    uint32_t c;
    uint32_t sx;
    uint32_t sy;

    for (r = 0; r < COMP_FONT_H; r++)
    {
        uint8_t bits = g[r];

        for (sy = 0; sy < g_scale; sy++)
        {
            uint32_t py = y + r * g_scale + sy;

            if (py < clip->y || py >= clip->y + clip->h || py >= g_height)
                continue;
            for (c = 0; c < COMP_FONT_W; c++)
            {
                uint32_t color =
                    (bits & (0x80u >> c)) ? fg : bg;

                for (sx = 0; sx < g_scale; sx++)
                {
                    uint32_t px = x + c * g_scale + sx;

                    if (px < clip->x || px >= clip->x + clip->w ||
                        px >= g_width)
                        continue;
                    g_px[(unsigned long)py * g_stride + px] = color;
                }
            }
        }
    }
}

/* 在窗口内画一个字形（按 g_scale 放大，裁剪到当前服务窗口） */
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg, uint32_t bg)
{
    if (g_curw == NULL)
        return;
    comp_glyph_clip(x, y, ch, fg, bg, &g_curw->win);
}

/* 任务栏 term 按钮区（屏坐标）；矮屏无任务栏时 w=h=0 */
static void taskbtn_rect(comp_rect_t *r)
{
    uint32_t bh = taskbar_h();
    uint32_t bw;
    uint32_t bh2;

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (g_height <= bh)
        return;
    bw = (uint32_t)(4 * COMP_FONT_W + 12) * g_scale;
    bh2 = bh > 8 * g_scale ? bh - 8 * g_scale : bh;
    r->x = 4 * g_scale;
    r->y = g_height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    r->w = bw;
    r->h = bh2;
}

/* 点是否落在任务栏 term 钮内 */
int in_taskbtn(uint32_t x, uint32_t y)
{
    comp_rect_t b;

    taskbtn_rect(&b);
    if (b.w == 0)
        return 0;
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

/* 第 n 个窗口按钮区（按 z 序排列，跟在启动钮后面） */
void winbtn_rect(int n, comp_rect_t *r)
{
    comp_rect_t launch;
    uint32_t bw;
    uint32_t bh;

    taskbtn_rect(&launch);
    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (launch.w == 0)
        return;
    bw = (uint32_t)(WINBTN_LABEL_MAX * COMP_FONT_W + 12) * g_scale;
    bh = launch.h;
    r->x = launch.x + launch.w + 4 * g_scale +
            (uint32_t)n * (bw + 4 * g_scale);
    r->y = launch.y;
    r->w = bw;
    r->h = bh;
    if (r->x + r->w > g_width)
    {
        r->w = 0;
        r->h = 0;
    }
}

/* 点落在第几个窗口按钮上（z 序 n），-1=不在任一上 */
int winbtn_at(uint32_t x, uint32_t y)
{
    int zi;

    for (zi = 0; zi < g_nwin; zi++)
    {
        comp_rect_t b;

        winbtn_rect(zi, &b);
        if (b.w != 0 && x >= b.x && x < b.x + b.w && y >= b.y &&
            y < b.y + b.h)
            return zi;
    }
    return -1;
}

/* 任务栏按钮行：启动钮 + 每窗一钮（统一走全局按钮组件） */
void paint_taskbar(void)
{
    comp_rect_t r;
    button_t b;
    int zi;

    taskbtn_rect(&r);
    if (r.w != 0)
    {
        /* 无空槽则灰显，点之不重开 */
        int full = (g_nwin >= COMP_MAX_WIN);

        btn_init(&b, &r, BTN_ICON_TEXT, "term", BTN_STYLE_TASKBAR);
        b.base = full ? TASKBAR_BG : TASKBTN_FACE;
        b.fg = full ? COMP_DIM_FG : COMP_FG_RGB;
        btn_set_state(&b, btn_hit(&b, g_cx, g_cy), g_spawn_armed, full);
        btn_paint(&b);
    }
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = win_at(g_z[zi]);

        if (w == NULL)
            continue;
        winbtn_rect(zi, &r);
        if (r.w == 0)
            break;
        btn_init(&b, &r, BTN_ICON_TEXT, w->title, BTN_STYLE_TASKBAR);
        if (w->focused)
        {
            b.base = COMP_TITLE_ACTIVE;
            b.fg = COMP_FG_RGB;
        }
        else if (w->minimized)
        {
            b.base = TASKBAR_BG;
            b.fg = 0x00777777u;
            b.muted = 1;
        }
        else
        {
            b.base = TASKBAR_BG;
            b.fg = COMP_DIM_FG;
        }
        btn_set_state(&b, btn_hit(&b, g_cx, g_cy), 0, 0);
        btn_paint(&b);
    }
}

/* 只重画任务栏条：悬停反馈用，不碰桌面其余部分 */
void repaint_taskbar(void)
{
    uint32_t bh = taskbar_h();

    if (g_height <= bh)
        return;
    cursor_paint(g_cx, g_cy, 1);
    paint_desktop_rect(0, g_height - bh, g_width, bh);
    paint_taskbar();
    cursor_paint(g_cx, g_cy, 0);
}

/* 重画桌面区（壁纸条纹 + 任务栏底）：不碰光标，调用方先藏光标 */
void paint_desktop_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    comp_rect_t scr;
    comp_rect_t clip;
    uint32_t bh;
    uint32_t by;
    uint32_t ry0;
    uint32_t ry1;
    uint32_t j;

    scr.x = 0;
    scr.y = 0;
    scr.w = g_width;
    scr.h = g_height;
    /* 壁纸：底色 + 每 8 像素一条暗纹 */
    comp_fill_clip(x, y, w, h, COMP_BG_RGB, &scr);
    for (j = (y + 7) / 8 * 8; j < y + h && j < g_height; j += 8)
        comp_fill_clip(x, j, w, 1, DESK_STRIPE, &scr);
    /* 任务栏（屏底）；矮屏跳过 */
    bh = taskbar_h();
    if (g_height <= bh || y >= g_height)
        return;
    by = g_height - bh;
    ry0 = y > by ? by : by;
    ry1 = y + h < g_height ? y + h : g_height;
    if (ry1 <= ry0)
        return;
    clip.x = x;
    clip.y = ry0;
    clip.w = w;
    clip.h = ry1 - ry0;
    comp_fill_clip(x, ry0, w, ry1 - ry0, TASKBAR_BG, &clip);
}

/* 标题栏高（像素，未缩放部分乘 g_scale 使用） */
uint32_t title_h(void)
{
    return COMP_TITLE_H * g_scale;
}

/* 执行客户端 FILL 命令（窗口相对坐标） */
void exec_fill(const uint8_t *p)
{
    uint32_t x = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    uint32_t y = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                 ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    uint32_t w = (uint32_t)p[8] | ((uint32_t)p[9] << 8) |
                 ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
    uint32_t h = (uint32_t)p[12] | ((uint32_t)p[13] << 8) |
                 ((uint32_t)p[14] << 16) | ((uint32_t)p[15] << 24);
    uint32_t color = (uint32_t)p[16] | ((uint32_t)p[17] << 8) |
                     ((uint32_t)p[18] << 16) | ((uint32_t)p[19] << 24);

    if (g_curw == NULL || g_curw->minimized)
        return;
    cursor_paint(g_cx, g_cy, 1); /* 先藏光标，FILL 可能盖住它 */
    comp_fill(g_curw->win.x + x, g_curw->win.y + y, w, h, color);
    cursor_paint(g_cx, g_cy, 0); /* FILL 后重存：若已同位显示则无操作 */
}

/* 执行客户端 TEXT 命令（窗口相对坐标） */
void exec_text(const uint8_t *p, unsigned long len)
{
    uint32_t x;
    uint32_t y;
    uint32_t color;
    unsigned long n;
    unsigned long i;

    if (len < 14)
        return;
    x = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    y = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
        ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    color = (uint32_t)p[8] | ((uint32_t)p[9] << 8) |
            ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
    n = (unsigned long)p[12] | ((unsigned long)p[13] << 8);
    if (14 + n > len)
        return;
    if (g_curw == NULL || g_curw->minimized)
        return;
    cursor_paint(g_cx, g_cy, 1); /* 先藏光标，文本可能盖住它 */
    for (i = 0; i < n; i++)
        comp_glyph(g_curw->win.x + x + (uint32_t)(i * COMP_FONT_W * g_scale),
                   g_curw->win.y + y, (char)p[14 + i], color, COMP_BG_RGB);
    cursor_paint(g_cx, g_cy, 0); /* 文本后重存：若已同位显示则无操作 */
}
