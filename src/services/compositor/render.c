#include "comp.h"
#include "cursor.h"
#include "widget.h"
#include "font.h"
#include <stdio.h>
#include <stdlib.h>

#define COMP_TITLE_H 28 /* 未缩放标题栏高，实际乘 g_scale */
#define TASKBAR_H 28         /* 未缩放任务栏高，实际乘 g_scale */
#define DESK_STRIPE 0x00161B21u  /* 壁纸暗纹 */
#define TASKBAR_BG 0x002A2A30u   /* 任务栏底 */
#define TASKBTN_FACE 0x00383840u /* 任务栏按钮面 */

#define WINBTN_LABEL_W 10 /* 默认标签宽（字符数） */
#define WINBTN_LABEL_MINW 44 /* 收窄下限（约 4 个字符），再多就显示不下 */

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

/* 双缓冲合成：平时只画后备缓冲，主循环收尾一次搬运上屏。
 * malloc 失败则回退直写（g_px 即显存），present_frame 为空操作。 */
uint32_t *g_front;
static uint32_t *g_back;
static int g_doublebuf;
int g_dirty; /* 本轮有绘制：主循环收尾需 present */

/* 可见区裁剪工作区：放 bss（用户栈仅一页）；单线程，调用方即算即用 */
#define CLIP_RECTS_MAX 64

static comp_rect_t g_clip_a[CLIP_RECTS_MAX];
static comp_rect_t g_clip_b[CLIP_RECTS_MAX];

/* 光标下像素保存区与绘制已移入 cursor.c（热点偏移、多形状） */

/* 帧缓冲与字号初始化：DPI>140 用 2x；无物理尺寸按高度保底；光标居中 */
void render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                 uint32_t phys_w_mm)
{
    uint64_t npx;

    g_front = px; /* 显存：只在 present 时写入 */
    g_stride = stride;
    g_width = w;
    g_height = h;
    npx = (uint64_t)stride * (uint64_t)h;
    /* 合成内存：失败则回退直写显存（行为与原来一致） */
    if (npx != 0 && npx <= 64 * 1024 * 1024)
    {
        g_back = (uint32_t *)malloc((unsigned long)(npx * 4));
        if (g_back != NULL)
        {
            g_doublebuf = 1;
            printf("compositor: double buffer %uKB\n",
                   (unsigned)(npx * 4 / 1024));
        }
    }
    if (!g_doublebuf)
        g_back = NULL;
    g_px = g_doublebuf ? g_back : g_front;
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
    cursor_init(); /* 默认箭头、不可见 */
    /* 热点钳制：指针点（热点）在屏内即可，保证屏上每点都可点到 */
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
        g_dirty = 1; /* 首帧：主循环收尾搬运上屏 */
    }
}

/* 脏了就整帧搬运上屏；主循环收尾调用，一轮最多一次 */
void present_frame(void)
{
    unsigned long n;
    unsigned long i;

    if (!g_dirty)
        return;
    g_dirty = 0;
    if (!g_doublebuf || g_front == NULL || g_px == g_front)
        return;
    n = (unsigned long)g_stride * g_height;
    for (i = 0; i < n; i++)
        g_front[i] = g_px[i];
}

/* 任务栏高（像素） */
uint32_t taskbar_h(void)
{
    return TASKBAR_H * g_scale;
}

void clear_screen(void)
{
    cursor_invalidate(); /* 整屏重写，保存区失效 */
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
    g_dirty = 1; /* 落笔即脏，主循环收尾统一上屏 */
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

    g_dirty = 1; /* 落笔即脏，主循环收尾统一上屏 */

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

/* 块搬移（屏坐标）：逐行搬运，重叠安全；调用方保证源有效（顶窗拖动） */
void blit_rect(uint32_t sx, uint32_t sy, uint32_t w, uint32_t h,
               uint32_t dx, uint32_t dy)
{
    uint32_t i;
    uint32_t j;
    int rtl;

    if (w == 0 || h == 0)
        return;
    if (sx >= g_width || sy >= g_height || dx >= g_width || dy >= g_height)
        return;
    if (sx + w > g_width)
        w = g_width - sx;
    if (sy + h > g_height)
        h = g_height - sy;
    if (dx + w > g_width)
        w = g_width - dx;
    if (dy + h > g_height)
        h = g_height - dy;
    if (w == 0 || h == 0)
        return;
    g_dirty = 1; /* 落笔即脏，主循环收尾统一上屏 */
    rtl = (dx > sx);
    if (dy > sy || (dy == sy && rtl))
    {
        /* 自下而上；同行右移时再自右而左 */
        for (j = h; j-- > 0;)
        {
            unsigned long s =
                (unsigned long)(sy + j) * g_stride + sx;
            unsigned long d =
                (unsigned long)(dy + j) * g_stride + dx;

            if (rtl)
            {
                for (i = w; i-- > 0;)
                    g_px[d + i] = g_px[s + i];
            }
            else
            {
                for (i = 0; i < w; i++)
                    g_px[d + i] = g_px[s + i];
            }
        }
    }
    else
    {
        for (j = 0; j < h; j++)
        {
            unsigned long s = (unsigned long)(sy + j) * g_stride + sx;
            unsigned long d = (unsigned long)(dy + j) * g_stride + dx;

            for (i = 0; i < w; i++)
                g_px[d + i] = g_px[s + i];
        }
    }
}

/* 移动重绘的桌面部分：oldf 为移动前窗框（调用方已更新 w->frame）。
 * 只补被腾出的条带（oldf 减新窗框，至多 4 块），且跳过仍被其它
 * 可见窗盖住的地方；新窗框由调用方画。被移动窗须已置顶，此时
 * 客户区像素整体有效，无需任何客户端重画。 */
static int rect_minus(const comp_rect_t *r, const comp_rect_t *o,
                      comp_rect_t *out, int cap);
void paint_move_gap(struct win *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns = 0;
    uint32_t ox = oldf->x;
    uint32_t oy = oldf->y;
    uint32_t ow = oldf->w;
    uint32_t oh = oldf->h;
    uint32_t nx = w->frame.x;
    uint32_t ny = w->frame.y;
    uint32_t nw = w->frame.w;
    uint32_t nh = w->frame.h;
    uint32_t my0 = oy > ny ? oy : ny;
    uint32_t my1 = oy + oh < ny + nh ? oy + oh : ny + nh;
    int s;

    if (ny > oy)
    {
        /* 顶部条带钳在旧框内：新框整体在旧框下方时只取旧框高 */
        uint32_t ty1 = ny < oy + oh ? ny : oy + oh;

        if (ty1 > oy)
        {
            strips[ns].x = ox;
            strips[ns].y = oy;
            strips[ns].w = ow;
            strips[ns].h = ty1 - oy;
            ns++;
        }
    }
    {
        uint32_t by0 = ny + nh > oy ? ny + nh : oy;

        if (oy + oh > by0)
        {
            strips[ns].x = ox;
            strips[ns].y = by0;
            strips[ns].w = ow;
            strips[ns].h = oy + oh - by0;
            ns++;
        }
    }
    if (my1 > my0)
    {
        /* 左右条带必须钳在旧框内：新框整体偏出旧框时取整宽 */
        uint32_t lx1 = nx < ox + ow ? nx : ox + ow;

        if (lx1 > ox)
        {
            strips[ns].x = ox;
            strips[ns].y = my0;
            strips[ns].w = lx1 - ox;
            strips[ns].h = my1 - my0;
            ns++;
        }
        {
            uint32_t rx0 = nx + nw > ox ? nx + nw : ox;

            if (ox + ow > rx0)
            {
                strips[ns].x = rx0;
                strips[ns].y = my0;
                strips[ns].w = ox + ow - rx0;
                strips[ns].h = my1 - my0;
                ns++;
            }
        }
    }
    for (s = 0; s < ns; s++)
    {
        int n = 1;
        int zi;
        int k;

        g_clip_a[0] = strips[s];
        for (zi = 0; zi < g_nwin; zi++)
        {
            struct win *o = g_z[zi];
            int m = 0;

            if (o == NULL || o == w || o->minimized)
                continue;
            for (k = 0; k < n; k++)
            {
                int added;

                if (m >= CLIP_RECTS_MAX)
                    break;
                added = rect_minus(&g_clip_a[k], &o->frame,
                                   &g_clip_b[m], CLIP_RECTS_MAX - m);
                m += added;
                if (m >= CLIP_RECTS_MAX && k + 1 < n)
                {
                    /* 容量耗尽：剩余未裁剪的块原样保留 */
                    for (k++; k < n && m < CLIP_RECTS_MAX; k++)
                        g_clip_b[m++] = g_clip_a[k];
                    break;
                }
            }
            for (k = 0; k < m; k++)
                g_clip_a[k] = g_clip_b[k];
            n = m;
            if (n <= 0)
                break;
        }
        for (k = 0; k < n; k++)
            paint_desktop_rect(g_clip_a[k].x, g_clip_a[k].y,
                               g_clip_a[k].w, g_clip_a[k].h);
    }
}

/* 在窗口内画一个字形（按 g_scale 放大，裁剪到当前服务窗口） */
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg, uint32_t bg)
{
    if (g_curw == NULL)
        return;
    comp_glyph_clip(x, y, ch, fg, bg, &g_curw->win);
}

/* 交集（屏坐标，64 位算端点防客户端超大值回绕）：空返回 0 */
static int rect_inter(uint32_t ax, uint32_t ay, uint32_t aw, uint32_t ah,
                      uint32_t bx, uint32_t by, uint32_t bw, uint32_t bh,
                      comp_rect_t *out)
{
    uint64_t x0 = ax > bx ? (uint64_t)ax : (uint64_t)bx;
    uint64_t y0 = ay > by ? (uint64_t)ay : (uint64_t)by;
    uint64_t x1 = (uint64_t)ax + aw < (uint64_t)bx + bw ? (uint64_t)ax + aw
                                                       : (uint64_t)bx + bw;
    uint64_t y1 = (uint64_t)ay + ah < (uint64_t)by + bh ? (uint64_t)ay + ah
                                                       : (uint64_t)by + bh;

    if (x1 <= x0 || y1 <= y0 || x0 >= g_width || y0 >= g_height)
        return 0;
    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
    out->x = (uint32_t)x0;
    out->y = (uint32_t)y0;
    out->w = (uint32_t)(x1 - x0);
    out->h = (uint32_t)(y1 - y0);
    return out->w != 0 && out->h != 0;
}

/* r 减去 o：把差集子矩形追加到 out（容量 cap），返回追加块数 */
static int rect_minus(const comp_rect_t *r, const comp_rect_t *o,
                      comp_rect_t *out, int cap)
{
    uint64_t rx0 = r->x;
    uint64_t ry0 = r->y;
    uint64_t rx1 = (uint64_t)r->x + r->w;
    uint64_t ry1 = (uint64_t)r->y + r->h;
    uint64_t ox0 = o->x;
    uint64_t oy0 = o->y;
    uint64_t ox1 = (uint64_t)o->x + o->w;
    uint64_t oy1 = (uint64_t)o->y + o->h;
    uint64_t ix0 = rx0 > ox0 ? rx0 : ox0;
    uint64_t iy0 = ry0 > oy0 ? ry0 : oy0;
    uint64_t ix1 = rx1 < ox1 ? rx1 : ox1;
    uint64_t iy1 = ry1 < oy1 ? ry1 : oy1;
    int n = 0;

    if (ix1 <= ix0 || iy1 <= iy0)
    {
        /* 不相交：原样保留 */
        if (n < cap)
        {
            out[n] = *r;
            n++;
        }
        return n;
    }
    /* 上条带 / 下条带 / 中左 / 中右（调用方保证 r 已屏裁剪，无回绕） */
    if (iy0 > ry0 && n < cap)
    {
        out[n].x = (uint32_t)rx0;
        out[n].y = (uint32_t)ry0;
        out[n].w = (uint32_t)(rx1 - rx0);
        out[n].h = (uint32_t)(iy0 - ry0);
        n++;
    }
    if (ry1 > iy1 && n < cap)
    {
        out[n].x = (uint32_t)rx0;
        out[n].y = (uint32_t)iy1;
        out[n].w = (uint32_t)(rx1 - rx0);
        out[n].h = (uint32_t)(ry1 - iy1);
        n++;
    }
    if (ix0 > rx0 && n < cap)
    {
        out[n].x = (uint32_t)rx0;
        out[n].y = (uint32_t)iy0;
        out[n].w = (uint32_t)(ix0 - rx0);
        out[n].h = (uint32_t)(iy1 - iy0);
        n++;
    }
    if (rx1 > ix1 && n < cap)
    {
        out[n].x = (uint32_t)ix1;
        out[n].y = (uint32_t)iy0;
        out[n].w = (uint32_t)(rx1 - ix1);
        out[n].h = (uint32_t)(iy1 - iy0);
        n++;
    }
    return n;
}

/* 求屏矩形 (x,y,w,h) 在本窗客户区内、且未被上层可见窗遮住的子矩形。
 * 结果写入 g_clip_a，返回块数（0=全被遮住）。容量耗尽时保留余块
 * 不再细分（宁可多画，不丢内容）。 */
static int clip_visible(struct win *w, uint32_t x, uint32_t y,
                        uint32_t ww, uint32_t hh)
{
    comp_rect_t first;
    int n;
    int zi;
    int zpos = -1;
    int k;

    if (w == NULL)
        return 0;
    if (!rect_inter(x, y, ww, hh, w->win.x, w->win.y, w->win.w, w->win.h,
                    &first))
        return 0;
    g_clip_a[0] = first;
    n = 1;
    for (zi = 0; zi < g_nwin; zi++)
    {
        if (g_z[zi] == w)
        {
            zpos = zi;
            break;
        }
    }
    if (zpos < 0)
        return n;
    /* 从上往下逐个减去上层可见窗的窗框（含标题栏/边框，都遮挡） */
    for (zi = g_nwin - 1; zi > zpos; zi--)
    {
        struct win *o = g_z[zi];
        int m = 0;

        if (o == NULL || o == w || o->minimized)
            continue;
        for (k = 0; k < n; k++)
        {
            int added;

            if (m >= CLIP_RECTS_MAX)
                break;
            added = rect_minus(&g_clip_a[k], &o->frame,
                               &g_clip_b[m], CLIP_RECTS_MAX - m);
            m += added;
            if (m >= CLIP_RECTS_MAX && k + 1 < n)
            {
                /* 容量耗尽：剩余未裁剪的块原样保留 */
                for (k++; k < n && m < CLIP_RECTS_MAX; k++)
                    g_clip_b[m++] = g_clip_a[k];
                break;
            }
        }
        for (k = 0; k < m; k++)
            g_clip_a[k] = g_clip_b[k];
        n = m;
        if (n <= 0)
            return 0;
    }
    return n;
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

/* 第 n 个窗口标签区：跟在启动钮后面；窗口多了自动收窄，均分剩余宽度 */
void winbtn_rect(int n, comp_rect_t *r)
{
    comp_rect_t launch;
    uint32_t bw;
    uint32_t bh;
    uint32_t gap;
    uint32_t defw;
    int cnt;

    taskbtn_rect(&launch);
    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (launch.w == 0)
        return;
    gap = 4 * g_scale;
    defw = (uint32_t)(WINBTN_LABEL_W * COMP_FONT_W + 12) * g_scale;
    bh = launch.h;
    cnt = taskbar_count();
    bw = defw;
    if (cnt > 0)
    {
        uint32_t avail = g_width > launch.x + launch.w + gap
                             ? g_width - launch.x - launch.w - gap
                             : 0;
        uint32_t need = (uint32_t)cnt * (defw + gap);

        if (need > avail)
        {
            /* 收窄均分，触底则后续标签不显示（winbtn_rect 判空） */
            bw = avail / (uint32_t)cnt > gap ? avail / (uint32_t)cnt - gap : 0;
            if (bw < WINBTN_LABEL_MINW * g_scale && bw != 0)
                bw = WINBTN_LABEL_MINW * g_scale;
        }
    }
    r->x = launch.x + launch.w + gap + (uint32_t)n * (bw + gap);
    r->y = launch.y;
    r->w = bw;
    r->h = bh;
    if (bw == 0 || r->x + r->w > g_width)
    {
        r->w = 0;
        r->h = 0;
    }
}

/* 点落在第几个窗口标签上（任务栏位 n，与 z 序无关），-1=不在任一上 */
int winbtn_at(uint32_t x, uint32_t y)
{
    int n;

    for (n = 0;; n++)
    {
        comp_rect_t b;

        if (taskbar_nth(n) == NULL)
            return -1;
        winbtn_rect(n, &b);
        if (b.w != 0 && x >= b.x && x < b.x + b.w && y >= b.y &&
            y < b.y + b.h)
            return n;
    }
}

/* 任务栏按钮行：启动钮 + 每窗一钮（统一走全局按钮组件）。
 * 标签按建窗顺序稳定排列（taskbar_nth），聚焦只换高亮不换位。 */
void paint_taskbar(void)
{
    comp_rect_t r;
    button_t b;
    int n;

    taskbtn_rect(&r);
    if (r.w != 0)
    {
        /* 启动钮：点之即拉起（窗口数无上限，满了也能点） */
        btn_init(&b, &r, BTN_ICON_TEXT, "term", BTN_STYLE_TASKBAR);
        b.base = TASKBTN_FACE;
        b.fg = COMP_FG_RGB;
        btn_set_state(&b, btn_hit(&b, g_cx, g_cy), g_spawn_armed, 0);
        btn_paint(&b);
    }
    for (n = 0;; n++)
    {
        struct win *w = taskbar_nth(n);

        if (w == NULL)
            break;
        winbtn_rect(n, &r);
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

/* 执行客户端 FILL 命令（窗口相对坐标）：只画未被上层窗遮住的部分 */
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
    int n;
    int i;

    if (g_curw == NULL || g_curw->minimized)
        return;
    cursor_paint(g_cx, g_cy, 1); /* 先藏光标，FILL 可能盖住它 */
    n = clip_visible(g_curw, g_curw->win.x + x, g_curw->win.y + y, w, h);
    for (i = 0; i < n; i++)
        comp_fill(g_clip_a[i].x, g_clip_a[i].y, g_clip_a[i].w,
                  g_clip_a[i].h, color);
    cursor_paint(g_cx, g_cy, 0); /* FILL 后重存：若已同位显示则无操作 */
}

/* 执行客户端 TEXT 命令（窗口相对坐标）：逐字只画可见部分 */
void exec_text(const uint8_t *p, unsigned long len)
{
    uint32_t x;
    uint32_t y;
    uint32_t color;
    uint32_t cw;
    uint32_t chh;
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
    cw = COMP_FONT_W * g_scale;
    chh = COMP_FONT_H * g_scale;
    cursor_paint(g_cx, g_cy, 1); /* 先藏光标，文本可能盖住它 */
    for (i = 0; i < n; i++)
    {
        uint32_t gx = g_curw->win.x + x + (uint32_t)(i * COMP_FONT_W * g_scale);
        uint32_t gy = g_curw->win.y + y;
        int m = clip_visible(g_curw, gx, gy, cw, chh);
        int k;

        for (k = 0; k < m; k++)
            comp_glyph_clip(gx, gy, (char)p[14 + i], color, COMP_BG_RGB,
                            &g_clip_a[k]);
    }
    cursor_paint(g_cx, g_cy, 0); /* 文本后重存：若已同位显示则无操作 */
}
