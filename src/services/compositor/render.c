#include "comp.h"
#include "fatal.h"
#include "app_icons.h"
#include "calendar.h"
#include "cursor.h"
#include "frame.h"
#include "i18n.h"
#include "ime.h"
#include "menu.h"
#include "startmenu.h"
#include "switcher.h"
#include "widget.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fbinfo.h>
#include <unistd.h>
#include <abi.h>

#define COMP_TITLE_H 32
#define TASKBAR_H 44
#define DESK_STRIPE 0x001A1A1Au
#define TASKBAR_BG 0x001C1C1Cu
#define TASKBAR_BORDER 0x00303030u
#define TASKBTN_FACE 0x00282828u

#define WINBTN_LABEL_W 10
#define WINBTN_LABEL_MINW 44

uint32_t g_scale = 1;

cs_button_t g_settings_btn;

static void settings_btn_build(cs_button_t *b);

/* 每行在内存里占多少个 4Bytes */
uint32_t g_stride;

/* 屏幕可见宽度（像素） */
uint32_t g_width;
/* 屏幕可见高度（像素） */
uint32_t g_height;

/* 显示器物理宽度（毫米）*/
uint32_t g_phys_w_mm;

/* 屏幕中心坐标 */
uint32_t g_cx;
uint32_t g_cy;

/* 屏幕最大坐标 */
uint32_t g_max_x;
uint32_t g_max_y;

/* 前台缓冲区（显存映射） */
uint32_t *g_front;
/* 后台缓冲区（双缓冲） */
static uint32_t *g_back;
/* 当前显示的缓冲区：g_front / g_back */
uint32_t *g_px;

int g_dirty;

#define RENDER_DIRTY_MAX 64
static comp_rect_t g_render_dirty[RENDER_DIRTY_MAX];
static int g_render_dirty_count;
static int g_cursor_drawn;
static comp_rect_t g_cursor_drawn_rect;
static comp_rect_t g_menu_shown_rect;
static comp_rect_t g_band_shown_rect;
static comp_rect_t g_switcher_shown_rect;
static comp_rect_t g_startmenu_shown_rect;
static comp_rect_t g_calendar_shown_rect;
static comp_rect_t g_ime_shown_rect;

#define CLIP_RECTS_MAX 64

static comp_rect_t g_clip_a[CLIP_RECTS_MAX];
static comp_rect_t g_clip_b[CLIP_RECTS_MAX];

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

    if (w == 0 || h == 0 || g_width == 0 || g_height == 0)
        return 0;
    x1 = (uint64_t)x + w;
    y1 = (uint64_t)y + h;
    if (x >= g_width || y >= g_height)
        return 0;
    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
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

/* 记录场景缓冲区 g_px 的脏矩形，present_frame 只拷贝这些区域 */
static void render_mark_dirty(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (!rect_list_add(g_render_dirty, &g_render_dirty_count,
                       RENDER_DIRTY_MAX, x, y, w, h))
        return;
    g_dirty = 1;
}

static void render_copy_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t i;
    uint32_t j;

    if (g_front == NULL || g_px == NULL || w == 0 || h == 0)
        return;
    if (x >= g_width || y >= g_height)
        return;
    if (x + w > g_width)
        w = g_width - x;
    if (y + h > g_height)
        h = g_height - y;
    if (w == 0 || h == 0)
        return;
    for (j = 0; j < h; j++)
    {
        unsigned long off = (unsigned long)(y + j) * g_stride + x;

        for (i = 0; i < w; i++)
            g_front[off + i] = g_px[off + i];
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
int render_init(uint32_t *px, uint32_t stride, uint32_t w, uint32_t h,
                uint32_t phys_w_mm)
{
    uint64_t npx;
    unsigned long i;
    uint32_t *old_back = g_back;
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

    g_front = px;
    g_back = back;
    g_stride = stride;
    g_width = w;
    g_height = h;
    if (old_back != NULL && old_back != g_back)
        free(old_back);
    log_success("COMP", "double buffer %uKB\n", (unsigned)(npx * 4 / 1024));

    g_px = g_back;
    g_phys_w_mm = phys_w_mm;
    g_scale = 1;
    if (g_phys_w_mm != 0 && g_width != 0)
    {
        /* DPI计算公式：dpi = g_width * 25.4 / g_phys_w_mm */
        float dpi = (float)g_width * 25.4f / (float)g_phys_w_mm;
        if (dpi > 140.0f)
            g_scale = 2;
    }
    else if (g_height >= 1600)
    {
        g_scale = 2;
    }

    g_cx = g_width / 2;
    g_cy = g_height / 2;
    g_max_x = g_width > 0 ? g_width - 1 : 0;
    g_max_y = g_height > 0 ? g_height - 1 : 0;
    settings_btn_build(&g_settings_btn);
    cursor_init();
    for (i = 0; i < (unsigned long)npx; i++)
        g_px[i] = COMP_BG_RGB;
    /* 标记为脏帧触发后备缓冲区更新 */
    g_render_dirty_count = 0;
    g_cursor_drawn = 0;
    g_menu_shown_rect.x = 0;
    g_menu_shown_rect.y = 0;
    g_menu_shown_rect.w = 0;
    g_menu_shown_rect.h = 0;
    g_band_shown_rect.x = 0;
    g_band_shown_rect.y = 0;
    g_band_shown_rect.w = 0;
    g_band_shown_rect.h = 0;
    g_switcher_shown_rect.x = 0;
    g_switcher_shown_rect.y = 0;
    g_switcher_shown_rect.w = 0;
    g_switcher_shown_rect.h = 0;
    g_startmenu_shown_rect.x = 0;
    g_startmenu_shown_rect.y = 0;
    g_startmenu_shown_rect.w = 0;
    g_startmenu_shown_rect.h = 0;
    g_calendar_shown_rect.x = 0;
    g_calendar_shown_rect.y = 0;
    g_calendar_shown_rect.w = 0;
    g_calendar_shown_rect.h = 0;
    g_ime_shown_rect.x = 0;
    g_ime_shown_rect.y = 0;
    g_ime_shown_rect.w = 0;
    g_ime_shown_rect.h = 0;
    render_mark_dirty(0, 0, g_width, g_height);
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

    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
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

void present_frame()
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

    if (!g_dirty)
        return;
    g_dirty = 0;
    if (g_front == NULL || g_px == g_front)
    {
        g_render_dirty_count = 0;
        return;
    }
    /* 先只拷贝场景脏矩形；旧光标区域也从场景恢复，再叠加当前光标 */
    if (g_cursor_drawn)
    {
        render_copy_rect(g_cursor_drawn_rect.x, g_cursor_drawn_rect.y,
                         g_cursor_drawn_rect.w, g_cursor_drawn_rect.h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                            g_cursor_drawn_rect.x, g_cursor_drawn_rect.y,
                            g_cursor_drawn_rect.w, g_cursor_drawn_rect.h);
    }
    for (i = 0; i < g_render_dirty_count; i++)
    {
        comp_rect_t *r = &g_render_dirty[i];

        render_copy_rect(r->x, r->y, r->w, r->h);
        (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                            r->x, r->y, r->w, r->h);
    }
    g_render_dirty_count = 0;
    /* 弹出菜单/框选矩形位于场景之上、光标之下：先从场景恢复旧/新区域，
     * 再叠加到前台；场景缓冲区始终不含这些 overlay 像素 */
    menu_vis = menu_bounds(&menu_rect);
    band_vis = desktop_band_rect(&band_rect);
    sw_vis = switcher_bounds(&sw_rect);
    sm_vis = startmenu_bounds(&sm_rect);
    ime_vis = ime_bounds(&ime_rect);
    cal_vis = calendar_bounds(&cal_rect);
    if (g_menu_shown_rect.w != 0 && g_menu_shown_rect.h != 0)
    {
        comp_rect_t u = g_menu_shown_rect;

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
    if (g_band_shown_rect.w != 0 && g_band_shown_rect.h != 0)
    {
        comp_rect_t u = g_band_shown_rect;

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
    if (g_switcher_shown_rect.w != 0 && g_switcher_shown_rect.h != 0)
    {
        comp_rect_t u = g_switcher_shown_rect;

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
    if (g_startmenu_shown_rect.w != 0 && g_startmenu_shown_rect.h != 0)
    {
        comp_rect_t u = g_startmenu_shown_rect;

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
    if (g_ime_shown_rect.w != 0 && g_ime_shown_rect.h != 0)
    {
        comp_rect_t u = g_ime_shown_rect;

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
    if (g_calendar_shown_rect.w != 0 && g_calendar_shown_rect.h != 0)
    {
        comp_rect_t u = g_calendar_shown_rect;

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
        band_draw_overlay(g_front, g_stride, &band_rect);
        g_band_shown_rect = band_rect;
    }
    else
    {
        g_band_shown_rect.x = 0;
        g_band_shown_rect.y = 0;
        g_band_shown_rect.w = 0;
        g_band_shown_rect.h = 0;
    }
    if (menu_vis)
    {
        menu_draw_overlay(g_front, g_stride, g_width, g_height);
        g_menu_shown_rect = menu_rect;
    }
    else
    {
        g_menu_shown_rect.x = 0;
        g_menu_shown_rect.y = 0;
        g_menu_shown_rect.w = 0;
        g_menu_shown_rect.h = 0;
    }
    if (sw_vis)
    {
        switcher_draw_overlay(g_front, g_stride, g_width, g_height);
        g_switcher_shown_rect = sw_rect;
    }
    else
    {
        g_switcher_shown_rect.x = 0;
        g_switcher_shown_rect.y = 0;
        g_switcher_shown_rect.w = 0;
        g_switcher_shown_rect.h = 0;
    }
    if (sm_vis)
    {
        startmenu_draw_overlay(g_front, g_stride, g_width, g_height);
        g_startmenu_shown_rect = sm_rect;
    }
    else
    {
        g_startmenu_shown_rect.x = 0;
        g_startmenu_shown_rect.y = 0;
        g_startmenu_shown_rect.w = 0;
        g_startmenu_shown_rect.h = 0;
    }
    if (ime_vis)
    {
        ime_draw_overlay(g_front, g_stride, g_width, g_height);
        g_ime_shown_rect = ime_rect;
    }
    else
    {
        g_ime_shown_rect.x = 0;
        g_ime_shown_rect.y = 0;
        g_ime_shown_rect.w = 0;
        g_ime_shown_rect.h = 0;
    }
    if (cal_vis)
    {
        calendar_draw_overlay(g_front, g_stride, g_width, g_height);
        g_calendar_shown_rect = cal_rect;
    }
    else
    {
        g_calendar_shown_rect.x = 0;
        g_calendar_shown_rect.y = 0;
        g_calendar_shown_rect.w = 0;
        g_calendar_shown_rect.h = 0;
    }
    /* 光标是独立 overlay：场景缓冲区永远不含光标，最后一次叠加到前台 */
    cursor_overlay(g_front, g_stride, g_width, g_height, g_cx, g_cy);
    cursor_current_rect(&g_cursor_drawn_rect);
    g_cursor_drawn = 1;
    (void)rect_list_add(g_flush_rects, &nflush, flush_max,
                        g_cursor_drawn_rect.x, g_cursor_drawn_rect.y,
                        g_cursor_drawn_rect.w, g_cursor_drawn_rect.h);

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

static int g_fb_unstable;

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
                g_fb_unstable = 0;
                return 0;
            }
        }
        sleep(2);
    }
    if (got && !g_fb_unstable)
    {
        g_fb_unstable = 1;
        log_failure("COMP", "fb info unstable %ux%u pitch %u bpp %u\n",
                    info->width, info->height, info->pitch, info->bpp);
    }
    return -1;
}

/* 实时适配当前分辨率 */
int display_poll_reinit()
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
    if (info.width == g_width && info.height == g_height &&
        info.pitch / 4 == g_stride)
        return 0;
    ocx = g_cx;
    ocy = g_cy;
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
    (void)g_desktop.background_init(&g_desktop, g_width, g_height);
    g_cx = clamp_u32((int)ocx, g_max_x);
    g_cy = clamp_u32((int)ocy, g_max_y);
    cursor_invalidate();
    log_success("COMP", "display reinit %ux%u stride %u\n",
                g_width, g_height, g_stride);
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
        win_sync_client(w);
    }
    repaint_all();
    for (w = win_first(); w != NULL; w = win_next(w))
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
    g_desktop.layout_generation++;
    return 1;
}

uint32_t taskbar_h()
{
    return TASKBAR_H * g_scale;
}

void clear_screen()
{
    cursor_invalidate();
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
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    for (j = y0; j < y1; j++)
    {
        for (i = x0; i < x1; i++)
            g_px[(unsigned long)j * g_stride + i] = color;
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

int comp_round_contains(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t radius, uint8_t corners,
                        uint32_t px, uint32_t py)
{
    return round_pixel_center_inside(px, py, x, y, w, h, radius, corners);
}

int comp_round_span(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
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

void comp_fill_round_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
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

    if (x1 <= x0 || y1 <= y0 || g_px == NULL)
        return;
    if (x0 >= g_width || y0 >= g_height)
        return;
    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
    if ((uint64_t)r * 2u > w)
        r = w / 2;
    if ((uint64_t)r * 2u > h)
        r = h / 2;
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);

    for (j = y0; j < y1; j++)
    {
        unsigned long off = (unsigned long)j * g_stride;

        for (i = x0; i < x1; i++)
        {
            uint8_t bit;
            uint32_t cov;

            if (r == 0)
            {
                g_px[off + i] = color;
                continue;
            }
            bit = round_corner_bit(i, j, x, y, w, h, r);
            if (bit == 0 || (corners & bit) == 0)
            {
                g_px[off + i] = color;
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
                g_px[off + i] = color;
                continue;
            }
            {
                uint32_t dst = g_px[off + i];
                uint32_t dr = (dst >> 16) & 0xFFu;
                uint32_t dg = (dst >> 8) & 0xFFu;
                uint32_t db = dst & 0xFFu;
                uint32_t inv = 16u - cov;
                uint32_t mr = (sr * cov + dr * inv + 8u) / 16u;
                uint32_t mg = (sg * cov + dg * inv + 8u) / 16u;
                uint32_t mb = (sb * cov + db * inv + 8u) / 16u;

                g_px[off + i] = (mr << 16) | (mg << 8) | mb;
            }
        }
    }
}

void comp_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    if (g_desktop.current_window == NULL)
        return;
    comp_fill_clip(x, y, w, h, color, &g_desktop.current_window->win);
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
    if (x0 >= g_width || y0 >= g_height)
        return;
    if (x1 > g_width)
        x1 = g_width;
    if (y1 > g_height)
        y1 = g_height;
    sr = (argb >> 16) & 0xFFu;
    sg = (argb >> 8) & 0xFFu;
    sb = argb & 0xFFu;
    na = 255 - a;
    render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    for (j = y0; j < y1; j++)
    {
        unsigned long off = (unsigned long)j * g_stride;

        for (i = x0; i < x1; i++)
        {
            uint32_t dst = g_px[off + i];
            uint32_t dr = (dst >> 16) & 0xFFu;
            uint32_t dg = (dst >> 8) & 0xFFu;
            uint32_t db = dst & 0xFFu;
            uint32_t r = (sr * a + dr * na + 127) / 255;
            uint32_t g = (sg * a + dg * na + 127) / 255;
            uint32_t b = (sb * a + db * na + 127) / 255;

            g_px[off + i] = (r << 16) | (g << 8) | b;
        }
    }
}

void comp_glyph_clip(uint32_t x, uint32_t y, char ch, uint32_t fg,
                     const comp_rect_t *clip)
{
    const uint8_t *a;
    uint32_t r;
    uint32_t c;

    render_mark_dirty(x, y, COMP_FONT_W * g_scale,
                      COMP_FONT_H * g_scale);

    a = tfont_glyph_alpha(ch, g_scale);
    if (a == NULL)
    {
        log_failure("FONT", "glyph 0x%x unavailable, halting\n",
                    (unsigned)(unsigned char)ch);
        comp_fatal("font: glyph unavailable");
    }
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

    a = tfont_glyph_cp(cp, g_scale, &cells);
    if (a == NULL)
    {
        log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
        comp_fatal("font: glyph unavailable");
    }
    if (cells < 1)
        cells = 1;
    if (cells > 2)
        cells = 2;
    render_mark_dirty(x, y, (uint32_t)cells * COMP_FONT_W * g_scale,
                      COMP_FONT_H * g_scale);
    {
        uint32_t cw = (uint32_t)cells * COMP_FONT_W * g_scale;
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
        if (tfont_glyph_cp(cp, g_scale, &cells) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            comp_fatal("font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        comp_glyph_cp_clip(x + dx, y, cp, fg, clip);
        dx += (uint32_t)cells * COMP_FONT_W * g_scale;
        i += nb;
    }
    return dx;
}

uint32_t comp_text_clip(uint32_t x, uint32_t y, const char *s,
                        unsigned long n, uint32_t fg,
                        const comp_rect_t *clip)
{
    if (s == NULL || n == 0 || clip == NULL)
        return 0;
    return comp_text_run_clip(x, y, (const uint8_t *)s, n, fg, clip);
}

uint32_t comp_text_width(const char *s, unsigned long n)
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
        if (tfont_glyph_cp(cp, g_scale, &cells) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            comp_fatal("font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        dx += (uint32_t)cells * COMP_FONT_W * g_scale;
        i += nb;
    }
    return dx;
}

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
    render_mark_dirty(dx, dy, w, h);
    rtl = (dx > sx);
    if (dy > sy || (dy == sy && rtl))
    {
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

        g_clip_a[0] = strips[s];
        for (zi = 0; zi < g_desktop.window_count; zi++)
        {
            cs_window_t *o = g_desktop.z_order[zi];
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

void paint_move_gap(cs_window_t *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(oldf, &w->frame, strips);
    paint_strips_skip(strips, ns, w);
}

void paint_grow_gap(cs_window_t *w, const comp_rect_t *oldf)
{
    comp_rect_t strips[4];
    int ns;

    if (w == NULL || oldf == NULL)
        return;
    ns = diff_strips(&w->frame, oldf, strips);
    paint_strips_skip(strips, ns, w);
}

void comp_glyph(uint32_t x, uint32_t y, char ch, uint32_t fg)
{
    if (g_desktop.current_window == NULL)
        return;
    comp_glyph_clip(x, y, ch, fg, &g_desktop.current_window->win);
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
    g_clip_a[0] = first;
    n = 1;
    for (zi = 0; zi < g_desktop.window_count; zi++)
    {
        if (g_desktop.z_order[zi] == w)
        {
            zpos = zi;
            break;
        }
    }
    if (zpos < 0)
        return n;
    for (zi = g_desktop.window_count - 1; zi > zpos; zi--)
    {
        cs_window_t *o = g_desktop.z_order[zi];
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

static uint32_t taskbar_clock_w(void)
{
    return (uint32_t)(10 * COMP_FONT_W + 12) * g_scale;
}

#define TRAY_BTN_W 34u
#define TRAY_BTN_GAP 2u

static int g_tray_volume_muted;
static int g_tray_battery_cached = -1;

int tray_volume_muted(void)
{
    return g_tray_volume_muted;
}

void tray_toggle_volume(void)
{
    g_tray_volume_muted = !g_tray_volume_muted;
}

static int tray_battery_present(void)
{
    if (g_tray_battery_cached < 0)
    {
        long caps = hw_caps();

        g_tray_battery_cached =
            (caps > 0 && (caps & HWINFO_CAP_BATTERY) != 0) ? 1 : 0;
    }
    return g_tray_battery_cached;
}

static void taskbar_tray_layout(comp_rect_t *clk,
                                comp_rect_t rects[TRAY_BTN_COUNT])
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t bh = taskbar_h();
    uint32_t bh2 = bh > 8 * s ? bh - 8 * s : bh;
    uint32_t gap = TRAY_BTN_GAP * s;
    uint32_t clock_gap = 6 * s;
    uint32_t y = g_height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    uint32_t cw = taskbar_clock_w();
    uint32_t bw = TRAY_BTN_W * s;
    uint32_t x;
    int order[TRAY_BTN_COUNT];
    int n = 0;
    int i;

    for (i = 0; i < TRAY_BTN_COUNT; i++)
    {
        rects[i].x = 0;
        rects[i].y = 0;
        rects[i].w = 0;
        rects[i].h = 0;
    }
    clk->x = 0;
    clk->y = 0;
    clk->w = 0;
    clk->h = 0;
    if (g_height <= bh)
        return;
    clk->w = cw > g_width ? g_width : cw;
    clk->h = bh2;
    clk->x = g_width > 8 * s + clk->w ? g_width - 8 * s - clk->w : 0;
    clk->y = y;

    if (tray_battery_present())
        order[n++] = TRAY_BTN_BATTERY;
    order[n++] = TRAY_BTN_VOLUME;
    order[n++] = TRAY_BTN_WIFI;
    order[n++] = TRAY_BTN_IME;
    order[n++] = TRAY_BTN_LANG;
    order[n++] = TRAY_BTN_CHEVRON;

    x = clk->x > clock_gap ? clk->x - clock_gap : 0;
    for (i = 0; i < n; i++)
    {
        int id = order[i];

        rects[id].y = y;
        rects[id].h = bh2;
        rects[id].w = bw;
        if (x >= bw)
        {
            rects[id].x = x - bw;
            x = rects[id].x > gap ? rects[id].x - gap : 0;
        }
        else
        {
            rects[id].w = 0;
            rects[id].h = 0;
        }
    }
}

void tray_btn_rect(int id, comp_rect_t *r)
{
    comp_rect_t clk;
    comp_rect_t rects[TRAY_BTN_COUNT];

    if (r == 0)
        return;
    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (id < 0 || id >= TRAY_BTN_COUNT)
        return;
    taskbar_tray_layout(&clk, rects);
    *r = rects[id];
}

int tray_btn_hit(int id, uint32_t x, uint32_t y)
{
    comp_rect_t r;

    tray_btn_rect(id, &r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

void ime_btn_rect(comp_rect_t *r)
{
    tray_btn_rect(TRAY_BTN_IME, r);
}

int ime_btn_hit(uint32_t x, uint32_t y)
{
    comp_rect_t r;

    ime_btn_rect(&r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

void clock_btn_rect(comp_rect_t *r)
{
    comp_rect_t rects[TRAY_BTN_COUNT];

    if (r == 0)
        return;
    taskbar_tray_layout(r, rects);
}

int clock_btn_hit(uint32_t x, uint32_t y)
{
    comp_rect_t r;

    clock_btn_rect(&r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

void start_btn_rect(comp_rect_t *r)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t bh = taskbar_h();
    uint32_t bh2 = bh > 8 * s ? bh - 8 * s : bh;

    r->x = 4 * s;
    r->y = g_height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    r->w = bh2;
    r->h = bh2;
    if (g_height <= bh)
    {
        r->x = 0;
        r->y = 0;
        r->w = 0;
        r->h = 0;
    }
}

int start_btn_hit(uint32_t x, uint32_t y)
{
    comp_rect_t r;

    start_btn_rect(&r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

/* 任务栏布局：左侧开始按钮 + 窗口按钮，右侧托盘（语言/时钟）+ 设置钮。 */
void winbtn_rect(int n, comp_rect_t *r)
{
    uint32_t bh = taskbar_h();
    uint32_t gap;
    uint32_t defw;
    uint32_t bh2;
    uint32_t x0;
    uint32_t gw;
    uint32_t bw;
    int cnt;

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (g_height <= bh)
        return;
    gap = 4 * g_scale;
    defw = (uint32_t)(WINBTN_LABEL_W * COMP_FONT_W + 12) * g_scale;
    bh2 = bh > 8 * g_scale ? bh - 8 * g_scale : bh;
    x0 = 4 * g_scale + bh2 + gap;
    cnt = taskbar_count();
    bw = defw;
    if (cnt > 0)
    {
        comp_rect_t tray_left;
        uint32_t right;

        tray_btn_rect(TRAY_BTN_CHEVRON, &tray_left);
        right = tray_left.x > gap ? tray_left.x - gap : 0;
        {
            uint32_t avail = right > x0 ? right - x0 : 0;

            if ((uint32_t)cnt * (defw + gap) > avail)
            {
                bw = avail / (uint32_t)cnt > gap
                         ? avail / (uint32_t)cnt - gap
                         : 0;
                if (bw < WINBTN_LABEL_MINW * g_scale && bw != 0)
                    bw = WINBTN_LABEL_MINW * g_scale;
            }
        }
    }
    r->x = x0 + (uint32_t)n * (bw + gap);
    r->y = g_height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    r->w = bw;
    r->h = bh2;
    if (bw == 0 || r->x + r->w > g_width)
    {
        r->w = 0;
        r->h = 0;
    }
}

void settings_btn_rect(comp_rect_t *r)
{
    /* 设置入口已收进开始菜单；任务栏最右侧留给时钟，托盘按钮左移 */
    if (r == 0)
        return;
    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
}

static void settings_btn_build(cs_button_t *b)
{
    comp_rect_t r;

    settings_btn_rect(&r);
    cs_button_init(b, &r, BTN_ICON_GEAR, NULL, BTN_STYLE_SETTINGS);
    b->base = TASKBTN_FACE;
    b->fg = COMP_FG_RGB;
}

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

#include <timezone.h>

static int g_tz_minutes = 0x7fffffff;

void comp_set_timezone(int minutes)
{
    if (minutes < CSOS_TZ_MIN_MINUTES)
        minutes = CSOS_TZ_MIN_MINUTES;
    if (minutes > CSOS_TZ_MAX_MINUTES)
        minutes = CSOS_TZ_MAX_MINUTES;
    g_tz_minutes = minutes;
    repaint_taskbar();
}

static int taskbar_tz_minutes(void)
{
    if (g_tz_minutes == 0x7fffffff)
        g_tz_minutes = csos_timezone_load();
    return g_tz_minutes;
}

static long taskbar_local_seconds(void)
{
    long t = wall_time();

    if (t <= 0)
        t = 0;
    return t + (long)taskbar_tz_minutes() * 60L;
}

long comp_local_wall_time(void)
{
    return taskbar_local_seconds();
}

static uint32_t taskbar_minutes(void)
{
    long local = taskbar_local_seconds();

    if (local < 0)
        local += 86400L * 365L;
    return (uint32_t)((local % 86400L) / 60L);
}

static void taskbar_time_str(uint32_t mins, char out[6])
{
    uint32_t hh = (mins / 60u) % 24u;
    uint32_t mm = mins % 60u;

    out[0] = (char)('0' + hh / 10u);
    out[1] = (char)('0' + hh % 10u);
    out[2] = ':';
    out[3] = (char)('0' + mm / 10u);
    out[4] = (char)('0' + mm % 10u);
    out[5] = '\0';
}

static void taskbar_date_str(long local_secs, char out[11])
{
    long days = local_secs / 86400L;
    long z = days + 719468L;
    long era = (z >= 0 ? z : z - 146096L) / 146097L;
    unsigned long doe = (unsigned long)(z - era * 146097L);
    unsigned long yoe =
        (doe - doe / 1460UL + doe / 36524UL - doe / 146096UL) / 365UL;
    long year = (long)yoe + era * 400L;
    unsigned long doy = doe - (365UL * yoe + yoe / 4UL - yoe / 100UL);
    unsigned long mp = (5UL * doy + 2UL) / 153UL;
    unsigned long day = doy - (153UL * mp + 2UL) / 5UL + 1UL;
    int month = (int)mp + ((int)mp < 10 ? 3 : -9);

    year += month <= 2 ? 1 : 0;
    if (year < 0)
        year = 0;
    if (year > 9999)
        year = 9999;
    out[0] = (char)('0' + (year / 1000) % 10);
    out[1] = (char)('0' + (year / 100) % 10);
    out[2] = (char)('0' + (year / 10) % 10);
    out[3] = (char)('0' + year % 10);
    out[4] = '/';
    out[5] = (char)('0' + month / 10);
    out[6] = (char)('0' + month % 10);
    out[7] = '/';
    out[8] = (char)('0' + day / 10);
    out[9] = (char)('0' + day % 10);
    out[10] = '\0';
}

void taskbar_tick(void)
{
    static uint32_t last = 0xFFFFFFFFu;
    uint32_t m = taskbar_minutes();

    if (last != 0xFFFFFFFFu && m != last)
    {
        last = m;
        repaint_taskbar();
    }
    else if (last == 0xFFFFFFFFu)
    {
        last = m;
    }
}

static const char *const g_tray_icon_chevron[16] = {
    "................",
    "................",
    ".......##.......",
    "......####......",
    ".....######.....",
    "....###..###....",
    "...###....###...",
    "..###......###..",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
};

static const char *const g_tray_icon_wifi[16] = {
    "................",
    "................",
    "...##########...",
    "..###......###..",
    ".##..........##.",
    "................",
    "....########....",
    "...###....###...",
    "..##........##..",
    "................",
    "......####......",
    "......####......",
    "................",
    "................",
    "................",
    "................",
};

static const char *const g_tray_icon_volume[16] = {
    "................",
    "................",
    ".......##.......",
    "......###.......",
    ".....####...#...",
    "....#####..##...",
    "....#####..#.#..",
    "....#####..#..#.",
    "....#####..#..#.",
    "....#####..#.#..",
    ".....####..##...",
    "......###...#...",
    ".......##.......",
    "................",
    "................",
    "................",
};

static const char *const g_tray_icon_battery[16] = {
    "................",
    "................",
    "................",
    ".############...",
    ".#..........#...",
    ".#.GGGGGGGG.#...",
    ".#.GGGGGGGG.#.##",
    ".#.GGGGGGGG.#.##",
    ".#.GGGGGGGG.#.##",
    ".#.GGGGGGGG.#...",
    ".#..........#...",
    ".############...",
    "................",
    "................",
    "................",
    "................",
};

#define TRAY_ICON_SIZE 20u

static void tray_draw_mask(const char *const rows[16], uint32_t x,
                           uint32_t y, uint32_t fg, uint32_t fill,
                           const comp_rect_t *clip)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t n = TRAY_ICON_SIZE * s;
    uint32_t row;
    uint32_t col;

    for (row = 0; row < n; row++)
    {
        const char *line = rows[(row * 16u) / n];

        for (col = 0; col < n; col++)
        {
            char ch = line[(col * 16u) / n];

            if (ch == '#')
                comp_fill_clip(x + col, y + row, 1u, 1u, fg, clip);
            else if (ch == 'G' && fill != 0)
                comp_fill_clip(x + col, y + row, 1u, 1u, fill, clip);
        }
    }
}

static void tray_paint_button_bg(const comp_rect_t *r, int hover,
                                 const comp_rect_t *clip)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;

    if (!hover || r->w == 0 || r->h == 0)
        return;
    comp_fill_round_clip(r->x, r->y, r->w, r->h, 4u * s, COMP_ROUND_ALL,
                         0x00303030u, clip);
}

static void tray_paint_icons(const comp_rect_t *clip)
{
    uint32_t s = g_scale < 1 ? 1 : g_scale;
    uint32_t mw = TRAY_ICON_SIZE * s;
    comp_rect_t r;
    int id;

    for (id = 0; id < TRAY_BTN_COUNT; id++)
    {
        int hover;
        uint32_t ix;
        uint32_t iy;
        uint32_t cx;
        uint32_t cy;

        tray_btn_rect(id, &r);
        if (r.w == 0 || r.h == 0)
            continue;
        hover = tray_btn_hit(id, g_cx, g_cy);
        tray_paint_button_bg(&r, hover, clip);
        ix = r.x + (r.w > mw ? (r.w - mw) / 2u : 0u);
        iy = r.y + (r.h > mw ? (r.h - mw) / 2u : 0u);
        cx = r.x + r.w / 2u;
        cy = r.y + r.h / 2u;
        if (id == TRAY_BTN_CHEVRON)
        {
            tray_draw_mask(g_tray_icon_chevron, ix, iy, 0x00D0D0D0u, 0,
                           clip);
        }
        else if (id == TRAY_BTN_LANG)
        {
            const char *lt = g_lang ? "\xE4\xB8\xAD" : "EN";
            unsigned long ln = g_lang ? 3 : 2;
            uint32_t tw = comp_text_width(lt, ln);
            uint32_t fh = COMP_FONT_H * s;

            comp_text_clip(r.x + (r.w > tw ? (r.w - tw) / 2u : 0u),
                           r.y + (r.h > fh ? (r.h - fh) / 2u : 0u), lt, ln,
                           0x00E0E0E0u, clip);
        }
        else if (id == TRAY_BTN_IME)
        {
            const char *it = ime_active() ? "\xE6\x8B\xBC" : "A";
            unsigned long in = ime_active() ? 3 : 1;
            uint32_t tw = comp_text_width(it, in);
            uint32_t fh = COMP_FONT_H * s;
            uint32_t d = 24u * s;

            comp_fill_round_clip(cx - d / 2u, cy - d / 2u, d, d, d / 2u,
                                 COMP_ROUND_ALL, 0x001FAE58u, clip);
            comp_text_clip(cx - tw / 2u, cy - fh / 2u, it, in,
                           0x00FFFFFFu, clip);
        }
        else if (id == TRAY_BTN_WIFI)
        {
            tray_draw_mask(g_tray_icon_wifi, ix, iy, 0x00E2E2E2u, 0, clip);
        }
        else if (id == TRAY_BTN_VOLUME)
        {
            tray_draw_mask(g_tray_icon_volume, ix, iy,
                           g_tray_volume_muted ? 0x00808080u
                                               : 0x00E2E2E2u,
                           0, clip);
            if (g_tray_volume_muted)
            {
                uint32_t i;
                uint32_t m = 9u * s;

                for (i = 0; i < m; i++)
                {
                    comp_fill_clip(cx - 12u * s + i, cy - 5u * s + i,
                                   (uint32_t)s, (uint32_t)s, 0x00B0B0B0u,
                                   clip);
                    comp_fill_clip(cx - 3u * s - i, cy - 5u * s + i,
                                   (uint32_t)s, (uint32_t)s, 0x00B0B0B0u,
                                   clip);
                }
            }
        }
        else if (id == TRAY_BTN_BATTERY)
        {
            tray_draw_mask(g_tray_icon_battery, ix, iy, 0x00E4E4E4u,
                           0x008FD37Bu, clip);
        }
    }
}

void paint_taskbar(void)
{
    comp_rect_t r;
    comp_rect_t clip;
    cs_button_t b;
    uint32_t sbh = taskbar_h();
    uint32_t sbh2 = sbh > 8 * g_scale ? sbh - 8 * g_scale : sbh;
    int n;

    clip.x = 0;
    clip.y = 0;
    clip.w = g_width;
    clip.h = g_height;
    start_btn_rect(&r);
    if (r.w != 0)
    {
        uint32_t s = g_scale < 1 ? 1 : g_scale;
        uint32_t cell = 5u * s;
        uint32_t lg = 2u * s;
        uint32_t total = 2u * cell + lg;
        uint32_t lx = r.x + (r.w > total ? (r.w - total) / 2u : 0u);
        uint32_t ly = r.y + (r.h > total ? (r.h - total) / 2u : 0u);

        if (startmenu_active() || start_btn_hit(g_cx, g_cy))
        {
            comp_fill_round_clip(r.x, r.y, r.w, r.h, 4u * s,
                                 COMP_ROUND_ALL,
                                 startmenu_active() ? 0x003A3A3Au
                                                    : 0x00323232u,
                                 &clip);
        }
        comp_fill_clip(lx, ly, cell, cell, COMP_ACCENT, &clip);
        comp_fill_clip(lx + cell + lg, ly, cell, cell, COMP_ACCENT, &clip);
        comp_fill_clip(lx, ly + cell + lg, cell, cell, COMP_ACCENT, &clip);
        comp_fill_clip(lx + cell + lg, ly + cell + lg, cell, cell,
                       COMP_ACCENT, &clip);
    }
    for (n = 0;; n++)
    {
        cs_window_t *w = taskbar_nth(n);

        if (w == NULL)
            break;
        winbtn_rect(n, &r);
        if (r.w == 0)
            break;
        cs_button_init(&b, &r, BTN_ICON_TEXT, comp_window_title(w->title),
                       BTN_STYLE_TASKBAR);
        if (w->focused)
        {
            b.base = 0x00383838u;
            b.fg = 0x00FFFFFFu;
        }
        else if (w->minimized)
        {
            b.base = 0x00202020u;
            b.fg = 0x00888888u;
            b.muted = 1;
        }
        else
        {
            b.base = 0x002B2B2Bu;
            b.fg = 0x00D8D8D8u;
        }
        b.set_state(&b, b.hit(&b, g_cx, g_cy), 0, 0);
        b.paint(&b);
        if (w->focused && r.w > 24u * g_scale)
        {
            comp_fill_round_clip(r.x + 10u * g_scale,
                                 r.y + r.h - 4u * g_scale,
                                 r.w - 20u * g_scale, 2u * g_scale,
                                 g_scale, COMP_ROUND_ALL, COMP_ACCENT, &clip);
        }
    }
    {
        comp_rect_t cr;
        char tbuf[6];
        char dbuf[11];
        uint32_t m = taskbar_minutes();
        uint32_t line_h = COMP_FONT_H * g_scale;

        clock_btn_rect(&cr);
        taskbar_time_str(m, tbuf);
        taskbar_date_str(taskbar_local_seconds(), dbuf);
        if (cr.w != 0)
        {
            uint32_t tw = comp_text_width(tbuf, 5);
            uint32_t dw = comp_text_width(dbuf, 10);
            uint32_t total_h = line_h * 2u;
            uint32_t cy0 = cr.y + (cr.h > total_h ? (cr.h - total_h) / 2u : 0u);
            uint32_t cs = g_scale < 1 ? 1 : g_scale;

            if (calendar_active() || clock_btn_hit(g_cx, g_cy))
                comp_fill_round_clip(cr.x, cr.y, cr.w, cr.h, 4u * cs,
                                     COMP_ROUND_ALL,
                                     calendar_active() ? 0x00323232u
                                                       : 0x002A2A2Au,
                                     &clip);
            comp_text_clip(cr.x + (cr.w > tw ? (cr.w - tw) / 2u : 0u),
                           cy0, tbuf, 5, 0x00E8E8E8u, &clip);
            comp_text_clip(cr.x + (cr.w > dw ? (cr.w - dw) / 2u : 0u),
                           cy0 + line_h, dbuf, 10, 0x00C8C8C8u, &clip);
        }
    }
    tray_paint_icons(&clip);
    (void)sbh2;
}

void repaint_taskbar(void)
{
    uint32_t bh = taskbar_h();

    if (g_height <= bh)
        return;
    paint_desktop_rect(0, g_height - bh, g_width, bh);
    paint_taskbar();
}

static comp_rect_t g_desk_last_bbox;

static uint32_t icon_scale(void)
{
    return g_scale < 1 ? 1 : g_scale;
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
    const cs_desk_icon_style_t *st = g_desktop.icon_style(&g_desktop);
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
        if (tfont_glyph_cp(cp, g_scale, &c) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            comp_fatal("font: glyph unavailable");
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
    const cs_desk_icon_style_t *st = g_desktop.icon_style(&g_desktop);
    const char *text = g_desktop.rename_text(&g_desktop);
    unsigned long len = (unsigned long)g_desktop.rename_len(&g_desktop);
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
    if (bw > g_width - 2 * (uint32_t)s)
        bw = g_width - 2 * (uint32_t)s;
    bx = (int32_t)(card->x + card->w / 2) - (int32_t)(bw / 2);
    if (bx < 0)
        bx = 0;
    if ((uint32_t)bx + bw > g_width)
        bx = g_width > bw ? (int32_t)(g_width - bw) : 0;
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
    const cs_desk_icon_style_t *st = g_desktop.icon_style(&g_desktop);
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

    if (n < 0 || n >= g_desktop.icon_count(&g_desktop))
        return;
    g_desktop.icon_rect(&g_desktop, n, &r);
    if (r.w == 0 || r.h == 0)
        return;
    s = icon_scale();
    scr.x = 0;
    scr.y = 0;
    scr.w = g_width;
    scr.h = g_height;
    sel = g_desktop.is_selected(&g_desktop, n);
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
    kind = g_desktop.item_kind(&g_desktop, n);
    if (kind == DESK_KIND_APP)
    {
        const char *app = g_desktop.item_app(&g_desktop, n);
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
    if (g_desktop.rename_active_for(&g_desktop, n))
        paint_rename_box(n, &r, s, &scr);
    else
        paint_icon_label(g_desktop.item_label(&g_desktop, n), &r, s, sel, &scr);
}

static int rect_overlaps_window(const comp_rect_t *r)
{
    cs_window_t *w;

    for (w = win_first(); w != NULL; w = win_next(w))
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
    int have = g_desktop.icons_bbox(&g_desktop, &nb);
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
    {
        const uint32_t *bg = g_desktop.background_pixels(&g_desktop);

        if (bg != NULL)
        {
            uint64_t x1 = (uint64_t)x + w;
            uint64_t y1 = (uint64_t)y + h;
            uint32_t cx0 = x < g_width ? x : g_width;
            uint32_t cy0 = y < g_height ? y : g_height;
            uint32_t cx1;
            uint32_t cy1;
            uint32_t row;

            if (x1 > g_width)
                x1 = g_width;
            if (y1 > g_height)
                y1 = g_height;
            cx1 = (uint32_t)x1;
            cy1 = (uint32_t)y1;
            if (cx1 > cx0 && cy1 > cy0)
            {
                render_mark_dirty(cx0, cy0, cx1 - cx0, cy1 - cy0);
                for (row = cy0; row < cy1; row++)
                {
                    unsigned long off = (unsigned long)row * g_stride + cx0;
                    unsigned long boff =
                        (unsigned long)row * g_width + cx0;

                    memcpy(&g_px[off], &bg[boff],
                           (unsigned long)(cx1 - cx0) * sizeof(uint32_t));
                }
            }
        }
        else
        {
            comp_fill_clip(x, y, w, h, COMP_BG_RGB, &scr);
            for (j = (y + 7) / 8 * 8; j < y + h && j < g_height; j += 8)
                comp_fill_clip(x, j, w, 1, DESK_STRIPE, &scr);
        }
    }
    {
        int n;

        /* 重绘区只要和某个图标相交，就把该图标补画一遍 */
        for (n = 0; n < g_desktop.icon_count(&g_desktop); n++)
        {
            comp_rect_t ir;

            g_desktop.icon_rect(&g_desktop, n, &ir);
            if (ir.w == 0 || ir.h == 0)
                continue;
            if (x < ir.x + ir.w && ir.x < x + w && y < ir.y + ir.h &&
                ir.y < y + h)
                paint_icon_at(n);
        }
    }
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
    if (by >= ry0 && by < ry1)
        comp_fill_clip(x, by, w, 1, TASKBAR_BORDER, &clip);
}

uint32_t title_h(void)
{
    return COMP_TITLE_H * g_scale;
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
    a = tfont_glyph_cp(cp, g_scale, &cells);
    if (a == NULL)
    {
        log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
        comp_fatal("font: glyph unavailable");
    }
    if (cells < 1)
        cells = 1;
    if (cells > 2)
        cells = 2;
    {
        uint32_t cw = (uint32_t)cells * COMP_FONT_W * g_scale;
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
    cs_window_t *cw = g_desktop.current_window;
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
    cs_window_t *w = g_desktop.current_window;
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
            if (tfont_glyph_cp(cp, g_scale, &cells) == NULL)
            {
                log_failure("FONT", "glyph U+%x unavailable, halting\n",
                            cp);
                comp_fatal("font: glyph unavailable");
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
    cs_window_t *w = g_desktop.current_window;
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
        uint32_t wr = frame_radius(w);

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
                if (wr != 0 &&
                    (j < w->frame.y + wr ||
                     j >= w->frame.y + w->frame.h - wr) &&
                    !comp_round_contains(w->frame.x, w->frame.y,
                                         w->frame.w, w->frame.h, wr,
                                         COMP_ROUND_ALL, i, j))
                    continue;
                g_px[(unsigned long)j * g_stride + i] =
                    w->buf[(unsigned long)by * w->bw + bx];
            }
        }
        render_mark_dirty(x0, y0, x1 - x0, y1 - y0);
    }
    w->dirty_valid = 0;
    w->shown_seq = w->dirty_seq;
    w->damage_shown = 1;
}

void composite_pending()
{
    int zi;

    for (zi = 0; zi < g_desktop.window_count; zi++)
        composite_win(g_desktop.z_order[zi]);
}

void repaint_all_composite(void)
{
    int zi;

    paint_desktop_rect(0, 0, g_width, g_height);
    for (zi = 0; zi < g_desktop.window_count; zi++)
    {
        cs_window_t *w = g_desktop.z_order[zi];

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
    paint_taskbar();
    g_desktop.layout_generation++;
}
