#include "comp.h"
#include "app_icons.h"
#include "calendar.h"
#include "cursor.h"
#include "frame.h"
#include "i18n.h"
#include "ime.h"
#include "menu.h"
#include <cwidget.h>
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fbinfo.h>
#include <unistd.h>
#include <abi.h>

#define COMP_TITLE_H 32
#define DESK_STRIPE 0x001A1A1Au

static void paint_desktop_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
static void repaint_all_composite(void);






static int rect_touch(const comp_rect_t *a, const comp_rect_t *b)
{
    return a->x <= b->x + b->w && b->x <= a->x + a->w &&
           a->y <= b->y + b->h && b->y <= a->y + a->h;
}

static void rect_union(comp_rect_t *a, const comp_rect_t *b)
{
    uint32_t x0 = a->x < b->x ? a->x : b->x;
    uint32_t y0 = a->y < b->y ? a->y : b->y;
    uint32_t x1 = a->x + a->w > b->x + b->w ? a->x + a->w : b->x + b->w;
    uint32_t y1 = a->y + a->h > b->y + b->h ? a->y + a->h : b->y + b->h;

    a->x = x0;
    a->y = y0;
    a->w = x1 - x0;
    a->h = y1 - y0;
}

/* 把矩形裁剪到屏幕范围后并入列表：与已有矩形相交/接触时合并，
 * 超过 max 时退化为所有矩形的外接矩形，避免列表溢出。
 * 返回 1 表示矩形有效并已加入，0 表示完全在屏幕外。 */
static int rect_list_add(comp_rect_t *list, int *count, int max,
                         uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint64_t x1;
    uint64_t y1;
    comp_rect_t nr;
    int i = 0;

    if (w == 0 || h == 0 || g_compositor.renderer.width == 0 || g_compositor.renderer.height == 0)
        return 0;
    x1 = (uint64_t)x + w;
    y1 = (uint64_t)y + h;
    if (x >= g_compositor.renderer.width || y >= g_compositor.renderer.height)
        return 0;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    if (x1 <= x || y1 <= y)
        return 0;
    nr.x = x;
    nr.y = y;
    nr.w = (uint32_t)(x1 - x);
    nr.h = (uint32_t)(y1 - y);
    while (i < *count)
    {
        if (rect_touch(&nr, &list[i]))
        {
            rect_union(&nr, &list[i]);
            list[i] = list[--(*count)];
            i = 0;
        }
        else
        {
            i++;
        }
    }
    if (*count < max)
    {
        list[(*count)++] = nr;
    }
    else
    {
        comp_rect_t u = nr;

        for (i = 0; i < *count; i++)
            rect_union(&u, &list[i]);
        list[0] = u;
        *count = 1;
    }
    return 1;
}

/* 记录场景缓冲区 g_compositor.renderer.px 的脏矩形，present_frame 只拷贝这些区域 */
static void render_mark_dirty(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (!rect_list_add(g_compositor.renderer.render_dirty, &g_compositor.renderer.render_dirty_count,
                       RENDER_DIRTY_MAX, x, y, w, h))
        return;
    g_compositor.renderer.dirty = 1;
}

static void render_copy_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i;
    uint32_t j;

    if (g_compositor.renderer.front == NULL || g_compositor.renderer.px == NULL || w == 0 || h == 0)
        return;
    if (x >= g_compositor.renderer.width || y >= g_compositor.renderer.height)
        return;
    if (x + w > g_compositor.renderer.width)
        w = g_compositor.renderer.width - x;
    if (y + h > g_compositor.renderer.height)
        h = g_compositor.renderer.height - y;
    if (w == 0 || h == 0)
        return;
    for (j = 0; j < h; j++)
    {
        unsigned long off = (unsigned long)(y + j) * g_compositor.renderer.stride + x;

        for (i = 0; i < w; i++)
            g_compositor.renderer.front[off + i] = g_compositor.renderer.px[off + i];
    }
}

/* FrameBuffer 几何校验 */
int render_geometry_ok(uint32_t stride, uint32_t w, uint32_t h)
{
    uint64_t npx;

    if (w == 0 || h == 0 || w > 8192 || h > 8192)
        return 0;
    if (stride < w || stride > 16384)
        return 0;
    npx = (uint64_t)stride * (uint64_t)h;
    if (npx == 0 || npx > (64ULL * 1024ULL * 1024ULL) / 4ULL)
        return 0;
    return 1;
}

/* 渲染参数初始化 */
static int render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                uint32_t phys_w_mm)
{
    uint64_t npx;
    unsigned long i;
    uint32_t *old_back = g_compositor.renderer.back;
    uint32_t *back = NULL;

    if (px == NULL || !render_geometry_ok(stride, w, h))
        return -1;
    npx = (uint64_t)stride * (uint64_t)h;

    /* 分配后台缓冲区（双缓冲）。光标 overlay 需要独立的场景缓冲区，
     * 因此这里不再退化为单缓冲。 */
    back = (uint32_t *)malloc((unsigned long)(npx * 4));
    if (back == NULL)
    {
        log_failure("COMP", "back buffer alloc failed\n");
        return -1;
    }

    g_compositor.renderer.front = px;
    g_compositor.renderer.back = back;
    g_compositor.renderer.stride = stride;
    g_compositor.renderer.width = w;
    g_compositor.renderer.height = h;
    if (old_back != NULL && old_back != g_compositor.renderer.back)
        free(old_back);
    log_success("COMP", "double buffer %uKB\n", (unsigned)(npx * 4 / 1024));

    g_compositor.renderer.px = g_compositor.renderer.back;
    g_compositor.renderer.phys_w_mm = phys_w_mm;
    g_compositor.renderer.scale = 1;
    if (g_compositor.renderer.phys_w_mm != 0 && g_compositor.renderer.width != 0)
    {
        /* DPI计算公式：dpi = g_compositor.renderer.width * 25.4 / g_compositor.renderer.phys_w_mm */
        float dpi = (float)g_compositor.renderer.width * 25.4f / (float)g_compositor.renderer.phys_w_mm;
        if (dpi > 140.0f)
            g_compositor.renderer.scale = 2;
    }
    else if (g_compositor.renderer.height >= 1600)
    {
        g_compositor.renderer.scale = 2;
    }

    g_compositor.renderer.cx = g_compositor.renderer.width / 2;
    g_compositor.renderer.cy = g_compositor.renderer.height / 2;
    g_compositor.renderer.max_x = g_compositor.renderer.width > 0 ? g_compositor.renderer.width - 1 : 0;
    g_compositor.renderer.max_y = g_compositor.renderer.height > 0 ? g_compositor.renderer.height - 1 : 0;    g_compositor.cursor.init(&g_compositor.cursor);
    for (i = 0; i < (unsigned long)npx; i++)
        g_compositor.renderer.px[i] = COMP_BG_RGB;
    /* 标记为脏帧触发后备缓冲区更新 */
    g_compositor.renderer.render_dirty_count = 0;
    g_compositor.renderer.cursor_drawn = 0;
    g_compositor.renderer.menu_shown_rect.x = 0;
    g_compositor.renderer.menu_shown_rect.y = 0;
    g_compositor.renderer.menu_shown_rect.w = 0;
    g_compositor.renderer.menu_shown_rect.h = 0;
    g_compositor.renderer.band_shown_rect.x = 0;
    g_compositor.renderer.band_shown_rect.y = 0;
    g_compositor.renderer.band_shown_rect.w = 0;
    g_compositor.renderer.band_shown_rect.h = 0;
    g_compositor.renderer.switcher_shown_rect.x = 0;
    g_compositor.renderer.switcher_shown_rect.y = 0;
    g_compositor.renderer.switcher_shown_rect.w = 0;
    g_compositor.renderer.switcher_shown_rect.h = 0;
    g_compositor.renderer.startmenu_shown_rect.x = 0;
    g_compositor.renderer.startmenu_shown_rect.y = 0;
    g_compositor.renderer.startmenu_shown_rect.w = 0;
    g_compositor.renderer.startmenu_shown_rect.h = 0;
    g_compositor.renderer.calendar_shown_rect.x = 0;
    g_compositor.renderer.calendar_shown_rect.y = 0;
    g_compositor.renderer.calendar_shown_rect.w = 0;
    g_compositor.renderer.calendar_shown_rect.h = 0;
    g_compositor.renderer.ime_shown_rect.x = 0;
    g_compositor.renderer.ime_shown_rect.y = 0;
    g_compositor.renderer.ime_shown_rect.w = 0;
    g_compositor.renderer.ime_shown_rect.h = 0;
    render_mark_dirty(0, 0, g_compositor.renderer.width, g_compositor.renderer.height);
    return 0;
}

static void band_draw_overlay(uint32_t *dst, uint32_t stride,
                              const comp_rect_t *r)
{
    uint32_t x0 = r->x;
    uint32_t y0 = r->y;
    uint32_t x1 = r->x + r->w;
    uint32_t y1 = r->y + r->h;
    uint32_t x;
    uint32_t y;

    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    for (y = y0; y < y1; y++)
    {
        for (x = x0; x < x1; x++)
        {
            uint32_t d = dst[(unsigned long)y * stride + x];
            uint32_t a = (x == x0 || x + 1 == x1 || y == y0 || y + 1 == y1)
                             ? 190u
                             : 46u;
            uint32_t inv = 255u - a;
            uint32_t sr = 0x60u;
            uint32_t sg = 0xCDu;
            uint32_t sb = 0xFFu;
            uint32_t r0 = (d >> 16) & 0xFFu;
            uint32_t g0 = (d >> 8) & 0xFFu;
            uint32_t b0 = d & 0xFFu;
            uint32_t nr = (sr * a + r0 * inv + 127u) / 255u;
            uint32_t ng = (sg * a + g0 * inv + 127u) / 255u;
            uint32_t nb = (sb * a + b0 * inv + 127u) / 255u;

            dst[(unsigned long)y * stride + x] =
                (nr << 16) | (ng << 8) | nb;
        }
    }
}

static void present_frame()
{
    /* 需要传输到设备/刷新到屏幕的矩形：场景脏区 + 旧光标区 + 新光标区 */
    static comp_rect_t g_flush_rects[RENDER_DIRTY_MAX + 14];
    int flush_max = RENDER_DIRTY_MAX + 14;
    int nflush = 0;
    comp_rect_t menu_rect;
    comp_rect_t band_rect;
    comp_rect_t sw_rect;
    comp_rect_t sm_rect;
    comp_rect_t cal_rect;
    comp_rect_t ime_rect;
    int menu_vis;
    int band_vis;
    int sw_vis;
    int sm_vis;
    int cal_vis;
    int ime_vis;
    int i;

    if (!g_compositor.renderer.dirty)
        return;
    g_compositor.renderer.dirty = 0;
    if (g_compositor.renderer.front == NULL || g_compositor.renderer.px == g_compositor.renderer.front)
    {
        g_compositor.renderer.render_dirty_count = 0;
        return;
    }
    if (g_compositor.login.is_active(&g_compositor.login))
    {
        g_compositor.login.draw_overlay(&g_compositor.login,
                                        g_compositor.renderer.front,
                                        g_compositor.renderer.stride,
                                        g_compositor.renderer.width,
                                        g_compositor.renderer.height);
        g_compositor.cursor.overlay(&g_compositor.cursor,
                                    g_compositor.renderer.front,
                                    g_compositor.renderer.stride,
                                    g_compositor.renderer.width,
                                    g_compositor.renderer.height,
                                    g_compositor.renderer.cx,
                                    g_compositor.renderer.cy);
        g_compositor.cursor.current_rect(&g_compositor.cursor,
                                         &g_compositor.renderer.cursor_drawn_rect);
        g_compositor.renderer.cursor_drawn = 1;
        g_compositor.renderer.render_dirty_count = 0;
        (void)fbflush(0, 0, g_compositor.renderer.width,
                      g_compositor.renderer.height);
        return;
    }
    /* 先只拷贝场景脏矩形；旧光标区域也从场景恢复，再叠加当前光标 */
    if (g_compositor.renderer.cursor_drawn)
    {
        render_copy_rect(g_compositor.renderer.cursor_drawn_rect.x, g_compositor.renderer.cursor_drawn_rect.y,
                         g_compositor.renderer.cursor_drawn_rect.w, g_compositor.renderer.cursor_drawn_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                            g_compositor.renderer.cursor_drawn_rect.x, g_compositor.renderer.cursor_drawn_rect.y,
                            g_compositor.renderer.cursor_drawn_rect.w, g_compositor.renderer.cursor_drawn_rect.h);
    }
    for (i = 0; i < g_compositor.renderer.render_dirty_count; i++)
    {
        comp_rect_t *r = &g_compositor.renderer.render_dirty[i];

        render_copy_rect(r->x, r->y, r->w, r->h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                            r->x, r->y, r->w, r->h);
    }
    g_compositor.renderer.render_dirty_count = 0;
    /* 弹出菜单/框选矩形位于场景之上、光标之下：先从场景恢复旧/新区域，
     * 再叠加到前台；场景缓冲区始终不含这些 overlay 像素 */
    menu_vis = menu_bounds(&menu_rect);
    band_vis = desktop_band_rect(&band_rect);
    sw_vis = g_compositor.switcher.bounds(&g_compositor.switcher, &sw_rect);
    sm_vis = g_compositor.startmenu.bounds(&g_compositor.startmenu, &sm_rect);
    ime_vis = ime_bounds(&ime_rect);
    cal_vis = calendar_bounds(&cal_rect);
    if (g_compositor.renderer.menu_shown_rect.w != 0 && g_compositor.renderer.menu_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.menu_shown_rect;

        if (menu_vis)
            rect_union(&u, &menu_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (menu_vis)
    {
        render_copy_rect(menu_rect.x, menu_rect.y, menu_rect.w, menu_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, menu_rect.x,
                            menu_rect.y, menu_rect.w, menu_rect.h);
    }
    if (g_compositor.renderer.band_shown_rect.w != 0 && g_compositor.renderer.band_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.band_shown_rect;

        if (band_vis)
            rect_union(&u, &band_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (band_vis)
    {
        render_copy_rect(band_rect.x, band_rect.y, band_rect.w, band_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, band_rect.x,
                            band_rect.y, band_rect.w, band_rect.h);
    }
    if (g_compositor.renderer.switcher_shown_rect.w != 0 && g_compositor.renderer.switcher_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.switcher_shown_rect;

        if (sw_vis)
            rect_union(&u, &sw_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (sw_vis)
    {
        render_copy_rect(sw_rect.x, sw_rect.y, sw_rect.w, sw_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, sw_rect.x,
                            sw_rect.y, sw_rect.w, sw_rect.h);
    }
    if (g_compositor.renderer.startmenu_shown_rect.w != 0 && g_compositor.renderer.startmenu_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.startmenu_shown_rect;

        if (sm_vis)
            rect_union(&u, &sm_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (sm_vis)
    {
        render_copy_rect(sm_rect.x, sm_rect.y, sm_rect.w, sm_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, sm_rect.x,
                            sm_rect.y, sm_rect.w, sm_rect.h);
    }
    if (g_compositor.renderer.ime_shown_rect.w != 0 && g_compositor.renderer.ime_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.ime_shown_rect;

        if (ime_vis)
            rect_union(&u, &ime_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (ime_vis)
    {
        render_copy_rect(ime_rect.x, ime_rect.y, ime_rect.w, ime_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, ime_rect.x,
                            ime_rect.y, ime_rect.w, ime_rect.h);
    }
    if (g_compositor.renderer.calendar_shown_rect.w != 0 && g_compositor.renderer.calendar_shown_rect.h != 0)
    {
        comp_rect_t u = g_compositor.renderer.calendar_shown_rect;

        if (cal_vis)
            rect_union(&u, &cal_rect);
        render_copy_rect(u.x, u.y, u.w, u.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, u.x, u.y, u.w,
                            u.h);
    }
    else if (cal_vis)
    {
        render_copy_rect(cal_rect.x, cal_rect.y, cal_rect.w, cal_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max, cal_rect.x,
                            cal_rect.y, cal_rect.w, cal_rect.h);
    }
    if (band_vis)
    {
        band_draw_overlay(g_compositor.renderer.front, g_compositor.renderer.stride, &band_rect);
        g_compositor.renderer.band_shown_rect = band_rect;
    }
    else
    {
        g_compositor.renderer.band_shown_rect.x = 0;
        g_compositor.renderer.band_shown_rect.y = 0;
        g_compositor.renderer.band_shown_rect.w = 0;
        g_compositor.renderer.band_shown_rect.h = 0;
    }
    if (menu_vis)
    {
        menu_draw_overlay(g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height);
        g_compositor.renderer.menu_shown_rect = menu_rect;
    }
    else
    {
        g_compositor.renderer.menu_shown_rect.x = 0;
        g_compositor.renderer.menu_shown_rect.y = 0;
        g_compositor.renderer.menu_shown_rect.w = 0;
        g_compositor.renderer.menu_shown_rect.h = 0;
    }
    if (sw_vis)
    {
        g_compositor.switcher.draw_overlay(&g_compositor.switcher, g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height);
        g_compositor.renderer.switcher_shown_rect = sw_rect;
    }
    else
    {
        g_compositor.renderer.switcher_shown_rect.x = 0;
        g_compositor.renderer.switcher_shown_rect.y = 0;
        g_compositor.renderer.switcher_shown_rect.w = 0;
        g_compositor.renderer.switcher_shown_rect.h = 0;
    }
    if (sm_vis)
    {
        g_compositor.startmenu.draw_overlay(&g_compositor.startmenu, g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height);
        g_compositor.renderer.startmenu_shown_rect = sm_rect;
    }
    else
    {
        g_compositor.renderer.startmenu_shown_rect.x = 0;
        g_compositor.renderer.startmenu_shown_rect.y = 0;
        g_compositor.renderer.startmenu_shown_rect.w = 0;
        g_compositor.renderer.startmenu_shown_rect.h = 0;
    }
    if (ime_vis)
    {
        ime_draw_overlay(g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height);
        g_compositor.renderer.ime_shown_rect = ime_rect;
    }
    else
    {
        g_compositor.renderer.ime_shown_rect.x = 0;
        g_compositor.renderer.ime_shown_rect.y = 0;
        g_compositor.renderer.ime_shown_rect.w = 0;
        g_compositor.renderer.ime_shown_rect.h = 0;
    }
    if (cal_vis)
    {
        calendar_draw_overlay(g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height);
        g_compositor.renderer.calendar_shown_rect = cal_rect;
    }
    else
    {
        g_compositor.renderer.calendar_shown_rect.x = 0;
        g_compositor.renderer.calendar_shown_rect.y = 0;
        g_compositor.renderer.calendar_shown_rect.w = 0;
        g_compositor.renderer.calendar_shown_rect.h = 0;
    }
    /* 光标是独立 overlay：场景缓冲区永远不含光标，最后一次叠加到前台 */
    g_compositor.cursor.overlay(&g_compositor.cursor, g_compositor.renderer.front, g_compositor.renderer.stride, g_compositor.renderer.width, g_compositor.renderer.height, g_compositor.renderer.cx, g_compositor.renderer.cy);
    g_compositor.cursor.current_rect(&g_compositor.cursor, &g_compositor.renderer.cursor_drawn_rect);
    g_compositor.renderer.cursor_drawn = 1;
    (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                        g_compositor.renderer.cursor_drawn_rect.x, g_compositor.renderer.cursor_drawn_rect.y,
                        g_compositor.renderer.cursor_drawn_rect.w, g_compositor.renderer.cursor_drawn_rect.h);

    /* 矩形过多时合并成外接矩形，避免过多 virtio-gpu 命令 */
    if (nflush > 8)
    {
        comp_rect_t u = g_flush_rects[0];

        for (i = 1; i < nflush; i++)
            rect_union(&u, &g_flush_rects[i]);
        g_flush_rects[0] = u;
        nflush = 1;
    }
    /* 按脏矩形局部传输/刷新，不再每次整屏 flush */
    for (i = 0; i < nflush; i++)
    {
        (void)fbflush(g_flush_rects[i].x, g_flush_rects[i].y,
                      g_flush_rects[i].w, g_flush_rects[i].h);
    }
}

static int fb_info_sane(const fb_info_t *i)
{
    uint32_t stride;

    if (i->phys_base == 0 || i->bpp != 32 || i->width < 16 ||
        i->height < 16 || i->width > 8192 || i->height > 8192 ||
        (i->pitch & 3u) != 0)
        return 0;
    stride = i->pitch / 4u;
    return stride >= i->width && stride <= i->width + 1024u;
}

static int read_fb_info_once(fb_info_t *info)
{
    long fd;
    long n;

    fd = open("/dev/fb0", O_RDONLY);
    if (fd < 0)
        return -1;
    n = read(fd, info, sizeof(*info));
    close((int)fd);
    return n == (long)sizeof(*info) ? 0 : -1;
}


static int read_fb_info(fb_info_t *info)
{
    int tries;
    int got = 0;

    for (tries = 0; tries < 3; tries++)
    {
        if (read_fb_info_once(info) == 0)
        {
            got = 1;
            if (fb_info_sane(info))
            {
                g_compositor.renderer.fb_unstable = 0;
                return 0;
            }
        }
        sleep(2);
    }
    if (got && !g_compositor.renderer.fb_unstable)
    {
        g_compositor.renderer.fb_unstable = 1;
        log_failure("COMP", "fb info unstable %ux%u pitch %u bpp %u\n",
                    info->width, info->height, info->pitch, info->bpp);
    }
    return -1;
}

/* 实时适配当前分辨率 */
static int display_poll_reinit()
{
    fb_info_t info;
    fb_info_t again;
    uint32_t ocx;
    uint32_t ocy;
    uint32_t *px;
    cs_window_t *w;

    /* 读取FrameBuffer信息 */
    if (read_fb_info(&info) != 0)
        return 0;
    /* 几何校验 */
    if (!render_geometry_ok(info.pitch / 4, info.width, info.height) ||
        (info.pitch & 3u) != 0)
    {
        log_failure("COMP", "ignoring bad fb info %ux%u pitch %u\n",
                    info.width, info.height, info.pitch);
        return 0;
    }
    if (info.width == g_compositor.renderer.width && info.height == g_compositor.renderer.height &&
        info.pitch / 4 == g_compositor.renderer.stride)
        return 0;
    ocx = g_compositor.renderer.cx;
    ocy = g_compositor.renderer.cy;
    px = (uint32_t *)fbmap();
    if (px == NULL || px == (void *)-1)
        return -1;

    if (read_fb_info(&again) != 0)
        return 0;
    if (again.width != info.width || again.height != info.height ||
        again.pitch != info.pitch)
    {
        log_failure("COMP", "fb changed during reinit, retry\n");
        return 0;
    }
    menu_close();
    if (render_init(px, info.pitch / 4, info.width, info.height,
                    info.phys_w_mm) != 0)
        return -1;
    (void)g_compositor.desktop.background_init(&g_compositor.desktop, g_compositor.renderer.width, g_compositor.renderer.height);
    g_compositor.renderer.cx = clamp_u32((int)ocx, g_compositor.renderer.max_x);
    g_compositor.renderer.cy = clamp_u32((int)ocy, g_compositor.renderer.max_y);
    g_compositor.cursor.invalidate(&g_compositor.cursor);
    log_success("COMP", "display reinit %ux%u stride %u\n",
                g_compositor.renderer.width, g_compositor.renderer.height, g_compositor.renderer.stride);
    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        uint32_t dh = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar)
                                                        : g_compositor.renderer.height;

        if (w->maximized)
        {
            w->frame.x = 0;
            w->frame.y = 0;
            w->frame.w = g_compositor.renderer.width;
            w->frame.h = dh;
        }
        else
        {
            uint32_t nx = w->frame.x;
            uint32_t ny = w->frame.y;

            if (nx + w->frame.w > g_compositor.renderer.width)
                nx = g_compositor.renderer.width > w->frame.w ? g_compositor.renderer.width - w->frame.w : 0;
            if (ny + w->frame.h > dh)
                ny = dh > w->frame.h ? dh - w->frame.h : 0;
            w->frame.x = nx;
            w->frame.y = ny;
        }
        win_sync_client(w);
    }
    repaint_all();
    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        win_sync_buffer(w);
        w->dirty.x = 0;
        w->dirty.y = 0;
        w->dirty.w = w->win.w;
        w->dirty.h = w->win.h;
        w->dirty_valid = 1;
        w->dirty_seq++;
        send_win_geom(w);
    }
    g_compositor.desktop.layout_generation++;
    return 1;
}

static void clear_screen()
{
    g_compositor.cursor.invalidate(&g_compositor.cursor);
    paint_desktop_rect(0, 0, g_compositor.renderer.width, g_compositor.renderer.height);
}

uint32_t clamp_u32(int v, uint32_t max)
{
    if (v < 0)
        return 0;
    if ((uint32_t)v > max)
        return max;
    return (uint32_t)v;
}

static void comp_fill_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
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
    if (x0 >= g_compositor.renderer.width || y0 >= g_compositor.renderer.height)
        return;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    for (j = y0; j < y1; j++)
    {
        for (i = x0; i < x1; i++)
            g_compositor.renderer.px[(unsigned long)j * g_compositor.renderer.stride + i] = color;
    }
}

static uint8_t round_corner_bit(uint32_t px, uint32_t py,
                                uint32_t x, uint32_t y, uint32_t w,
                                uint32_t h, uint32_t r)
{
    int left = px < x + r;
    int right = px >= x + w - r;
    int top = py < y + r;
    int bottom = py >= y + h - r;

    if (r == 0 || !(left || right) || !(top || bottom))
        return 0;
    if (top && left)
        return COMP_ROUND_TL;
    if (top && right)
        return COMP_ROUND_TR;
    if (bottom && left)
        return COMP_ROUND_BL;
    return COMP_ROUND_BR;
}

static int round_corner_center(uint8_t bit, uint32_t x, uint32_t y,
                               uint32_t w, uint32_t h, uint32_t r,
                               int64_t *cx, int64_t *cy)
{
    if (bit == COMP_ROUND_TL)
    {
        *cx = (int64_t)x + r;
        *cy = (int64_t)y + r;
    }
    else if (bit == COMP_ROUND_TR)
    {
        *cx = (int64_t)x + w - r;
        *cy = (int64_t)y + r;
    }
    else if (bit == COMP_ROUND_BL)
    {
        *cx = (int64_t)x + r;
        *cy = (int64_t)y + h - r;
    }
    else if (bit == COMP_ROUND_BR)
    {
        *cx = (int64_t)x + w - r;
        *cy = (int64_t)y + h - r;
    }
    else
    {
        return 0;
    }
    return 1;
}

static int round_pixel_center_inside(uint32_t px, uint32_t py,
                                     uint32_t x, uint32_t y,
                                     uint32_t w, uint32_t h,
                                     uint32_t r, uint8_t corners)
{
    uint8_t bit;
    int64_t cx = 0;
    int64_t cy = 0;
    int64_t dx;
    int64_t dy;
    int64_t rr;

    if (px < x || py < y || px >= x + w || py >= y + h)
        return 0;
    if (r == 0)
        return 1;
    if ((uint64_t)r * 2u > w)
        r = w / 2;
    if ((uint64_t)r * 2u > h)
        r = h / 2;
    if (r == 0)
        return 1;
    bit = round_corner_bit(px, py, x, y, w, h, r);
    if (bit == 0 || (corners & bit) == 0)
        return 1;
    if (!round_corner_center(bit, x, y, w, h, r, &cx, &cy))
        return 1;
    dx = (int64_t)(2u * px + 1u) - 2 * cx;
    dy = (int64_t)(2u * py + 1u) - 2 * cy;
    rr = (int64_t)2 * r;
    return dx * dx + dy * dy <= rr * rr;
}

static int comp_round_contains(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t radius, uint8_t corners,
                        uint32_t px, uint32_t py)
{
    return round_pixel_center_inside(px, py, x, y, w, h, radius, corners);
}

static int comp_round_span(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint32_t radius, uint8_t corners, uint32_t py,
                    uint32_t *sx0, uint32_t *sx1)
{
    uint32_t lx = x;
    uint32_t rx = x + w;
    uint32_t r = radius;
    int top;
    int bottom;

    if (py < y || py >= y + h || w == 0 || h == 0)
        return 0;
    if ((uint64_t)r * 2u > w)
        r = w / 2;
    if ((uint64_t)r * 2u > h)
        r = h / 2;
    if (r == 0)
    {
        *sx0 = lx;
        *sx1 = rx;
        return 1;
    }
    top = py < y + r;
    bottom = py >= y + h - r;
    if (!top && !bottom)
    {
        *sx0 = lx;
        *sx1 = rx;
        return 1;
    }
    if (top || bottom)
    {
        uint32_t left_bit = top ? COMP_ROUND_TL : COMP_ROUND_BL;
        uint32_t right_bit = top ? COMP_ROUND_TR : COMP_ROUND_BR;

        if ((corners & left_bit) != 0)
        {
            while (lx < x + r &&
                   !round_pixel_center_inside(lx, py, x, y, w, h, r,
                                              corners))
                lx++;
        }
        if ((corners & right_bit) != 0)
        {
            while (rx > x + w - r &&
                   !round_pixel_center_inside(rx - 1, py, x, y, w, h, r,
                                              corners))
                rx--;
        }
    }
    if (rx <= lx)
        return 0;
    *sx0 = lx;
    *sx1 = rx;
    return 1;
}

static void comp_fill_round_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          uint32_t radius, uint8_t corners, uint32_t color,
                          const comp_rect_t *clip)
{
    uint32_t x0 = x < clip->x ? clip->x : x;
    uint32_t y0 = y < clip->y ? clip->y : y;
    uint32_t x1 = x + w > clip->x + clip->w ? clip->x + clip->w : x + w;
    uint32_t y1 = y + h > clip->y + clip->h ? clip->y + clip->h : y + h;
    uint32_t i;
    uint32_t j;
    uint32_t r = radius;
    uint32_t sr = (color >> 16) & 0xFFu;
    uint32_t sg = (color >> 8) & 0xFFu;
    uint32_t sb = color & 0xFFu;

    if (x1 <= x0 || y1 <= y0 || g_compositor.renderer.px == NULL)
        return;
    if (x0 >= g_compositor.renderer.width || y0 >= g_compositor.renderer.height)
        return;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    if ((uint64_t)r * 2u > w)
        r = w / 2;
    if ((uint64_t)r * 2u > h)
        r = h / 2;
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);

    for (j = y0; j < y1; j++)
    {
        unsigned long off = (unsigned long)j * g_compositor.renderer.stride;

        for (i = x0; i < x1; i++)
        {
            uint8_t bit;
            uint32_t cov;

            if (r == 0)
            {
                g_compositor.renderer.px[off + i] = color;
                continue;
            }
            bit = round_corner_bit(i, j, x, y, w, h, r);
            if (bit == 0 || (corners & bit) == 0)
            {
                g_compositor.renderer.px[off + i] = color;
                continue;
            }
            {
                int64_t cx = 0;
                int64_t cy = 0;
                int64_t rr = (int64_t)8 * r;
                int sx;
                int sy;

                round_corner_center(bit, x, y, w, h, r, &cx, &cy);
                cov = 0;
                for (sy = 0; sy < 4; sy++)
                {
                    for (sx = 0; sx < 4; sx++)
                    {
                        int64_t fx = (int64_t)i * 8 + 2 * sx + 1;
                        int64_t fy = (int64_t)j * 8 + 2 * sy + 1;
                        int64_t dx = fx - cx * 8;
                        int64_t dy = fy - cy * 8;

                        if (dx * dx + dy * dy <= rr * rr)
                            cov++;
                    }
                }
            }
            if (cov == 0)
                continue;
            if (cov >= 16)
            {
                g_compositor.renderer.px[off + i] = color;
                continue;
            }
            {
                uint32_t dst = g_compositor.renderer.px[off + i];
                uint32_t dr = (dst >> 16) & 0xFFu;
                uint32_t dg = (dst >> 8) & 0xFFu;
                uint32_t db = dst & 0xFFu;
                uint32_t inv = 16u - cov;
                uint32_t mr = (sr * cov + dr * inv + 8u) / 16u;
                uint32_t mg = (sg * cov + dg * inv + 8u) / 16u;
                uint32_t mb = (sb * cov + db * inv + 8u) / 16u;

                g_compositor.renderer.px[off + i] = (mr << 16) | (mg << 8) | mb;
            }
        }
    }
}

static void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    if (g_compositor.desktop.current_window == NULL)
        return;
    comp_fill_clip(x, y, w, h, color, &g_compositor.desktop.current_window->win);
}

/* 带 alpha 的矩形填充：图标资源像素使用 0xAARRGGBB，先与场景缓冲混合 */
static void comp_blend_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            uint32_t argb, const comp_rect_t *clip)
{
    uint32_t a = argb >> 24;
    uint32_t sr;
    uint32_t sg;
    uint32_t sb;
    uint32_t na;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;
    uint32_t i;
    uint32_t j;

    if (a == 0)
        return;
    if (a == 255)
    {
        comp_fill_clip(x, y, w, h, argb & 0x00FFFFFFu, clip);
        return;
    }
    x0 = x < clip->x ? clip->x : x;
    y0 = y < clip->y ? clip->y : y;
    x1 = x + w > clip->x + clip->w ? clip->x + clip->w : x + w;
    y1 = y + h > clip->y + clip->h ? clip->y + clip->h : y + h;
    if (x1 <= x0 || y1 <= y0)
        return;
    if (x0 >= g_compositor.renderer.width || y0 >= g_compositor.renderer.height)
        return;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    sr = (argb >> 16) & 0xFFu;
    sg = (argb >> 8) & 0xFFu;
    sb = argb & 0xFFu;
    na = 255 - a;
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    for (j = y0; j < y1; j++)
    {
        unsigned long off = (unsigned long)j * g_compositor.renderer.stride;

        for (i = x0; i < x1; i++)
        {
            uint32_t dst = g_compositor.renderer.px[off + i];
            uint32_t dr = (dst >> 16) & 0xFFu;
            uint32_t dg = (dst >> 8) & 0xFFu;
            uint32_t db = dst & 0xFFu;
            uint32_t r = (sr * a + dr * na + 127) / 255;
            uint32_t g = (sg * a + dg * na + 127) / 255;
            uint32_t b = (sb * a + db * na + 127) / 255;

            g_compositor.renderer.px[off + i] = (r << 16) | (g << 8) | b;
        }
    }
}

static void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     const comp_rect_t *clip)
{
    const uint8_t *a;
    uint32_t r;
    uint32_t c;

    render_mark_dirty(x, y, COMP_FONT_W * g_compositor.renderer.scale,
                      COMP_FONT_H * g_compositor.renderer.scale);

    a = tfont_glyph_alpha(ch, g_compositor.renderer.scale);
    if (a == NULL)
    {
        log_failure("FONT", "glyph 0x%x unavailable, halting\n",
                    (unsigned)(unsigned char)ch);
        g_compositor.fatal(&g_compositor, "font: glyph unavailable");
    }
    {
        uint32_t cw = COMP_FONT_W * g_compositor.renderer.scale;
        uint32_t chh = COMP_FONT_H * g_compositor.renderer.scale;

        for (r = 0; r < chh; r++)
        {
            uint32_t py = y + r;

            if (py < clip->y || py >= clip->y + clip->h || py >= g_compositor.renderer.height)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t px = x + c;
                uint32_t av;
                uint32_t dst;

                if (px < clip->x || px >= clip->x + clip->w ||
                    px >= g_compositor.renderer.width)
                    continue;
                av = a[(unsigned long)r * cw + c];
                if (av == 0)
                    continue;
                dst = g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px];
                if (av == 255)
                    g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px] = fg;
                else
                {
                    uint32_t fr = (fg >> 16) & 0xFFu;
                    uint32_t fg_ = (fg >> 8) & 0xFFu;
                    uint32_t fb = fg & 0xFFu;
                    uint32_t br = (dst >> 16) & 0xFFu;
                    uint32_t bg_ = (dst >> 8) & 0xFFu;
                    uint32_t bb = dst & 0xFFu;
                    uint32_t na = 255 - av;

                    g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px] =
                        (((fr * av + br * na + 127) / 255) << 16) |
                        (((fg_ * av + bg_ * na + 127) / 255) << 8) |
                        ((fb * av + bb * na + 127) / 255);
                }
            }
        }
    }
}

/* 按码点绘制：cells=1 ASCII，cells=2 CJK；无效字节由调用方转 '?'，
   有效码点无字形则 halt（政策） */
static void comp_glyph_cp_clip(uint32_t x, uint32_t y, uint32_t cp,
                               uint32_t fg, const comp_rect_t *clip)
{
    const uint8_t *a;
    uint32_t r;
    uint32_t c;
    int cells = 1;

    a = tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells);
    if (a == NULL)
    {
        log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
        g_compositor.fatal(&g_compositor, "font: glyph unavailable");
    }
    if (cells < 1)
        cells = 1;
    if (cells > 2)
        cells = 2;
    render_mark_dirty(x, y, (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale,
                      COMP_FONT_H * g_compositor.renderer.scale);
    {
        uint32_t cw = (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        uint32_t chh = COMP_FONT_H * g_compositor.renderer.scale;

        for (r = 0; r < chh; r++)
        {
            uint32_t py = y + r;

            if (py < clip->y || py >= clip->y + clip->h || py >= g_compositor.renderer.height)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t px = x + c;
                uint32_t av;
                uint32_t dst;

                if (px < clip->x || px >= clip->x + clip->w ||
                    px >= g_compositor.renderer.width)
                    continue;
                av = a[(unsigned long)r * cw + c];
                if (av == 0)
                    continue;
                dst = g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px];
                if (av == 255)
                    g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px] = fg;
                else
                {
                    uint32_t fr = (fg >> 16) & 0xFFu;
                    uint32_t fg_ = (fg >> 8) & 0xFFu;
                    uint32_t fb = fg & 0xFFu;
                    uint32_t br = (dst >> 16) & 0xFFu;
                    uint32_t bg_ = (dst >> 8) & 0xFFu;
                    uint32_t bb = dst & 0xFFu;
                    uint32_t na = 255 - av;

                    g_compositor.renderer.px[(unsigned long)py * g_compositor.renderer.stride + px] =
                        (((fr * av + br * na + 127) / 255) << 16) |
                        (((fg_ * av + bg_ * na + 127) / 255) << 8) |
                        ((fb * av + bb * na + 127) / 255);
                }
            }
        }
    }
}

/* UTF-8 文本按码点绘制，返回像素宽 */
static uint32_t comp_text_run_clip(uint32_t x, uint32_t y,
                                   const uint8_t *s, unsigned long n,
                                   uint32_t fg, const comp_rect_t *clip)
{
    unsigned long i = 0;
    uint32_t dx = 0;

    while (i < n)
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;

        if (tfont_utf8(s + i, n - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        comp_glyph_cp_clip(x + dx, y, cp, fg, clip);
        dx += (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        i += nb;
    }
    return dx;
}

static uint32_t comp_text_clip(uint32_t x, uint32_t y, const char *s,
                        unsigned long n, uint32_t fg,
                        const comp_rect_t *clip)
{
    if (s == NULL || n == 0 || clip == NULL)
        return 0;
    return comp_text_run_clip(x, y, (const uint8_t *)s, n, fg, clip);
}

static uint32_t comp_text_width(const char *s, unsigned long n)
{
    unsigned long i = 0;
    uint32_t dx = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;

        if (tfont_utf8((const uint8_t *)s + i, n - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        dx += (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        i += nb;
    }
    return dx;
}

static void blit_rect(uint32_t sx, uint32_t sy, uint32_t w, uint32_t h,
               uint32_t dx, uint32_t dy)
{
    uint32_t i;
    uint32_t j;
    int rtl;

    if (w == 0 || h == 0)
        return;
    if (sx >= g_compositor.renderer.width || sy >= g_compositor.renderer.height || dx >= g_compositor.renderer.width || dy >= g_compositor.renderer.height)
        return;
    if (sx + w > g_compositor.renderer.width)
        w = g_compositor.renderer.width - sx;
    if (sy + h > g_compositor.renderer.height)
        h = g_compositor.renderer.height - sy;
    if (dx + w > g_compositor.renderer.width)
        w = g_compositor.renderer.width - dx;
    if (dy + h > g_compositor.renderer.height)
        h = g_compositor.renderer.height - dy;
    if (w == 0 || h == 0)
        return;
    render_mark_dirty(dx, dy, w, h);
    rtl = (dx > sx);
    if (dy > sy || (dy == sy && rtl))
    {
        for (j = h; j-- > 0;)
        {
            unsigned long s =
                (unsigned long)(sy + j) * g_compositor.renderer.stride + sx;
            unsigned long d =
                (unsigned long)(dy + j) * g_compositor.renderer.stride + dx;

            if (rtl)
            {
                for (i = w; i-- > 0;)
                    g_compositor.renderer.px[d + i] = g_compositor.renderer.px[s + i];
            }
            else
            {
                for (i = 0; i < w; i++)
                    g_compositor.renderer.px[d + i] = g_compositor.renderer.px[s + i];
            }
        }
    }
    else
    {
        for (j = 0; j < h; j++)
        {
            unsigned long s = (unsigned long)(sy + j) * g_compositor.renderer.stride + sx;
            unsigned long d = (unsigned long)(dy + j) * g_compositor.renderer.stride + dx;

            for (i = 0; i < w; i++)
                g_compositor.renderer.px[d + i] = g_compositor.renderer.px[s + i];
        }
    }
}

static int rect_minus(const comp_rect_t *r, const comp_rect_t *o,
                      comp_rect_t *out, int cap);
static int clip_visible(cs_window_t *w, uint32_t x, uint32_t y,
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

static void paint_strips_skip(comp_rect_t *strips, int ns, cs_window_t *skip)
{
    int s;

    for (s = 0; s < ns; s++)
    {
        int n = 1;
        int zi;
        int k;

        g_compositor.renderer.clip_a[0] = strips[s];
        for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
        {
            cs_window_t *o = g_compositor.desktop.z_order[zi];
            int m = 0;

            if (o == NULL || o == skip || o->minimized)
                continue;
            for (k = 0; k < n; k++)
            {
                int added;

                if (m >= CLIP_RECTS_MAX)
                    break;
                added = rect_minus(&g_compositor.renderer.clip_a[k], &o->frame,
                                   &g_compositor.renderer.clip_b[m], CLIP_RECTS_MAX - m);
                m += added;
                if (m >= CLIP_RECTS_MAX && k + 1 < n)
                {
                    for (k++; k < n && m < CLIP_RECTS_MAX; k++)
                        g_compositor.renderer.clip_b[m++] = g_compositor.renderer.clip_a[k];
                    break;
                }
            }
            for (k = 0; k < m; k++)
                g_compositor.renderer.clip_a[k] = g_compositor.renderer.clip_b[k];
            n = m;
            if (n <= 0)
                break;
        }
        for (k = 0; k < n; k++)
            paint_desktop_rect(g_compositor.renderer.clip_a[k].x, g_compositor.renderer.clip_a[k].y,
                               g_compositor.renderer.clip_a[k].w, g_compositor.renderer.clip_a[k].h);
    }
}

static void paint_move_gap(cs_window_t *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(oldf, &w->frame, strips);
    paint_strips_skip(strips, ns, w);
}

static void paint_grow_gap(cs_window_t *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(&w->frame, oldf, strips);
    paint_strips_skip(strips, ns, w);
}

static void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg)
{
    if (g_compositor.desktop.current_window == NULL)
        return;
    comp_glyph_clip(x, y, ch, fg, &g_compositor.desktop.current_window->win);
}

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

    if (x1 <= x0 || y1 <= y0 || x0 >= g_compositor.renderer.width || y0 >= g_compositor.renderer.height)
        return 0;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    out->x = (uint32_t)x0;
    out->y = (uint32_t)y0;
    out->w = (uint32_t)(x1 - x0);
    out->h = (uint32_t)(y1 - y0);
    return out->w != 0 && out->h != 0;
}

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
        if (n < cap)
        {
            out[n] = *r;
            n++;
        }
        return n;
    }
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

static int clip_visible(cs_window_t *w, uint32_t x, uint32_t y,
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
    g_compositor.renderer.clip_a[0] = first;
    n = 1;
    for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
    {
        if (g_compositor.desktop.z_order[zi] == w)
        {
            zpos = zi;
            break;
        }
    }
    if (zpos < 0)
        return n;
    for (zi = g_compositor.desktop.window_count - 1; zi > zpos; zi--)
    {
        cs_window_t *o = g_compositor.desktop.z_order[zi];
        int m = 0;

        if (o == NULL || o == w || o->minimized)
            continue;
        for (k = 0; k < n; k++)
        {
            int added;

            if (m >= CLIP_RECTS_MAX)
                break;
            added = rect_minus(&g_compositor.renderer.clip_a[k], &o->frame,
                               &g_compositor.renderer.clip_b[m], CLIP_RECTS_MAX - m);
            m += added;
            if (m >= CLIP_RECTS_MAX && k + 1 < n)
            {
                for (k++; k < n && m < CLIP_RECTS_MAX; k++)
                    g_compositor.renderer.clip_b[m++] = g_compositor.renderer.clip_a[k];
                break;
            }
        }
        for (k = 0; k < m; k++)
            g_compositor.renderer.clip_a[k] = g_compositor.renderer.clip_b[k];
        n = m;
        if (n <= 0)
            return 0;
    }
    return n;
}

static comp_rect_t g_desk_last_bbox;

static uint32_t icon_scale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : g_compositor.renderer.scale;
}

static void paint_resource_glyph(const cs_app_icon_t *icon, uint32_t ix,
                                 uint32_t iy, uint32_t gw, uint32_t gh,
                                 const comp_rect_t *clip)
{
    uint32_t sy;
    uint32_t sx;

    if (icon == NULL || gw == 0 || gh == 0)
        return;
    for (sy = 0; sy < APP_ICON_GLYPH_H; sy++)
    {
        uint32_t y0 = iy + sy * gh / APP_ICON_GLYPH_H;
        uint32_t y1 = iy + (sy + 1) * gh / APP_ICON_GLYPH_H;

        if (y1 <= y0)
            continue;
        sx = 0;
        while (sx < APP_ICON_GLYPH_W)
        {
            uint32_t color = icon->pixels[sy * APP_ICON_GLYPH_W + sx];
            uint32_t start = sx;
            uint32_t x0;
            uint32_t x1;
            uint32_t alpha;

            if (color == 0 || (color >> 24) == 0)
            {
                sx++;
                continue;
            }
            while (sx + 1 < APP_ICON_GLYPH_W &&
                   icon->pixels[sy * APP_ICON_GLYPH_W + sx + 1] == color)
                sx++;
            x0 = ix + start * gw / APP_ICON_GLYPH_W;
            x1 = ix + (sx + 1) * gw / APP_ICON_GLYPH_W;
            alpha = color >> 24;
            if (x1 > x0)
            {
                if (alpha == 255)
                    comp_fill_clip(x0, y0, x1 - x0, y1 - y0,
                                   color & 0x00FFFFFFu, clip);
                else
                    comp_blend_clip(x0, y0, x1 - x0, y1 - y0, color, clip);
            }
            sx++;
        }
    }
}

static void paint_fallback_glyph(uint32_t ix, uint32_t iy, uint32_t gw,
                                 uint32_t gh, const comp_rect_t *clip)
{
    uint32_t x0 = ix + gw * 10 / 64;
    uint32_t y0 = iy + gh * 4 / 48;

    comp_fill_clip(x0, y0, gw * 44 / 64, gh * 38 / 48, 0x003A4A60u, clip);
    comp_fill_clip(x0 + gw * 4 / 64, y0 + gh * 10 / 48, gw * 36 / 64,
                   gh * 24 / 48, 0x002A3646u, clip);
    comp_fill_clip(x0 + gw * 12 / 64, y0 + gh * 18 / 48, gw * 20 / 64,
                   gh >= 24 ? gh * 2 / 48 : 1, 0x00E8E8E8u, clip);
}

static void paint_folder_glyph(uint32_t ix, uint32_t iy, uint32_t gw,
                               uint32_t gh, const comp_rect_t *clip)
{
    uint32_t tab_x = ix + gw * 6 / 64;
    uint32_t tab_y = iy + gh * 5 / 48;
    uint32_t body_x = ix + gw * 4 / 64;
    uint32_t body_y = iy + gh * 11 / 48;

    comp_fill_clip(tab_x, tab_y, gw * 26 / 64, gh * 8 / 48, 0x00D9A626u,
                   clip);
    comp_fill_clip(body_x, body_y, gw * 56 / 64, gh * 31 / 48, 0x00FFC83Du,
                   clip);
    comp_fill_clip(body_x, body_y, gw * 56 / 64,
                   gh >= 48 ? gh * 2 / 48 : 1, 0x00FFE08Au, clip);
}

static void paint_file_glyph(uint32_t ix, uint32_t iy, uint32_t gw,
                             uint32_t gh, const comp_rect_t *clip)
{
    uint32_t px = ix + gw * 14 / 64;
    uint32_t py = iy + gh * 4 / 48;
    uint32_t pw = gw * 36 / 64;
    uint32_t ph = gh * 40 / 48;
    uint32_t fold = gw * 12 / 64;
    uint32_t lh = gh >= 24 ? gh * 2 / 48 : 1;

    comp_fill_clip(px, py, pw, ph, 0x00E8EEF7u, clip);
    comp_fill_clip(px + pw - fold, py, fold, gh * 4 / 48, 0x00B8C6DAu,
                   clip);
    comp_fill_clip(px + pw - gh * 4 / 48, py, gw * 4 / 64, gh * 4 / 48,
                   0x00B8C6DAu, clip);
    comp_fill_clip(px + pw * 2 / 8, py + ph * 3 / 10, pw * 4 / 8, lh,
                   0x006B8DB8u, clip);
    comp_fill_clip(px + pw * 2 / 8, py + ph * 5 / 10, pw * 4 / 8, lh,
                   0x006B8DB8u, clip);
    comp_fill_clip(px + pw * 2 / 8, py + ph * 7 / 10, pw * 5 / 16, lh,
                   0x006B8DB8u, clip);
}

static void paint_icon_label(const char *label, const comp_rect_t *card,
                             uint32_t s, int sel, const comp_rect_t *clip)
{
    const cs_desk_icon_style_t *st = g_compositor.desktop.icon_style(&g_compositor.desktop);
    unsigned long len = 0;
    unsigned long bi = 0;
    uint32_t cells = 0;
    uint32_t maxc;
    uint32_t font_w = st->font_w * s;
    uint32_t label_y = card->y + (st->glyph_h + st->label_gap) * s;
    uint32_t text_w;
    uint32_t lx;
    uint32_t fg = sel ? st->label_sel_fg : st->label_fg;

    if (label == NULL || label[0] == '\0' || font_w == 0)
        return;
    while (label[len] != '\0')
        len++;
    maxc = card->w / font_w;
    while (bi < len)
    {
        uint32_t cp;
        unsigned long nb;
        int c = 1;

        if (tfont_utf8((const uint8_t *)label + bi, len - bi, &cp, &nb) !=
            0)
        {
            cp = '?';
            nb = 1;
        }
        if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &c) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (c < 1)
            c = 1;
        if (c > 2)
            c = 2;
        if (cells + (uint32_t)c > maxc)
            break;
        cells += (uint32_t)c;
        bi += nb;
    }
    if (bi == 0 || cells == 0)
        return;
    text_w = cells * font_w;
    lx = card->x + (card->w > text_w ? (card->w - text_w) / 2 : 0);
    comp_text_clip(lx, label_y, label, bi, fg, clip);
}

static void paint_rename_box(int n, const comp_rect_t *card, uint32_t s,
                             const comp_rect_t *clip)
{
    const cs_desk_icon_style_t *st = g_compositor.desktop.icon_style(&g_compositor.desktop);
    const char *text = g_compositor.desktop.rename_text(&g_compositor.desktop);
    unsigned long len = (unsigned long)g_compositor.desktop.rename_len(&g_compositor.desktop);
    uint32_t ch = COMP_FONT_H * s;
    uint32_t label_y = card->y + (st->glyph_h + st->label_gap) * s;
    uint32_t text_w = comp_text_width(text, len);
    uint32_t bpad = 6 * s;
    uint32_t bw = card->w;
    uint32_t bh = ch + 4 * s;
    int32_t bx;
    uint32_t by = label_y >= 2 * s ? label_y - 2 * s : 0;
    comp_rect_t bclip;

    if (text_w + 2 * bpad + 2 * s > bw)
        bw = text_w + 2 * bpad + 2 * s;
    if (bw > g_compositor.renderer.width - 2 * (uint32_t)s)
        bw = g_compositor.renderer.width - 2 * (uint32_t)s;
    bx = (int32_t)(card->x + card->w / 2) - (int32_t)(bw / 2);
    if (bx < 0)
        bx = 0;
    if ((uint32_t)bx + bw > g_compositor.renderer.width)
        bx = g_compositor.renderer.width > bw ? (int32_t)(g_compositor.renderer.width - bw) : 0;
    bclip.x = (uint32_t)bx;
    bclip.y = by;
    bclip.w = bw;
    bclip.h = bh;
    comp_fill_round_clip((uint32_t)bx, by, bw, bh, 2u * s, COMP_ROUND_ALL,
                         COMP_ACCENT, clip);
    if (bw > 2u * s && bh > 2u * s)
        comp_fill_round_clip((uint32_t)bx + s, by + s, bw - 2u * s,
                             bh - 2u * s, 2u * s > s ? s : 0,
                             COMP_ROUND_ALL, 0x001E1E1Eu, &bclip);
    if (len > 0)
        comp_text_clip((uint32_t)bx + bpad, label_y, text, len, 0x00FFFFFFu,
                       &bclip);
    {
        uint32_t cx = (uint32_t)bx + bpad + text_w;
        uint32_t maxx = (uint32_t)bx + bw > 2 * s ? (uint32_t)bx + bw - 2 * s
                                                  : (uint32_t)bx;

        if (cx > maxx)
            cx = maxx;
        comp_fill_clip(cx, label_y, s < 1 ? 1 : s, ch, 0x00FFFFFFu, &bclip);
    }
    (void)n;
}

static void paint_icon_at(int n)
{
    const cs_desk_icon_style_t *st = g_compositor.desktop.icon_style(&g_compositor.desktop);
    comp_rect_t r;
    comp_rect_t scr;
    comp_rect_t glyph_clip;
    uint32_t s;
    uint32_t gw;
    uint32_t gh;
    uint32_t gx;
    uint32_t gy;
    bool sel;
    int kind;

    if (n < 0 || n >= g_compositor.desktop.icon_count(&g_compositor.desktop))
        return;
    g_compositor.desktop.icon_rect(&g_compositor.desktop, n, &r);
    if (r.w == 0 || r.h == 0)
        return;
    s = icon_scale();
    scr.x = 0;
    scr.y = 0;
    scr.w = g_compositor.renderer.width;
    scr.h = g_compositor.renderer.height;
    sel = g_compositor.desktop.is_selected(&g_compositor.desktop, n);
    if (sel)
        comp_fill_round_clip(r.x, r.y, r.w, r.h, 5u * s, COMP_ROUND_ALL,
                             st->sel_bg, &scr);
    gw = st->glyph_w * s;
    gh = st->glyph_h * s;
    gx = r.x + (r.w > gw ? (r.w - gw) / 2 : 0);
    gy = r.y;
    glyph_clip.x = gx;
    glyph_clip.y = gy;
    glyph_clip.w = gw;
    glyph_clip.h = gh;
    kind = g_compositor.desktop.item_kind(&g_compositor.desktop, n);
    if (kind == DESK_KIND_APP)
    {
        const char *app = g_compositor.desktop.item_app(&g_compositor.desktop, n);
        const cs_app_icon_t *res = app != NULL ? app_icons_lookup(app) : NULL;

        if (res != NULL)
            paint_resource_glyph(res, gx, gy, gw, gh, &glyph_clip);
        else
            paint_fallback_glyph(gx, gy, gw, gh, &glyph_clip);
    }
    else if (kind == DESK_KIND_FOLDER)
        paint_folder_glyph(gx, gy, gw, gh, &glyph_clip);
    else
        paint_file_glyph(gx, gy, gw, gh, &glyph_clip);
    if (g_compositor.desktop.rename_active_for(&g_compositor.desktop, n))
        paint_rename_box(n, &r, s, &scr);
    else
        paint_icon_label(g_compositor.desktop.item_label(&g_compositor.desktop, n), &r, s, sel, &scr);
}

static int rect_overlaps_window(const comp_rect_t *r)
{
    cs_window_t *w;

    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        if (w->minimized)
            continue;
        if (r->x < w->frame.x + w->frame.w &&
            w->frame.x < r->x + r->w && r->y < w->frame.y + w->frame.h &&
            w->frame.y < r->y + r->h)
            return 1;
    }
    return 0;
}

void repaint_desktop_icons(void)
{
    comp_rect_t nb;
    comp_rect_t u;
    int have = g_compositor.desktop.icons_bbox(&g_compositor.desktop, &nb);
    int had = g_desk_last_bbox.w != 0 && g_desk_last_bbox.h != 0;

    if (!have && !had)
        return;
    if (have && had)
    {
        uint32_t x1 = g_desk_last_bbox.x + g_desk_last_bbox.w;
        uint32_t y1 = g_desk_last_bbox.y + g_desk_last_bbox.h;
        uint32_t nx1 = nb.x + nb.w;
        uint32_t ny1 = nb.y + nb.h;

        u = g_desk_last_bbox;
        if (nb.x < u.x)
            u.x = nb.x;
        if (nb.y < u.y)
            u.y = nb.y;
        if (nx1 > x1)
            x1 = nx1;
        if (ny1 > y1)
            y1 = ny1;
        u.w = x1 - u.x;
        u.h = y1 - u.y;
    }
    else if (have)
        u = nb;
    else
        u = g_desk_last_bbox;
    if (rect_overlaps_window(&u))
        repaint_all_composite();
    else
        paint_desktop_rect(u.x, u.y, u.w, u.h);
    if (have)
        g_desk_last_bbox = nb;
    else
    {
        g_desk_last_bbox.x = 0;
        g_desk_last_bbox.y = 0;
        g_desk_last_bbox.w = 0;
        g_desk_last_bbox.h = 0;
    }
}

static void paint_desktop_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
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
    scr.w = g_compositor.renderer.width;
    scr.h = g_compositor.renderer.height;
    {
        const uint32_t *bg = g_compositor.desktop.background_pixels(&g_compositor.desktop);

        if (bg != NULL)
        {
            uint64_t x1 = (uint64_t)x + w;
            uint64_t y1 = (uint64_t)y + h;
            uint32_t cx0 = x < g_compositor.renderer.width ? x : g_compositor.renderer.width;
            uint32_t cy0 = y < g_compositor.renderer.height ? y : g_compositor.renderer.height;
            uint32_t cx1;
            uint32_t cy1;
            uint32_t row;

            if (x1 > g_compositor.renderer.width)
                x1 = g_compositor.renderer.width;
            if (y1 > g_compositor.renderer.height)
                y1 = g_compositor.renderer.height;
            cx1 = (uint32_t)x1;
            cy1 = (uint32_t)y1;
            if (cx1 > cx0 && cy1 > cy0)
            {
                render_mark_dirty(cx0, cy0, cx1 - cx0, cy1 - cy0);
                for (row = cy0; row < cy1; row++)
                {
                    unsigned long off = (unsigned long)row * g_compositor.renderer.stride + cx0;
                    unsigned long boff =
                        (unsigned long)row * g_compositor.renderer.width + cx0;

                    memcpy(&g_compositor.renderer.px[off], &bg[boff],
                           (unsigned long)(cx1 - cx0) * sizeof(uint32_t));
                }
            }
        }
        else
        {
            comp_fill_clip(x, y, w, h, COMP_BG_RGB, &scr);
            for (j = (y + 7) / 8 * 8; j < y + h && j < g_compositor.renderer.height; j += 8)
                comp_fill_clip(x, j, w, 1, DESK_STRIPE, &scr);
        }
    }
    {
        int n;

        /* 重绘区只要和某个图标相交，就把该图标补画一遍 */
        for (n = 0; n < g_compositor.desktop.icon_count(&g_compositor.desktop); n++)
        {
            comp_rect_t ir;

            g_compositor.desktop.icon_rect(&g_compositor.desktop, n, &ir);
            if (ir.w == 0 || ir.h == 0)
                continue;
            if (x < ir.x + ir.w && ir.x < x + w && y < ir.y + ir.h &&
                ir.y < y + h)
                paint_icon_at(n);
        }
    }
    bh = g_compositor.taskbar.height(&g_compositor.taskbar);
    if (g_compositor.renderer.height <= bh || y >= g_compositor.renderer.height)
        return;
    by = g_compositor.renderer.height - bh;
    ry0 = y > by ? by : by;
    ry1 = y + h < g_compositor.renderer.height ? y + h : g_compositor.renderer.height;
    if (ry1 <= ry0)
        return;
    clip.x = x;
    clip.y = ry0;
    clip.w = w;
    clip.h = ry1 - ry0;
    comp_fill_clip(x, ry0, w, ry1 - ry0, TASKBAR_BG, &clip);
    if (by >= ry0 && by < ry1)
        comp_fill_clip(x, by, w, 1, TASKBAR_BORDER, &clip);
}

static uint32_t title_h(void)
{
    return COMP_TITLE_H * g_compositor.renderer.scale;
}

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

static void buf_glyph_cp(uint32_t *buf, uint32_t stride, uint32_t bw,
                         uint32_t bh, uint32_t x, uint32_t y, uint32_t cp,
                         uint32_t fg)
{
    const uint8_t *a;
    uint32_t r;
    uint32_t c;
    int cells = 1;

    if (buf == NULL)
        return;
    a = tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells);
    if (a == NULL)
    {
        log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
        g_compositor.fatal(&g_compositor, "font: glyph unavailable");
    }
    if (cells < 1)
        cells = 1;
    if (cells > 2)
        cells = 2;
    {
        uint32_t cw = (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        uint32_t chh = COMP_FONT_H * g_compositor.renderer.scale;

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
    }
}

static void buf_glyph(uint32_t *buf, uint32_t stride, uint32_t bw,
                      uint32_t bh, uint32_t x, uint32_t y, char ch,
                      uint32_t fg)
{
    buf_glyph_cp(buf, stride, bw, bh, x, y, (uint8_t)ch, fg);
}

void win_dirty_rect(cs_window_t *w, uint32_t x, uint32_t y,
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
    cs_window_t *cw = g_compositor.desktop.current_window;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;

    if (cw == NULL || cw->minimized || cw->buf == NULL)
        return;
    buf_fill_rect(cw->buf, cw->bw, cw->bw, cw->bh, x, y, w, h, color);
    x0 = x < cw->bw ? x : cw->bw;
    y0 = y < cw->bh ? y : cw->bh;
    x1 = x + w > cw->bw ? cw->bw : x + w;
    y1 = y + h > cw->bh ? cw->bh : y + h;
    if (x1 > x0 && y1 > y0)
        win_dirty_rect(cw, x0, y0, x1 - x0, y1 - y0);
}

void exec_text(const uint8_t *p, unsigned long len)
{
    uint32_t x;
    uint32_t y;
    uint32_t color;
    uint32_t cw;
    uint32_t chh;
    unsigned long n;
    cs_window_t *w = g_compositor.desktop.current_window;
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
    cw = COMP_FONT_W * g_compositor.renderer.scale;
    chh = COMP_FONT_H * g_compositor.renderer.scale;
    {
        unsigned long i = 0;
        uint32_t dx = 0;

        while (i < n)
        {
            uint32_t cp;
            unsigned long nb;
            int cells = 1;

            if (tfont_utf8(p + 14 + i, n - i, &cp, &nb) != 0)
            {
                cp = '?';
                nb = 1;
            }
            if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells) == NULL)
            {
                log_failure("FONT", "glyph U+%x unavailable, halting\n",
                            cp);
                g_compositor.fatal(&g_compositor, "font: glyph unavailable");
            }
            if (cells < 1)
                cells = 1;
            if (cells > 2)
                cells = 2;
            buf_glyph_cp(w->buf, w->bw, w->bw, w->bh, x + dx, y, cp,
                         color);
            dx += (uint32_t)cells * cw;
            i += nb;
        }
        x0 = x < w->bw ? x : w->bw;
        y0 = y < w->bh ? y : w->bh;
        x1 = x + dx > w->bw ? w->bw : x + dx;
        y1 = y + chh > w->bh ? w->bh : y + chh;
        if (x1 > x0 && y1 > y0)
            win_dirty_rect(w, x0, y0, x1 - x0, y1 - y0);
    }
}

void exec_scroll(const uint8_t *p, unsigned long len)
{
    uint32_t x;
    uint32_t y;
    uint32_t wdt;
    uint32_t hgt;
    uint32_t dy;
    uint32_t color;
    cs_window_t *w = g_compositor.desktop.current_window;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;
    uint32_t i;
    uint32_t j;

    if (len < 24)
        return;
    x = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    y = (uint32_t)p[4] | ((uint32_t)p[5] << 8) |
        ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    wdt = (uint32_t)p[8] | ((uint32_t)p[9] << 8) |
          ((uint32_t)p[10] << 16) | ((uint32_t)p[11] << 24);
    hgt = (uint32_t)p[12] | ((uint32_t)p[13] << 8) |
          ((uint32_t)p[14] << 16) | ((uint32_t)p[15] << 24);
    dy = (uint32_t)p[16] | ((uint32_t)p[17] << 8) |
         ((uint32_t)p[18] << 16) | ((uint32_t)p[19] << 24);
    color = (uint32_t)p[20] | ((uint32_t)p[21] << 8) |
            ((uint32_t)p[22] << 16) | ((uint32_t)p[23] << 24);

    if (w == NULL || w->minimized || w->buf == NULL || wdt == 0 || hgt == 0 ||
        dy == 0)
        return;
    if (x >= w->bw || y >= w->bh)
        return;
    x0 = x;
    y0 = y;
    x1 = x + wdt > w->bw ? w->bw : x + wdt;
    y1 = y + hgt > w->bh ? w->bh : y + hgt;
    if (x1 <= x0 || y1 <= y0)
        return;
    if (dy >= y1 - y0)
    {
        for (j = y0; j < y1; j++)
            for (i = x0; i < x1; i++)
                w->buf[(unsigned long)j * w->bw + i] = color;
    }
    else
    {
        for (j = y0; j + dy < y1; j++)
            for (i = x0; i < x1; i++)
                w->buf[(unsigned long)j * w->bw + i] =
                    w->buf[(unsigned long)(j + dy) * w->bw + i];
        for (; j < y1; j++)
            for (i = x0; i < x1; i++)
                w->buf[(unsigned long)j * w->bw + i] = color;
    }
    win_dirty_rect(w, x0, y0, x1 - x0, y1 - y0);
}

static void composite_win(cs_window_t *w)
{
    int n;
    int k;

    if (w == NULL || w->minimized || w->buf == NULL || !w->has_content ||
        !w->dirty_valid || w->frame_open)
        return;
    n = clip_visible(w, w->win.x, w->win.y, w->win.w, w->win.h);
    for (k = 0; k < n; k++)
    {
        comp_rect_t *r = &g_compositor.renderer.clip_a[k];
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
        uint32_t wr = frame_radius(w);

        if (x1 <= x0 || y1 <= y0 || x0 >= g_compositor.renderer.width || y0 >= g_compositor.renderer.height)
            continue;
        if (x1 > g_compositor.renderer.width)
            x1 = g_compositor.renderer.width;
        if (y1 > g_compositor.renderer.height)
            y1 = g_compositor.renderer.height;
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
                if (wr != 0 &&
                    (j < w->frame.y + wr ||
                     j >= w->frame.y + w->frame.h - wr) &&
                    !comp_round_contains(w->frame.x, w->frame.y,
                                         w->frame.w, w->frame.h, wr,
                                         COMP_ROUND_ALL, i, j))
                    continue;
                g_compositor.renderer.px[(unsigned long)j * g_compositor.renderer.stride + i] =
                    w->buf[(unsigned long)by * w->bw + bx];
            }
        }
        render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    }
    w->dirty_valid = 0;
    w->shown_seq = w->dirty_seq;
    w->damage_shown = 1;
}

static void composite_pending()
{
    int zi;

    for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
        composite_win(g_compositor.desktop.z_order[zi]);
}

static void repaint_all_composite(void)
{
    int zi;

    paint_desktop_rect(0, 0, g_compositor.renderer.width, g_compositor.renderer.height);
    for (zi = 0; zi < g_compositor.desktop.window_count; zi++)
    {
        cs_window_t *w = g_compositor.desktop.z_order[zi];

        if (w == NULL || w->minimized)
            continue;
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
        frame_paint(w);
    }
    g_compositor.taskbar.paint(&g_compositor.taskbar);
    g_compositor.desktop.layout_generation++;
}

/* ---- cs_renderer_t ??????????????????? ---- */
static int renderer_init(cs_renderer_t *self, uint32_t *front, uint32_t stride,
                         uint32_t width, uint32_t height, uint32_t phys_w_mm)
{
    (void)self;
    return render_init(front, stride, width, height, phys_w_mm);
}

static void renderer_present(cs_renderer_t *self)
{
    (void)self;
    present_frame();
}

static void renderer_clear(cs_renderer_t *self)
{
    (void)self;
    clear_screen();
}

static int renderer_poll_reinit(cs_renderer_t *self)
{
    (void)self;
    return display_poll_reinit();
}

static void renderer_paint_desktop_rect(cs_renderer_t *self, uint32_t x,
                                        uint32_t y, uint32_t w, uint32_t h)
{
    (void)self;
    paint_desktop_rect(x, y, w, h);
}

static void renderer_paint_move_gap(cs_renderer_t *self, cs_window_t *w,
                                    const comp_rect_t *oldf)
{
    (void)self;
    paint_move_gap(w, oldf);
}

static void renderer_paint_grow_gap(cs_renderer_t *self, cs_window_t *w,
                                    const comp_rect_t *oldf)
{
    (void)self;
    paint_grow_gap(w, oldf);
}

static void renderer_composite_pending(cs_renderer_t *self)
{
    (void)self;
    composite_pending();
}

static void renderer_repaint_all_composite(cs_renderer_t *self)
{
    (void)self;
    repaint_all_composite();
}

static void renderer_fill(cs_renderer_t *self, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h, uint32_t color)
{
    (void)self;
    comp_fill(x, y, w, h, color);
}

static void renderer_fill_clip(cs_renderer_t *self, uint32_t x, uint32_t y,
                               uint32_t w, uint32_t h, uint32_t color,
                               const comp_rect_t *clip)
{
    (void)self;
    comp_fill_clip(x, y, w, h, color, clip);
}

static void renderer_fill_round_clip(cs_renderer_t *self, uint32_t x,
                                     uint32_t y, uint32_t w, uint32_t h,
                                     uint32_t radius, uint8_t corners,
                                     uint32_t color, const comp_rect_t *clip)
{
    (void)self;
    comp_fill_round_clip(x, y, w, h, radius, corners, color, clip);
}

static int renderer_round_contains(cs_renderer_t *self, uint32_t x, uint32_t y,
                                   uint32_t w, uint32_t h, uint32_t radius,
                                   uint8_t corners, uint32_t px, uint32_t py)
{
    (void)self;
    return comp_round_contains(x, y, w, h, radius, corners, px, py);
}

static int renderer_round_span(cs_renderer_t *self, uint32_t x, uint32_t y,
                               uint32_t w, uint32_t h, uint32_t radius,
                               uint8_t corners, uint32_t py, uint32_t *sx0,
                               uint32_t *sx1)
{
    (void)self;
    return comp_round_span(x, y, w, h, radius, corners, py, sx0, sx1);
}

static void renderer_glyph_clip(cs_renderer_t *self, uint32_t x, uint32_t y,
                                char ch, uint32_t fg,
                                const comp_rect_t *clip)
{
    (void)self;
    comp_glyph_clip(x, y, ch, fg, clip);
}

static void renderer_glyph(cs_renderer_t *self, uint32_t x, uint32_t y,
                           char ch, uint32_t fg)
{
    (void)self;
    comp_glyph(x, y, ch, fg);
}

static uint32_t renderer_text_clip(cs_renderer_t *self, uint32_t x, uint32_t y,
                                   const char *s, unsigned long n,
                                   uint32_t fg, const comp_rect_t *clip)
{
    (void)self;
    return comp_text_clip(x, y, s, n, fg, clip);
}

static uint32_t renderer_text_width(cs_renderer_t *self, const char *s,
                                    unsigned long n)
{
    (void)self;
    return comp_text_width(s, n);
}

static void renderer_blit_rect(cs_renderer_t *self, uint32_t sx, uint32_t sy,
                               uint32_t w, uint32_t h, uint32_t dx, uint32_t dy)
{
    (void)self;
    blit_rect(sx, sy, w, h, dx, dy);
}

static uint32_t renderer_title_h(cs_renderer_t *self)
{
    (void)self;
    return title_h();
}

void cs_renderer_init(cs_renderer_t *self, cs_compositor_t *owner)
{
    memset(self, 0, sizeof(*self));
    self->owner = owner;
    self->scale = 1;
    self->init = renderer_init;
    self->present = renderer_present;
    self->clear = renderer_clear;
    self->poll_reinit = renderer_poll_reinit;
    self->paint_desktop_rect = renderer_paint_desktop_rect;
    self->paint_move_gap = renderer_paint_move_gap;
    self->paint_grow_gap = renderer_paint_grow_gap;
    self->composite_pending = renderer_composite_pending;
    self->repaint_all_composite = renderer_repaint_all_composite;
    self->fill = renderer_fill;
    self->fill_clip = renderer_fill_clip;
    self->fill_round_clip = renderer_fill_round_clip;
    self->round_contains = renderer_round_contains;
    self->round_span = renderer_round_span;
    self->glyph_clip = renderer_glyph_clip;
    self->glyph = renderer_glyph;
    self->text_clip = renderer_text_clip;
    self->text_width = renderer_text_width;
    self->blit_rect = renderer_blit_rect;
    self->title_h = renderer_title_h;
}

/* cwidget ????/?????compositor ??? cw_button_t */
void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    comp_rect_t clip;

    clip.x = 0;
    clip.y = 0;
    clip.w = g_compositor.renderer.width;
    clip.h = g_compositor.renderer.height;
    g_compositor.renderer.fill_clip(&g_compositor.renderer, x, y, w, h,
                                    color, &clip);
}

void cw_text(uint32_t x, uint32_t y, uint32_t color, const char *s,
             unsigned long n)
{
    comp_rect_t clip;

    clip.x = 0;
    clip.y = 0;
    clip.w = g_compositor.renderer.width;
    clip.h = g_compositor.renderer.height;
    g_compositor.renderer.text_clip(&g_compositor.renderer, x, y, s, n,
                                    color, &clip);
}
