#include "comp.h"
#include "cursor.h"
#include "frame.h"
#include "widget.h"
#include "font.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <fbinfo.h>
#include <unistd.h>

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
            log_success("COMP", "double buffer %uKB\n",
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

/* 运行时分辨率变更跟进：重读 /dev/fb0，几何变化则重建合成管线。
 * 返回 1=已重建（调用方照常走合成上屏），0=无变化，-1=失败（保持旧档）。 */
int display_poll_reinit(void)
{
    long fd;
    long n;
    fb_info_t info;
    uint32_t ocx;
    uint32_t ocy;
    uint32_t *px;
    struct win *w;

    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0)
        return 0; /* fb0 常在；偶发失败下轮重试 */
    n = read(fd, &info, sizeof(info));
    close((int)fd);
    if (n != (long)sizeof(info) || info.width == 0 || info.height == 0)
        return 0;
    if (info.width == g_width && info.height == g_height &&
        info.pitch / 4 == g_stride)
        return 0;
    ocx = g_cx;
    ocy = g_cy;
    if (g_doublebuf && g_back != NULL)
    {
        free(g_back);
        g_back = NULL;
        g_doublebuf = 0;
    }
    px = (uint32_t *)fbmap(); /* 幂等：按当前 vmm 描述重映射 */
    if (px == NULL || px == (void *)-1)
        return -1;
    render_init(px, info.pitch / 4, info.width, info.height,
                info.phys_w_mm);
    g_cx = clamp_u32((int)ocx, g_max_x); /* render_init 居中，恢复原位 */
    g_cy = clamp_u32((int)ocy, g_max_y);
    cursor_invalidate(); /* 后缓冲已换，保存区作废 */
    log_success("COMP", "display reinit %ux%u stride %u\n",
                g_width, g_height, g_stride);
    /* 先定框（纯结构），再整绘：顺序错了框和像素会对不上 */
    for (w = win_first(); w != NULL; w = win_next(w))
    {
        uint32_t dh = g_height > taskbar_h() ? g_height - taskbar_h()
                                            : g_height;

        if (w->maximized)
        {
            w->frame.x = 0;
            w->frame.y = 0;
            w->frame.w = g_width;
            w->frame.h = dh;
        }
        else
        {
            uint32_t nx = w->frame.x;
            uint32_t ny = w->frame.y;

            if (nx + w->frame.w > g_width)
                nx = g_width > w->frame.w ? g_width - w->frame.w : 0;
            if (ny + w->frame.h > dh)
                ny = dh > w->frame.h ? dh - w->frame.h : 0;
            w->frame.x = nx;
            w->frame.y = ny;
        }
        /* scale 可能已变：客户区重算（标题栏/任务栏高度联动） */
        win_sync_client(w);
    }
    repaint_all(); /* 桌面 + 全部窗框（最终位置）+ 任务栏 */
    for (w = win_first(); w != NULL; w = win_next(w))
    {
        /* 缓冲跟随（OOM 则保留旧缓冲，合成按边界裁剪）+ 全窗标脏，
         * 下轮合成拼上；GEOM 下发新 scale，客户端一次重画 */
        win_sync_buffer(w);
        w->dirty.x = 0;
        w->dirty.y = 0;
        w->dirty.w = w->win.w;
        w->dirty.h = w->win.h;
        w->dirty_valid = 1;
        w->dirty_seq++;
        send_win_geom(w);
    }
    g_layout_gen++;
    return 1;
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
                     const comp_rect_t *clip)
{
    const uint8_t *a;
    const uint8_t *g;
    uint32_t r;
    uint32_t c;
    uint32_t sx;
    uint32_t sy;

    g_dirty = 1; /* 落笔即脏，主循环收尾统一上屏 */

    /* 透明字形：无墨点不碰目标像素（调用方负责先铺底，
     * 见 term draw_row/draw_cell 的 FILL；fm 行/面板自带底），
     * 有墨才读目标按 alpha 混 fg。bg 参数已删：不透明格子是历史包袱。 */
    a = g_tfont_ok ? tfont_glyph_alpha(ch, g_scale) : NULL;
    if (a != NULL)
    {
        uint32_t cw = COMP_FONT_W * g_scale;
        uint32_t chh = COMP_FONT_H * g_scale;

        for (r = 0; r < chh; r++)
        {
            uint32_t py = y + r;

            if (py < clip->y || py >= clip->y + clip->h || py >= g_height)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t px = x + c;
                uint32_t av;
                uint32_t dst;

                if (px < clip->x || px >= clip->x + clip->w ||
                    px >= g_width)
                    continue;
                av = a[(unsigned long)r * cw + c];
                if (av == 0)
                    continue;
                dst = g_px[(unsigned long)py * g_stride + px];
                if (av == 255)
                    g_px[(unsigned long)py * g_stride + px] = fg;
                else
                {
                    uint32_t fr = (fg >> 16) & 0xFFu;
                    uint32_t fg_ = (fg >> 8) & 0xFFu;
                    uint32_t fb = fg & 0xFFu;
                    uint32_t br = (dst >> 16) & 0xFFu;
                    uint32_t bg_ = (dst >> 8) & 0xFFu;
                    uint32_t bb = dst & 0xFFu;
                    uint32_t na = 255 - av;

                    g_px[(unsigned long)py * g_stride + px] =
                        (((fr * av + br * na + 127) / 255) << 16) |
                        (((fg_ * av + bg_ * na + 127) / 255) << 8) |
                        ((fb * av + bb * na + 127) / 255);
                }
            }
        }
        return;
    }

    g = comp_font_glyph(ch);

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
                if ((bits & (0x80u >> c)) == 0)
                    continue; /* 无墨不碰目标：调用方先铺底 */

                for (sx = 0; sx < g_scale; sx++)
                {
                    uint32_t px = x + c * g_scale + sx;

                    if (px < clip->x || px >= clip->x + clip->w ||
                        px >= g_width)
                        continue;
                    g_px[(unsigned long)py * g_stride + px] = fg;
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

/* a 减 b 拆成至多 4 块（调用方保证结果落在屏内绘制时裁剪） */
static int rect_minus(const comp_rect_t *r, const comp_rect_t *o,
                      comp_rect_t *out, int cap);
static int clip_visible(struct win *w, uint32_t x, uint32_t y,
                        uint32_t ww, uint32_t hh);
static int diff_strips(const comp_rect_t *a, const comp_rect_t *b,
                       comp_rect_t out[4])
{
    uint32_t my0 = a->y > b->y ? a->y : b->y;
    uint32_t my1 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
    int ns = 0;

    if (b->y > a->y)
    {
        uint32_t ty1 = b->y < a->y + a->h ? b->y : a->y + a->h;

        if (ty1 > a->y)
        {
            out[ns].x = a->x;
            out[ns].y = a->y;
            out[ns].w = a->w;
            out[ns].h = ty1 - a->y;
            ns++;
        }
    }
    {
        uint32_t by0 = b->y + b->h > a->y ? b->y + b->h : a->y;

        if (a->y + a->h > by0)
        {
            out[ns].x = a->x;
            out[ns].y = by0;
            out[ns].w = a->w;
            out[ns].h = a->y + a->h - by0;
            ns++;
        }
    }
    if (my1 > my0)
    {
        uint32_t lx1 = b->x < a->x + a->w ? b->x : a->x + a->w;

        if (lx1 > a->x)
        {
            out[ns].x = a->x;
            out[ns].y = my0;
            out[ns].w = lx1 - a->x;
            out[ns].h = my1 - my0;
            ns++;
        }
        {
            uint32_t rx0 = b->x + b->w > a->x ? b->x + b->w : a->x;

            if (a->x + a->w > rx0)
            {
                out[ns].x = rx0;
                out[ns].y = my0;
                out[ns].w = a->x + a->w - rx0;
                out[ns].h = my1 - my0;
                ns++;
            }
        }
    }
    return ns;
}

/* 画 strips（已减新窗框），跳过其它可见窗盖住的地方 */
static void paint_strips_skip(comp_rect_t *strips, int ns, struct win *skip)
{
    int s;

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

            if (o == NULL || o == skip || o->minimized)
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

/* 移动重绘的桌面部分：oldf 为移动前窗框（调用方已更新 w->frame）。
 * 只补被腾出的条带（oldf 减新窗框），且跳过仍被其它
 * 可见窗盖住的地方；新窗框由调用方画。被移动窗须已置顶，此时
 * 客户区像素整体有效，无需任何客户端重画。 */
void paint_move_gap(struct win *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(oldf, &w->frame, strips);
    paint_strips_skip(strips, ns, w);
}

/* 缩放重绘的新增桌面部分：oldf 为缩放前窗框（调用方已更新 w->frame）。
 * 只补新长出的条带（新窗框减 oldf），客户区旧像素由调用方 blit 保留，
 * 新增区先涂桌面占位，随后整窗 EXPOSE 让客户端一次重画盖掉。 */
void paint_grow_gap(struct win *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(&w->frame, oldf, strips);
    paint_strips_skip(strips, ns, w);
}

/* 在窗口内画一个字形（按 g_scale 放大，裁剪到当前服务窗口）。
 * 透明：无墨不碰目标，调用方先保证底色。 */
void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg)
{
    if (g_curw == NULL)
        return;
    comp_glyph_clip(x, y, ch, fg, &g_curw->win);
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

/* 任务栏最右侧设置钮（方形，边长同启动钮高） */
void settings_btn_rect(comp_rect_t *r)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t bh = taskbar_h();
    uint32_t bw;
    uint32_t bh2;

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (g_height <= bh)
        return;
    bw = (uint32_t)(4 * COMP_FONT_W + 12) * s;
    bh2 = bh > 8 * s ? bh - 8 * s : bh;
    (void)bw;
    r->w = bh2;
    r->h = bh2;
    r->x = g_width - 4 * s - r->w;
    r->y = g_height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
}

int in_settings_btn(uint32_t x, uint32_t y)
{
    comp_rect_t b;

    settings_btn_rect(&b);
    if (b.w == 0)
        return 0;
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

/* 小齿轮图标（FILL 矩形拼：外环 + 四齿 + 轴心），透明底 */
static void paint_gear(uint32_t x, uint32_t y, uint32_t fg)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    comp_rect_t scr;

    scr.x = 0;
    scr.y = 0;
    scr.w = g_width;
    scr.h = g_height;
    /* 外环 12x12，线宽 2 */
    comp_fill_clip(x, y + 2 * s, 12 * s, 2 * s, fg, &scr);
    comp_fill_clip(x, y + 8 * s, 12 * s, 2 * s, fg, &scr);
    comp_fill_clip(x, y + 2 * s, 2 * s, 8 * s, fg, &scr);
    comp_fill_clip(x + 10 * s, y + 2 * s, 2 * s, 8 * s, fg, &scr);
    /* 四齿 */
    comp_fill_clip(x + 5 * s, y, 2 * s, 2 * s, fg, &scr);
    comp_fill_clip(x + 5 * s, y + 10 * s, 2 * s, 2 * s, fg, &scr);
    comp_fill_clip(x, y + 5 * s, 2 * s, 2 * s, fg, &scr);
    comp_fill_clip(x + 10 * s, y + 5 * s, 2 * s, 2 * s, fg, &scr);
    /* 轴心 */
    comp_fill_clip(x + 5 * s, y + 5 * s, 2 * s, 2 * s, fg, &scr);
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
    /* 最右侧设置钮：按下态跟随 g_settings_armed */
    {
        uint32_t s = g_scale < 1 ? 1 : g_scale;
        uint32_t face = TASKBTN_FACE;
        comp_rect_t scr;
        uint32_t gx;
        uint32_t gy;

        settings_btn_rect(&r);
        if (r.w != 0)
        {
            int hover = g_cx >= r.x && g_cx < r.x + r.w &&
                        g_cy >= r.y && g_cy < r.y + r.h;

            if (g_settings_armed)
                face = 0x00282830u;
            else if (hover)
                face = 0x00484850u;
            scr.x = 0;
            scr.y = 0;
            scr.w = g_width;
            scr.h = g_height;
            comp_fill_clip(r.x, r.y, r.w, r.h, face, &scr);
            gx = r.x + (r.w > 12 * s ? (r.w - 12 * s) / 2 : 0);
            gy = r.y + (r.h > 12 * s ? (r.h - 12 * s) / 2 : 0);
            if (g_settings_armed)
            {
                gx += s;
                gy += s;
            }
            paint_gear(gx, gy, COMP_FG_RGB);
        }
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

/* ---- 桌面图标（此电脑） ----
 * 画在桌面背景层，随 paint_desktop_rect 按需重画（窗口移开露出的部分
 * 自动补图标，无需单独脏区）。标签只能用 ASCII（点阵字体无 CJK），
 * 暂用 "MyPC"，等矢量中文字库再换“此电脑”。 */
#define DESK_ICON_X 16
#define DESK_ICON_Y 16
#define DESK_ICON_W 64 /* 未缩放基准，实际 ×g_scale */
#define DESK_ICON_H 72

int g_desk_sel; /* 此电脑图标选中态（单击选中，双击打开） */

void desktop_icon_rect(comp_rect_t *r)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;

    r->x = DESK_ICON_X;
    r->y = DESK_ICON_Y;
    r->w = DESK_ICON_W * s;
    r->h = DESK_ICON_H * s;
}

int desktop_icon_at(uint32_t x, uint32_t y)
{
    comp_rect_t r;

    desktop_icon_rect(&r);
    if (r.w == 0 || r.h == 0)
        return 0;
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* 显示器小图标 + 标签；无裁剪参数，调用方已判与重画区相交。
 * 注意：comp_fill/comp_glyph 按当前客户端窗口裁剪（g_curw），
 * 桌面绘制必须用 comp_fill_clip/comp_glyph_clip + 全屏裁剪。 */
static void paint_mypc_icon(void)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t ix = DESK_ICON_X;
    uint32_t iy = DESK_ICON_Y;
    uint32_t lx;
    const char *label = "MyPC";
    int i;
    comp_rect_t scr;

    scr.x = 0;
    scr.y = 0;
    scr.w = g_width;
    scr.h = g_height;
    /* 选中：先铺整格高亮底，图标画在上层 */
    if (g_desk_sel)
        comp_fill_clip(ix, iy, 64 * s, 62 * s, 0x002A5A8Au, &scr);
    /* 显示器外框 + 屏幕 */
    comp_fill_clip(ix + 8 * s, iy + 4 * s, 44 * s, 30 * s, 0x00909090u, &scr);
    comp_fill_clip(ix + 10 * s, iy + 6 * s, 40 * s, 26 * s, 0x001E3A5Fu,
                   &scr);
    /* 底座 */
    comp_fill_clip(ix + 24 * s, iy + 34 * s, 12 * s, 5 * s, 0x00909090u,
                   &scr);
    comp_fill_clip(ix + 16 * s, iy + 39 * s, 28 * s, 3 * s, 0x00909090u,
                   &scr);
    /* 标签居中：透明字形，直接落在壁纸/高亮底上，无实心背板 */
    lx = ix + (64 * s - 4 * 8 * s) / 2;
    for (i = 0; i < 4; i++)
        comp_glyph_clip(lx + (uint32_t)i * 8 * s, iy + 46 * s, label[i],
                        g_desk_sel ? COMP_FG_RGB : 0x00FFFFFFu, &scr);
}

/* 只重画图标区：选中态切换用，不碰桌面其余部分 */
void repaint_desktop_icon(void)
{
    comp_rect_t r;

    desktop_icon_rect(&r);
    cursor_paint(g_cx, g_cy, 1);
    paint_desktop_rect(r.x, r.y, r.w, r.h);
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
    /* 桌面图标：与重画区相交才画（任务栏条重画不会误触） */
    {
        comp_rect_t ir;

        desktop_icon_rect(&ir);
        if (x < ir.x + ir.w && ir.x < x + w && y < ir.y + ir.h &&
            ir.y < y + h)
            paint_mypc_icon();
    }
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

/* 后备缓冲绘制：buf 为 w->buf（客户区坐标原点，行宽 stride）。
 * 越界像素直接丢弃；调用方负责累脏。 */
static void buf_fill_rect(uint32_t *buf, uint32_t stride, uint32_t bw,
                          uint32_t bh, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h, uint32_t color)
{
    uint32_t x1 = x + w;
    uint32_t y1 = y + h;
    uint32_t i;
    uint32_t j;

    if (buf == NULL || w == 0 || h == 0)
        return;
    if (x >= bw || y >= bh)
        return;
    if (x1 > bw)
        x1 = bw;
    if (y1 > bh)
        y1 = bh;
    for (j = y; j < y1; j++)
    {
        for (i = x; i < x1; i++)
            buf[(unsigned long)j * stride + i] = color;
    }
}

static void buf_glyph(uint32_t *buf, uint32_t stride, uint32_t bw,
                      uint32_t bh, uint32_t x, uint32_t y, char ch,
                      uint32_t fg)
{
    const uint8_t *a;
    uint32_t r;
    uint32_t c;
    uint32_t sx;
    uint32_t sy;

    if (buf == NULL)
        return;
    /* 透明字形：无墨不碰缓冲（调用方先 FILL 铺底），
     * 有墨读缓冲按 alpha 混 fg。 */
    a = g_tfont_ok ? tfont_glyph_alpha(ch, g_scale) : NULL;
    if (a != NULL)
    {
        uint32_t cw = COMP_FONT_W * g_scale;
        uint32_t chh = COMP_FONT_H * g_scale;

        for (r = 0; r < chh; r++)
        {
            uint32_t py = y + r;

            if (py >= bh)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t px = x + c;
                uint32_t av;
                uint32_t dst;

                if (px >= bw)
                    continue;
                av = a[(unsigned long)r * cw + c];
                if (av == 0)
                    continue;
                dst = buf[(unsigned long)py * stride + px];
                if (av == 255)
                    buf[(unsigned long)py * stride + px] = fg;
                else
                {
                    uint32_t fr = (fg >> 16) & 0xFFu;
                    uint32_t fg_ = (fg >> 8) & 0xFFu;
                    uint32_t fb = fg & 0xFFu;
                    uint32_t br = (dst >> 16) & 0xFFu;
                    uint32_t bg_ = (dst >> 8) & 0xFFu;
                    uint32_t bb = dst & 0xFFu;
                    uint32_t na = 255 - av;

                    buf[(unsigned long)py * stride + px] =
                        (((fr * av + br * na + 127) / 255) << 16) |
                        (((fg_ * av + bg_ * na + 127) / 255) << 8) |
                        ((fb * av + bb * na + 127) / 255);
                }
            }
        }
        return;
    }
    {
        const uint8_t *g = comp_font_glyph(ch);

        for (r = 0; r < COMP_FONT_H; r++)
        {
            uint8_t bits = g[r];

            for (sy = 0; sy < g_scale; sy++)
            {
                uint32_t py = y + r * g_scale + sy;

                if (py >= bh)
                    continue;
                for (c = 0; c < COMP_FONT_W; c++)
                {
                    if ((bits & (0x80u >> c)) == 0)
                        continue; /* 无墨不碰缓冲：调用方先 FILL 铺底 */
                    for (sx = 0; sx < g_scale; sx++)
                    {
                        uint32_t px = x + c * g_scale + sx;

                        if (px >= bw)
                            continue;
                        buf[(unsigned long)py * stride + px] = fg;
                    }
                }
            }
        }
    }
}

/* 脏区并入包围盒（客户区坐标）：FILL/TEXT 落笔与布局变化共用。
 * 越界/空矩形照单收下，合成时统一裁剪；每次并入 bump dirty_seq。 */
void win_dirty_rect(struct win *w, uint32_t x, uint32_t y,
                    uint32_t wdt, uint32_t hgt)
{
    uint32_t x1 = x + wdt;
    uint32_t y1 = y + hgt;

    if (w == NULL || wdt == 0 || hgt == 0)
        return;
    if (!w->dirty_valid)
    {
        w->dirty.x = x;
        w->dirty.y = y;
        w->dirty.w = wdt;
        w->dirty.h = hgt;
        w->dirty_valid = 1;
    }
    else
    {
        uint32_t ox1 = w->dirty.x + w->dirty.w;
        uint32_t oy1 = w->dirty.y + w->dirty.h;

        if (x < w->dirty.x)
            w->dirty.x = x;
        if (y < w->dirty.y)
            w->dirty.y = y;
        if (x1 > ox1)
            ox1 = x1;
        if (y1 > oy1)
            oy1 = y1;
        w->dirty.w = ox1 - w->dirty.x;
        w->dirty.h = oy1 - w->dirty.y;
    }
    w->dirty_seq++;
    w->has_content = 1;
}

/* 执行客户端 FILL 命令（窗口相对坐标）：只写后备缓冲并累脏，
 * 不碰屏幕、不碰光标。合成器按脏区拼上屏，遮挡不再丢像素。 */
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
    struct win *cw = g_curw;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;

    if (cw == NULL || cw->minimized || cw->buf == NULL)
        return;
    buf_fill_rect(cw->buf, cw->bw, cw->bw, cw->bh, x, y, w, h, color);
    /* 脏区按缓冲边界裁剪后并入 */
    x0 = x < cw->bw ? x : cw->bw;
    y0 = y < cw->bh ? y : cw->bh;
    x1 = x + w > cw->bw ? cw->bw : x + w;
    y1 = y + h > cw->bh ? cw->bh : y + h;
    if (x1 > x0 && y1 > y0)
        win_dirty_rect(cw, x0, y0, x1 - x0, y1 - y0);
}

/* 执行客户端 TEXT 命令（窗口相对坐标）：逐字写入后备缓冲 */
void exec_text(const uint8_t *p, unsigned long len)
{
    uint32_t x;
    uint32_t y;
    uint32_t color;
    uint32_t cw;
    uint32_t chh;
    unsigned long n;
    unsigned long i;
    struct win *w = g_curw;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;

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
    if (w == NULL || w->minimized || w->buf == NULL)
        return;
    cw = COMP_FONT_W * g_scale;
    chh = COMP_FONT_H * g_scale;
    for (i = 0; i < n; i++)
    {
        buf_glyph(w->buf, w->bw, w->bw, w->bh,
                  x + (uint32_t)(i * COMP_FONT_W * g_scale), y,
                  (char)p[14 + i], color);
    }
    /* 整串按包围盒一次累脏（连续字形，逐字累结果相同） */
    x0 = x < w->bw ? x : w->bw;
    y0 = y < w->bh ? y : w->bh;
    x1 = x + (uint32_t)n * cw > w->bw ? w->bw : x + (uint32_t)n * cw;
    y1 = y + chh > w->bh ? w->bh : y + chh;
    if (x1 > x0 && y1 > y0)
        win_dirty_rect(w, x0, y0, x1 - x0, y1 - y0);
}

/* 把一窗的脏区拼上屏（客户区坐标→屏坐标），清脏并记 shown_seq。
 * 跳过：最小化/无缓冲/无内容/无脏。拷贝区 = 可见子矩形 ∩ 脏包围盒
 * ∩ 缓冲边界，三重裁剪保证降级（缓冲小于窗口）也不越界。 */
static void composite_win(struct win *w)
{
    int n;
    int k;

    if (w == NULL || w->minimized || w->buf == NULL || !w->has_content ||
        !w->dirty_valid)
        return;
    n = clip_visible(w, w->win.x, w->win.y, w->win.w, w->win.h);
    for (k = 0; k < n; k++)
    {
        comp_rect_t *r = &g_clip_a[k];
        uint32_t dx0 = w->win.x + w->dirty.x;
        uint32_t dy0 = w->win.y + w->dirty.y;
        uint32_t dx1 = dx0 + w->dirty.w;
        uint32_t dy1 = dy0 + w->dirty.h;
        uint32_t x0 = r->x > dx0 ? r->x : dx0;
        uint32_t y0 = r->y > dy0 ? r->y : dy0;
        uint32_t x1 = r->x + r->w < dx1 ? r->x + r->w : dx1;
        uint32_t y1 = r->y + r->h < dy1 ? r->y + r->h : dy1;
        uint32_t i;
        uint32_t j;

        if (x1 <= x0 || y1 <= y0 || x0 >= g_width || y0 >= g_height)
            continue;
        if (x1 > g_width)
            x1 = g_width;
        if (y1 > g_height)
            y1 = g_height;
        for (j = y0; j < y1; j++)
        {
            uint32_t by = j - w->win.y;

            if (by >= w->bh)
                continue;
            for (i = x0; i < x1; i++)
            {
                uint32_t bx = i - w->win.x;

                if (bx >= w->bw)
                    continue;
                g_px[(unsigned long)j * g_stride + i] =
                    w->buf[(unsigned long)by * w->bw + bx];
            }
        }
        g_dirty = 1; /* 落笔即脏，主循环收尾统一上屏 */
    }
    w->dirty_valid = 0;
    w->shown_seq = w->dirty_seq;
    w->damage_shown = 1;
}

/* 每主循环收尾：把有脏窗口拼上屏（光标隐藏下），供 present 一次搬运 */
void composite_pending(void)
{
    int zi;

    cursor_paint(g_cx, g_cy, 1);
    for (zi = 0; zi < g_nwin; zi++)
        composite_win(g_z[zi]);
    cursor_paint(g_cx, g_cy, 0);
}

/* 整屏合成（桌面 + 全部窗口 + 任务栏）：最小化/最大化/关窗等
 * 罕见布局变化用；后备像素完好，不通知任何客户端重画。 */
void repaint_all_composite(void)
{
    int zi;

    cursor_paint(g_cx, g_cy, 1); /* 藏：以下绘制不经保存区 */
    paint_desktop_rect(0, 0, g_width, g_height);
    for (zi = 0; zi < g_nwin; zi++)
    {
        struct win *w = g_z[zi];

        if (w == NULL || w->minimized)
            continue;
        /* 全窗标脏后按可见区拼：布局变化后一次到位 */
        if (w->buf != NULL && w->has_content)
        {
            w->dirty.x = 0;
            w->dirty.y = 0;
            w->dirty.w = w->bw;
            w->dirty.h = w->bh;
            w->dirty_valid = 1;
            w->dirty_seq++;
        }
        composite_win(w);
        frame_paint(w); /* 内部 hide/show 幂等，结束时光标是显的 */
    }
    cursor_paint(g_cx, g_cy, 1); /* 任务栏前再藏：frame 末尾已重显 */
    paint_taskbar();
    cursor_paint(g_cx, g_cy, 0); /* 收尾重存，全帧干净 */
    g_layout_gen++;
}
