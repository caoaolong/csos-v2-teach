#include "comp.h"
#include "calendar.h"
#include "lunar.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* 逻辑像素；实际坐标乘 g_compositor.renderer.scale */
#define CAL_W 304u
#define CAL_H 440u
#define CAL_COLLAPSED_H 60u
#define CAL_RADIUS 12u
#define CAL_SHADOW 8u
#define CAL_COL_W 40u
#define CAL_CELL_H 42u

#define CAL_BG 0x00232323u
#define CAL_BORDER 0x00404040u
#define CAL_SEP 0x00393939u
#define CAL_FG 0x00F2F2F2u
#define CAL_DIM 0x009D9D9Du
#define CAL_FAINT 0x00666666u
#define CAL_OUT_FG 0x006C6C6Cu
#define CAL_OUT_DIM 0x005B5B5Bu
#define CAL_FEST 0x00DCDCDCu
#define CAL_ACCENT 0x00E8663Du
#define CAL_BTN 0x00323232u
#define CAL_BTN_HOVER 0x00424242u
#define CAL_BTN_DISABLED 0x002A2A2Au
#define CAL_BTN_FG 0x00E8E8E8u
#define CAL_BTN_DISABLED_FG 0x00666666u

enum
{
    CAL_HIT_NONE = 0,
    CAL_HIT_TOGGLE,
    CAL_HIT_PREV,
    CAL_HIT_NEXT,
    CAL_HIT_MINUS,
    CAL_HIT_PLUS,
    CAL_HIT_FOCUS
};

static int g_open;
static int g_collapsed;
static int g_hover;
static int g_view_year;
static int g_view_month;
static int g_focus_minutes = 30;
static int g_focus_running;
static uint64_t g_focus_end_ms;
static long g_last_day = 0x7fffffffL;

static uint32_t *g_layer_px;
static size_t g_layer_cap;
static uint32_t g_layer_x;
static uint32_t g_layer_y;
static uint32_t g_layer_w;
static uint32_t g_layer_h;
static int g_layer_valid;

static int cal_scale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : (int)g_compositor.renderer.scale;
}

static long floor_div(long a, long b)
{
    long q = a / b;
    long r = a % b;

    if (r < 0)
        q--;
    return q;
}

static uint64_t mono_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL +
           (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void panel_rect(comp_rect_t *p)
{
    int s = cal_scale();
    uint32_t w = CAL_W * (uint32_t)s;
    uint32_t h = (g_collapsed ? CAL_COLLAPSED_H : CAL_H) * (uint32_t)s;
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);
    uint32_t margin = 8u * (uint32_t)s;

    if (w > g_compositor.renderer.width)
        w = g_compositor.renderer.width;
    if (g_compositor.renderer.width > w + margin)
        p->x = g_compositor.renderer.width - w - margin;
    else
        p->x = 0;
    if (g_compositor.renderer.height > bh + h + margin)
        p->y = g_compositor.renderer.height - bh - h - margin;
    else
        p->y = 0;
    p->w = w;
    p->h = h;
}

static void bounds_rect(comp_rect_t *b)
{
    int s = cal_scale();
    uint32_t pad = CAL_SHADOW * (uint32_t)s;
    comp_rect_t p;
    uint32_t x0;
    uint32_t y0;
    uint32_t x1;
    uint32_t y1;

    panel_rect(&p);
    x0 = p.x > pad ? p.x - pad : 0u;
    y0 = p.y > pad ? p.y - pad : 0u;
    x1 = p.x + p.w + pad;
    y1 = p.y + p.h + pad;
    if (x1 > g_compositor.renderer.width)
        x1 = g_compositor.renderer.width;
    if (y1 > g_compositor.renderer.height)
        y1 = g_compositor.renderer.height;
    b->x = x0;
    b->y = y0;
    b->w = x1 > x0 ? x1 - x0 : 0u;
    b->h = y1 > y0 ? y1 - y0 : 0u;
}

static int pt_in(const comp_rect_t *r, uint32_t x, uint32_t y)
{
    return r->w != 0 && r->h != 0 && x >= r->x && x < r->x + r->w &&
           y >= r->y && y < r->y + r->h;
}

static void toggle_rect(const comp_rect_t *p, comp_rect_t *r)
{
    int s = cal_scale();

    r->w = 26u * (uint32_t)s;
    r->h = 24u * (uint32_t)s;
    r->x = p->x + p->w > 12u * (uint32_t)s + r->w
               ? p->x + p->w - 12u * (uint32_t)s - r->w
               : p->x;
    r->y = p->y + 12u * (uint32_t)s;
}

static void nav_rects(const comp_rect_t *p, comp_rect_t *prev,
                      comp_rect_t *next)
{
    int s = cal_scale();
    uint32_t bw = 22u * (uint32_t)s;
    uint32_t gap = 2u * (uint32_t)s;

    next->w = bw;
    next->h = bw;
    next->x = p->x + p->w > 12u * (uint32_t)s + bw
                  ? p->x + p->w - 12u * (uint32_t)s - bw
                  : p->x;
    next->y = p->y + 63u * (uint32_t)s;
    prev->w = bw;
    prev->h = bw;
    prev->x = next->x > gap + bw ? next->x - gap - bw : 0u;
    prev->y = next->y;
}

static void footer_rects(const comp_rect_t *p, comp_rect_t *minus,
                         comp_rect_t *plus, comp_rect_t *focus)
{
    int s = cal_scale();
    uint32_t y = p->y + 395u * (uint32_t)s;
    uint32_t bh = 32u * (uint32_t)s;

    minus->x = p->x + 12u * (uint32_t)s;
    minus->y = y;
    minus->w = bh;
    minus->h = bh;
    plus->x = p->x + 150u * (uint32_t)s;
    plus->y = y;
    plus->w = bh;
    plus->h = bh;
    focus->w = 96u * (uint32_t)s;
    focus->h = bh;
    focus->x = p->x + p->w > 12u * (uint32_t)s + focus->w
                   ? p->x + p->w - 12u * (uint32_t)s - focus->w
                   : p->x;
    focus->y = y;
}

static int minus_disabled(void)
{
    return g_focus_running || g_focus_minutes <= 5;
}

static int plus_disabled(void)
{
    return g_focus_running || g_focus_minutes >= 120;
}

static int hit_target(uint32_t x, uint32_t y)
{
    comp_rect_t p;
    comp_rect_t r;
    comp_rect_t prev;
    comp_rect_t next;
    comp_rect_t minus;
    comp_rect_t plus;
    comp_rect_t focus;

    panel_rect(&p);
    if (!pt_in(&p, x, y))
        return CAL_HIT_NONE;
    toggle_rect(&p, &r);
    if (pt_in(&r, x, y))
        return CAL_HIT_TOGGLE;
    if (g_collapsed)
        return CAL_HIT_NONE;
    nav_rects(&p, &prev, &next);
    if (pt_in(&prev, x, y))
        return CAL_HIT_PREV;
    if (pt_in(&next, x, y))
        return CAL_HIT_NEXT;
    footer_rects(&p, &minus, &plus, &focus);
    if (pt_in(&minus, x, y))
        return CAL_HIT_MINUS;
    if (pt_in(&plus, x, y))
        return CAL_HIT_PLUS;
    if (pt_in(&focus, x, y))
        return CAL_HIT_FOCUS;
    return CAL_HIT_NONE;
}

/* ---- 预乘 ARGB 图层绘制（与 startmenu/menu 相同做法） ---- */
static void lpx_blend(int x, int y, uint32_t color, uint32_t alpha)
{
    uint32_t *p;
    uint32_t sr;
    uint32_t sg;
    uint32_t sb;
    uint32_t inv;
    uint32_t d;

    if (x < 0 || y < 0 || (uint32_t)x >= g_layer_w ||
        (uint32_t)y >= g_layer_h || alpha == 0)
        return;
    if (alpha > 255)
        alpha = 255;
    sr = ((color >> 16) & 0xFFu) * alpha / 255u;
    sg = ((color >> 8) & 0xFFu) * alpha / 255u;
    sb = (color & 0xFFu) * alpha / 255u;
    p = &g_layer_px[(unsigned long)y * g_layer_w + (uint32_t)x];
    if (alpha == 255)
    {
        *p = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
        return;
    }
    d = *p;
    if ((d >> 24) == 0)
    {
        *p = (alpha << 24) | (sr << 16) | (sg << 8) | sb;
        return;
    }
    inv = 255u - alpha;
    {
        uint32_t dr = ((d >> 16) & 0xFFu) * inv / 255u + sr;
        uint32_t dg = ((d >> 8) & 0xFFu) * inv / 255u + sg;
        uint32_t db = (d & 0xFFu) * inv / 255u + sb;
        uint32_t da = (d >> 24) * inv / 255u + alpha;

        *p = (da << 24) | (dr << 16) | (dg << 8) | db;
    }
}

static int cbit(int px, int py, int w, int h, int r)
{
    int left = px < r;
    int right = px >= w - r;
    int top = py < r;
    int bottom = py >= h - r;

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

static uint32_t ccov(int px, int py, int w, int h, int r, int bit)
{
    int cx = 0;
    int cy = 0;
    int64_t rr = (int64_t)8 * r;
    int sx;
    int sy;
    uint32_t cov = 0;

    if (bit == COMP_ROUND_TL)
    {
        cx = r;
        cy = r;
    }
    else if (bit == COMP_ROUND_TR)
    {
        cx = w - r;
        cy = r;
    }
    else if (bit == COMP_ROUND_BL)
    {
        cx = r;
        cy = h - r;
    }
    else if (bit == COMP_ROUND_BR)
    {
        cx = w - r;
        cy = h - r;
    }
    for (sy = 0; sy < 4; sy++)
    {
        for (sx = 0; sx < 4; sx++)
        {
            int64_t fx = (int64_t)px * 8 + 2 * sx + 1;
            int64_t fy = (int64_t)py * 8 + 2 * sy + 1;
            int64_t dx = fx - (int64_t)cx * 8;
            int64_t dy = fy - (int64_t)cy * 8;

            if (dx * dx + dy * dy <= rr * rr)
                cov++;
        }
    }
    return cov;
}

static void fill_round(int x, int y, int w, int h, uint32_t radius,
                       uint32_t color, uint32_t alpha)
{
    int lx0 = x - (int)g_layer_x;
    int ly0 = y - (int)g_layer_y;
    int lx1 = lx0 + w;
    int ly1 = ly0 + h;
    int r = (int)radius;
    int cx0 = lx0 < 0 ? 0 : lx0;
    int cy0 = ly0 < 0 ? 0 : ly0;
    int cx1 = lx1 > (int)g_layer_w ? (int)g_layer_w : lx1;
    int cy1 = ly1 > (int)g_layer_h ? (int)g_layer_h : ly1;
    int i;
    int j;

    if (w <= 0 || h <= 0)
        return;
    if ((uint64_t)r * 2u > (uint32_t)w)
        r = w / 2;
    if ((uint64_t)r * 2u > (uint32_t)h)
        r = h / 2;
    for (j = cy0; j < cy1; j++)
    {
        for (i = cx0; i < cx1; i++)
        {
            int rx = i - lx0;
            int ry = j - ly0;
            int bit = cbit(rx, ry, w, h, r);
            uint32_t cov = bit ? ccov(rx, ry, w, h, r, bit) : 16u;

            if (cov)
                lpx_blend(i, j, color, alpha * cov / 16u);
        }
    }
}

static void draw_text(int x, int y, const char *s, uint32_t fg)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t dx = 0;
    uint32_t ch = COMP_FONT_H * g_compositor.renderer.scale;

    if (p == NULL)
        return;
    while (p[len] != '\0')
        len++;
    while (i < len)
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;
        const uint8_t *a;
        uint32_t cw;
        uint32_t r;
        uint32_t c;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        a = tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells);
        if (a == NULL)
        {
            cells = cp >= 0x2E80u ? 2 : 1;
            dx += (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
            i += nb;
            continue;
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        cw = (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        for (r = 0; r < ch; r++)
        {
            int ly = y - (int)g_layer_y + (int)r;

            if (ly < 0 || (uint32_t)ly >= g_layer_h)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t av = a[(unsigned long)r * cw + c];
                int lx = x - (int)g_layer_x + (int)dx + (int)c;

                if (av)
                    lpx_blend(lx, ly, fg, av);
            }
        }
        dx += cw;
        i += nb;
    }
}

static uint32_t text_w(const char *s)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t dx = 0;

    if (p == NULL)
        return 0;
    while (p[len] != '\0')
        len++;
    while (i < len)
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells) == NULL)
            cells = cp >= 0x2E80u ? 2 : 1;
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        dx += (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        i += nb;
    }
    return dx;
}

static int app_str(char *buf, int cap, int pos, const char *s)
{
    if (s == NULL)
        return pos;
    while (*s != '\0' && pos < cap - 1)
        buf[pos++] = *s++;
    buf[pos] = '\0';
    return pos;
}

static int app_int(char *buf, int cap, int pos, int v)
{
    char tmp[16];
    int n = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;

    if (v < 0 && pos < cap - 1)
        buf[pos++] = '-';
    do
    {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u > 0 && n < (int)sizeof(tmp));
    while (n > 0 && pos < cap - 1)
        buf[pos++] = tmp[--n];
    buf[pos] = '\0';
    return pos;
}

static void draw_tri(int cx, int cy, int w, int h, int dir, uint32_t color)
{
    int i;

    if (w < 2 || h < 2)
        return;
    if (dir == 2)
    {
        for (i = 0; i < w; i++)
        {
            int hh = (i + 1) * h / w;

            if (hh < 1)
                hh = 1;
            fill_round(cx - w / 2 + i, cy - hh / 2, 1, hh, 0, color, 255);
        }
    }
    else
    {
        for (i = 0; i < h; i++)
        {
            int ww = (dir == 0 ? (i + 1) : (h - i)) * w / h;

            if (ww < 1)
                ww = 1;
            fill_round(cx - ww / 2, cy - h / 2 + i, ww, 1, 0, color, 255);
        }
    }
}

static const char *solar_festival(int m, int d)
{
    if (m == 1 && d == 1)
        return "元旦";
    if (m == 2 && d == 14)
        return "情人节";
    if (m == 3 && d == 8)
        return "妇女节";
    if (m == 5 && d == 1)
        return "劳动节";
    if (m == 6 && d == 1)
        return "儿童节";
    if (m == 7 && d == 1)
        return "建党节";
    if (m == 8 && d == 1)
        return "建军节";
    if (m == 9 && d == 10)
        return "教师节";
    if (m == 10 && d == 1)
        return "国庆节";
    if (m == 12 && d == 25)
        return "圣诞节";
    return 0;
}

static const char *lunar_festival(const cs_lunar_date_t *ld)
{
    if (ld == 0 || ld->leap)
        return 0;
    if (ld->month == 1 && ld->day == 1)
        return "春节";
    if (ld->month == 1 && ld->day == 15)
        return "元宵";
    if (ld->month == 5 && ld->day == 5)
        return "端午";
    if (ld->month == 7 && ld->day == 7)
        return "七夕";
    if (ld->month == 8 && ld->day == 15)
        return "中秋";
    if (ld->month == 9 && ld->day == 9)
        return "重阳";
    if (ld->month == 12 && ld->day == 8)
        return "腊八";
    return 0;
}

static void cal_minutes_str(char *buf, int cap)
{
    int pos = 0;

    pos = app_int(buf, cap, pos, g_focus_minutes);
    app_str(buf, cap, pos, " 分钟");
}

static void rebuild_layer(void)
{
    int s = cal_scale();
    comp_rect_t p;
    comp_rect_t b;
    comp_rect_t r;
    comp_rect_t prev;
    comp_rect_t next;
    comp_rect_t minus;
    comp_rect_t plus;
    comp_rect_t focus;
    size_t need;
    long local;
    long today_days;
    int today_y;
    int today_m;
    int today_d;
    int today_wd;
    cs_lunar_date_t today_lunar;
    char buf[48];
    int pos;
    int row;
    int col;
    uint32_t content_x;
    uint32_t grid_y;
    uint32_t cell_w;
    uint32_t cell_h;
    long first_days;
    int first_wd;
    long grid_start;
    static const char *const wd_names[7] = {"一", "二", "三", "四", "五", "六", "日"};

    g_layer_valid = 0;
    if (!g_open)
        return;
    bounds_rect(&b);
    if (b.w < 8 || b.h < 8)
        return;
    g_layer_x = b.x;
    g_layer_y = b.y;
    g_layer_w = b.w;
    g_layer_h = b.h;
    need = (size_t)b.w * (size_t)b.h;
    if (need > g_layer_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(g_layer_px);
        g_layer_px = np;
        g_layer_cap = need;
    }
    memset(g_layer_px, 0, need * sizeof(uint32_t));

    panel_rect(&p);
    fill_round((int)p.x - 4 * s, (int)p.y - 2 * s, (int)p.w + 8 * s,
               (int)p.h + 4 * s, (CAL_RADIUS + 4u) * (uint32_t)s,
               0x00000000u, 55u);
    fill_round((int)p.x - 2 * s, (int)p.y - s, (int)p.w + 4 * s,
               (int)p.h + 2 * s, (CAL_RADIUS + 2u) * (uint32_t)s,
               0x00000000u, 85u);
    fill_round((int)p.x, (int)p.y, (int)p.w, (int)p.h,
               CAL_RADIUS * (uint32_t)s, CAL_BORDER, 255u);
    if (p.w > 2u * (uint32_t)s && p.h > 2u * (uint32_t)s)
        fill_round((int)p.x + s, (int)p.y + s, (int)p.w - 2 * s,
                   (int)p.h - 2 * s,
                   (CAL_RADIUS > 1u ? (CAL_RADIUS - 1u) * (uint32_t)s : 0u),
                   CAL_BG, 255u);

    local = g_compositor.taskbar.local_wall_time(&g_compositor.taskbar);
    if (local < 0)
        local = 0;
    today_days = floor_div(local, 86400L);
    g_last_day = today_days;
    cs_civil_from_days(today_days, &today_y, &today_m, &today_d);
    today_wd = cs_weekday_mon0(today_days);

    /* 顶部日期与农历 */
    buf[0] = '\0';
    pos = 0;
    pos = app_int(buf, (int)sizeof(buf), pos, today_m);
    pos = app_str(buf, (int)sizeof(buf), pos, "月");
    pos = app_int(buf, (int)sizeof(buf), pos, today_d);
    pos = app_str(buf, (int)sizeof(buf), pos, "日, 星期");
    app_str(buf, (int)sizeof(buf), pos, wd_names[today_wd]);
    draw_text((int)p.x + 14 * s, (int)p.y + 12 * s, buf, CAL_FG);

    if (cs_lunar_from_solar(today_y, today_m, today_d, &today_lunar) == 0)
    {
        buf[0] = '\0';
        pos = 0;
        if (today_lunar.leap)
            pos = app_str(buf, (int)sizeof(buf), pos, "闰");
        pos = app_str(buf, (int)sizeof(buf), pos,
                      cs_lunar_month_name(today_lunar.month));
        app_str(buf, (int)sizeof(buf), pos,
                cs_lunar_day_name(today_lunar.day));
        draw_text((int)p.x + 14 * s, (int)p.y + 32 * s, buf, CAL_DIM);
    }

    toggle_rect(&p, &r);
    fill_round((int)r.x, (int)r.y, (int)r.w, (int)r.h,
               6u * (uint32_t)s,
               g_hover == CAL_HIT_TOGGLE ? CAL_BTN_HOVER : CAL_BTN, 255u);
    draw_tri((int)(r.x + r.w / 2u), (int)(r.y + r.h / 2u), 8 * s, 5 * s,
             g_collapsed ? 0 : 1, CAL_DIM);

    if (g_collapsed)
    {
        g_layer_valid = 1;
        return;
    }

    /* 分隔线 */
    fill_round((int)p.x + 14 * s, (int)p.y + 54 * s,
               (int)p.w - 28 * s, s > 0 ? 1 : 1, 0, CAL_SEP, 255u);

    /* 月标题与翻页按钮 */
    buf[0] = '\0';
    pos = 0;
    pos = app_int(buf, (int)sizeof(buf), pos, g_view_year);
    pos = app_str(buf, (int)sizeof(buf), pos, "年");
    pos = app_int(buf, (int)sizeof(buf), pos, g_view_month);
    app_str(buf, (int)sizeof(buf), pos, "月");
    draw_text((int)p.x + 14 * s, (int)p.y + 66 * s, buf, CAL_FG);

    nav_rects(&p, &prev, &next);
    fill_round((int)prev.x, (int)prev.y, (int)prev.w, (int)prev.h,
               6u * (uint32_t)s,
               g_hover == CAL_HIT_PREV ? CAL_BTN_HOVER : CAL_BG, 255u);
    draw_tri((int)(prev.x + prev.w / 2u), (int)(prev.y + prev.h / 2u),
             8 * s, 5 * s, 0,
             g_hover == CAL_HIT_PREV ? CAL_FG : CAL_DIM);
    fill_round((int)next.x, (int)next.y, (int)next.w, (int)next.h,
               6u * (uint32_t)s,
               g_hover == CAL_HIT_NEXT ? CAL_BTN_HOVER : CAL_BG, 255u);
    draw_tri((int)(next.x + next.w / 2u), (int)(next.y + next.h / 2u),
             8 * s, 5 * s, 1,
             g_hover == CAL_HIT_NEXT ? CAL_FG : CAL_DIM);

    /* 星期表头 */
    content_x = p.x + 12u * (uint32_t)s;
    cell_w = CAL_COL_W * (uint32_t)s;
    for (col = 0; col < 7; col++)
    {
        uint32_t tw = text_w(wd_names[col]);

        draw_text((int)(content_x + (uint32_t)col * cell_w +
                        (cell_w > tw ? (cell_w - tw) / 2u : 0u)),
                  (int)p.y + 100 * s, wd_names[col], 0x00D2D2D2u);
    }

    /* 日期网格 */
    grid_y = p.y + 124u * (uint32_t)s;
    cell_h = CAL_CELL_H * (uint32_t)s;
    first_days = cs_days_from_civil(g_view_year, g_view_month, 1);
    first_wd = cs_weekday_mon0(first_days);
    grid_start = first_days - first_wd;
    for (row = 0; row < 6; row++)
    {
        for (col = 0; col < 7; col++)
        {
            long day = grid_start + (long)row * 7L + (long)col;
            int cy;
            int cm;
            int cd;
            int in_month;
            int is_today;
            cs_lunar_date_t ld;
            int lunar_ok;
            const char *fest;
            const char *term;
            const char *label = 0;
            char lbl[24];
            char daystr[8];
            uint32_t cx;
            uint32_t cell_x;
            uint32_t cell_y;
            uint32_t date_col;
            uint32_t label_col;
            uint32_t tw;

            cs_civil_from_days(day, &cy, &cm, &cd);
            in_month = (cy == g_view_year && cm == g_view_month);
            is_today = (cy == today_y && cm == today_m && cd == today_d);
            lunar_ok = cs_lunar_from_solar(cy, cm, cd, &ld) == 0;
            fest = solar_festival(cm, cd);
            if (fest == 0 && lunar_ok)
                fest = lunar_festival(&ld);
            term = 0;
            lbl[0] = '\0';
            if (fest != 0)
            {
                label = fest;
            }
            else if ((term = cs_solar_term_name(cy, cm, cd)) != 0)
            {
                label = term;
            }
            else if (lunar_ok)
            {
                int lp = 0;

                if (ld.day == 1)
                {
                    if (ld.leap)
                        lp = app_str(lbl, (int)sizeof(lbl), lp, "闰");
                    app_str(lbl, (int)sizeof(lbl), lp,
                            cs_lunar_month_name(ld.month));
                }
                else
                {
                    app_str(lbl, (int)sizeof(lbl), lp,
                            cs_lunar_day_name(ld.day));
                }
                label = lbl;
            }

            cell_x = content_x + (uint32_t)col * cell_w;
            cell_y = grid_y + (uint32_t)row * cell_h;
            cx = cell_x + cell_w / 2u;
            if (is_today)
            {
                uint32_t rad = 18u * (uint32_t)s;

                fill_round((int)(cx - rad),
                           (int)(cell_y + cell_h / 2u) - (int)rad,
                           (int)(rad * 2u), (int)(rad * 2u), rad,
                           CAL_ACCENT, 255u);
            }
            date_col = is_today ? 0x00FFFFFFu
                                : (in_month ? CAL_FG : CAL_OUT_FG);
            if (is_today)
                label_col = 0x00FFF3EEu;
            else if (fest != 0 || term != 0)
                label_col = in_month ? CAL_FEST : CAL_OUT_DIM;
            else
                label_col = in_month ? CAL_DIM : CAL_OUT_DIM;

            pos = 0;
            app_int(daystr, (int)sizeof(daystr), pos, cd);
            tw = text_w(daystr);
            draw_text((int)(cell_x + (cell_w > tw ? (cell_w - tw) / 2u : 0u)),
                      (int)cell_y + 4 * s, daystr, date_col);
            if (label != 0 && label[0] != '\0')
            {
                tw = text_w(label);
                draw_text((int)(cell_x +
                                (cell_w > tw ? (cell_w - tw) / 2u : 0u)),
                          (int)cell_y + 21 * s, label, label_col);
            }
        }
    }

    /* 底部分隔线 */
    fill_round((int)p.x + 14 * s, (int)p.y + 386 * s,
               (int)p.w - 28 * s, 1, 0, CAL_SEP, 255u);

    /* 专注控制栏 */
    footer_rects(&p, &minus, &plus, &focus);
    fill_round((int)minus.x, (int)minus.y, (int)minus.w, (int)minus.h,
               6u * (uint32_t)s,
               minus_disabled()
                   ? CAL_BTN_DISABLED
                   : (g_hover == CAL_HIT_MINUS ? CAL_BTN_HOVER : CAL_BTN),
               255u);
    fill_round((int)(minus.x + minus.w / 2u - 6u * (uint32_t)s),
               (int)(minus.y + minus.h / 2u - (uint32_t)s),
               12 * s, 2 * s, 1u * (uint32_t)s,
               minus_disabled() ? CAL_BTN_DISABLED_FG : CAL_BTN_FG, 255u);
    fill_round((int)plus.x, (int)plus.y, (int)plus.w, (int)plus.h,
               6u * (uint32_t)s,
               plus_disabled()
                   ? CAL_BTN_DISABLED
                   : (g_hover == CAL_HIT_PLUS ? CAL_BTN_HOVER : CAL_BTN),
               255u);
    fill_round((int)(plus.x + plus.w / 2u - 6u * (uint32_t)s),
               (int)(plus.y + plus.h / 2u - (uint32_t)s),
               12 * s, 2 * s, 1u * (uint32_t)s,
               plus_disabled() ? CAL_BTN_DISABLED_FG : CAL_BTN_FG, 255u);
    fill_round((int)(plus.x + plus.w / 2u - (uint32_t)s),
               (int)(plus.y + plus.h / 2u - 6u * (uint32_t)s),
               2 * s, 12 * s, 1u * (uint32_t)s,
               plus_disabled() ? CAL_BTN_DISABLED_FG : CAL_BTN_FG, 255u);

    cal_minutes_str(buf, (int)sizeof(buf));
    {
        uint32_t tw = text_w(buf);
        int mid_l = (int)(minus.x + minus.w);
        int mid_r = (int)plus.x;
        int tx = mid_l + (mid_r - mid_l - (int)tw) / 2;

        draw_text(tx, (int)p.y + 403 * s, buf, CAL_FG);
    }

    fill_round((int)focus.x, (int)focus.y, (int)focus.w, (int)focus.h,
               8u * (uint32_t)s,
               g_hover == CAL_HIT_FOCUS ? 0x004A4A4Au : 0x003B3B3Bu,
               255u);
    {
        const char *flabel = g_focus_running ? "停止专注" : "开始专注";
        uint32_t tw = text_w(flabel);
        int icon_w = 8 * s;
        int gap = 6 * s;
        int total = icon_w + gap + (int)tw;
        int fx = (int)focus.x + ((int)focus.w - total) / 2;
        int fcy = (int)(focus.y + focus.h / 2u);

        if (g_focus_running)
            fill_round(fx + 1 * s, fcy - 4 * s, 7 * s, 8 * s,
                       1u * (uint32_t)s, CAL_BTN_FG, 255u);
        else
            draw_tri(fx + icon_w / 2, fcy, icon_w, 10 * s, 2, CAL_BTN_FG);
        draw_text(fx + icon_w + gap, (int)focus.y + 8 * s, flabel,
                  CAL_BTN_FG);
    }
    g_layer_valid = 1;
}

static void state_changed(void)
{
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
}

static void update_view_for_today(void)
{
    long local = g_compositor.taskbar.local_wall_time(&g_compositor.taskbar);
    long days;
    int y;
    int m;
    int d;

    if (local < 0)
        local = 0;
    days = floor_div(local, 86400L);
    cs_civil_from_days(days, &y, &m, &d);
    g_view_year = y;
    g_view_month = m;
}

void calendar_open(void)
{
    update_view_for_today();
    g_collapsed = 0;
    g_hover = CAL_HIT_NONE;
    g_open = 1;
    state_changed();
}

void calendar_close(void)
{
    if (!g_open && !g_layer_valid)
        return;
    g_open = 0;
    g_hover = CAL_HIT_NONE;
    g_layer_valid = 0;
    g_compositor.renderer.dirty = 1;
}

void calendar_toggle(void)
{
    if (g_open)
        calendar_close();
    else
        calendar_open();
}

int calendar_active(void)
{
    return g_open;
}

int calendar_on_click(uint32_t x, uint32_t y)
{
    comp_rect_t p;
    int target;

    if (!g_open)
        return 0;
    panel_rect(&p);
    if (!pt_in(&p, x, y))
    {
        calendar_close();
        return 1;
    }
    target = hit_target(x, y);
    if (target == CAL_HIT_TOGGLE)
    {
        g_collapsed = !g_collapsed;
        g_hover = CAL_HIT_NONE;
        state_changed();
        return 1;
    }
    if (g_collapsed)
        return 1;
    if (target == CAL_HIT_PREV)
    {
        if (--g_view_month < 1)
        {
            g_view_month = 12;
            if (g_view_year > 1900)
                g_view_year--;
        }
        state_changed();
        return 1;
    }
    if (target == CAL_HIT_NEXT)
    {
        if (++g_view_month > 12)
        {
            g_view_month = 1;
            if (g_view_year < 2100)
                g_view_year++;
        }
        state_changed();
        return 1;
    }
    if (target == CAL_HIT_MINUS)
    {
        if (!minus_disabled())
        {
            g_focus_minutes -= 5;
            if (g_focus_minutes < 5)
                g_focus_minutes = 5;
            state_changed();
        }
        return 1;
    }
    if (target == CAL_HIT_PLUS)
    {
        if (!plus_disabled())
        {
            g_focus_minutes += 5;
            if (g_focus_minutes > 120)
                g_focus_minutes = 120;
            state_changed();
        }
        return 1;
    }
    if (target == CAL_HIT_FOCUS)
    {
        if (g_focus_running)
        {
            g_focus_running = 0;
        }
        else
        {
            g_focus_running = 1;
            g_focus_end_ms = mono_ms() +
                             (uint64_t)g_focus_minutes * 60000ULL;
            log_success("COMP", "focus start %d min\n", g_focus_minutes);
        }
        state_changed();
        return 1;
    }
    return 1;
}

int calendar_on_motion(uint32_t x, uint32_t y)
{
    int target;

    if (!g_open)
        return 0;
    target = hit_target(x, y);
    if (target != g_hover)
    {
        g_hover = target;
        state_changed();
    }
    return 1;
}

int calendar_on_key(uint16_t code, int value)
{
    if (!g_open)
        return 0;
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        calendar_close();
        return 1;
    }
    if (code == INPUT_KEY_LEFT || code == INPUT_KEY_UP)
    {
        if (--g_view_month < 1)
        {
            g_view_month = 12;
            if (g_view_year > 1900)
                g_view_year--;
        }
        state_changed();
        return 1;
    }
    if (code == INPUT_KEY_RIGHT || code == INPUT_KEY_DOWN)
    {
        if (++g_view_month > 12)
        {
            g_view_month = 1;
            if (g_view_year < 2100)
                g_view_year++;
        }
        state_changed();
        return 1;
    }
    return 1;
}

void calendar_tick(void)
{
    int changed = 0;
    long local;
    long days;

    if (g_focus_running && mono_ms() >= g_focus_end_ms)
    {
        g_focus_running = 0;
        log_success("COMP", "focus done\n");
        changed = 1;
    }
    if (!g_open)
        return;
    local = g_compositor.taskbar.local_wall_time(&g_compositor.taskbar);
    if (local < 0)
        local = 0;
    days = floor_div(local, 86400L);
    if (days != g_last_day)
        changed = 1;
    if (changed)
    {
        rebuild_layer();
        g_compositor.renderer.dirty = 1;
    }
}

int calendar_bounds(comp_rect_t *r)
{
    if (r == NULL || !g_open || !g_layer_valid || g_layer_px == NULL)
        return 0;
    r->x = g_layer_x;
    r->y = g_layer_y;
    r->w = g_layer_w;
    r->h = g_layer_h;
    return 1;
}

void calendar_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                           uint32_t height)
{
    uint32_t i;
    uint32_t j;

    if (dst == NULL || !g_open || !g_layer_valid || g_layer_px == NULL)
        return;
    for (j = 0; j < g_layer_h; j++)
    {
        uint32_t sy = g_layer_y + j;
        unsigned long doff;
        unsigned long soff;

        if (sy >= height)
            continue;
        doff = (unsigned long)sy * stride + g_layer_x;
        soff = (unsigned long)j * g_layer_w;
        for (i = 0; i < g_layer_w; i++)
        {
            uint32_t sx = g_layer_x + i;
            uint32_t sp;
            uint32_t sa;
            uint32_t d;

            if (sx >= width)
                break;
            sp = g_layer_px[soff + i];
            sa = sp >> 24;
            if (sa == 0)
                continue;
            if (sa == 255)
            {
                dst[doff + i] = sp & 0x00FFFFFFu;
                continue;
            }
            d = dst[doff + i];
            {
                uint32_t inv = 255u - sa;
                uint32_t rr = ((sp >> 16) & 0xFFu) +
                              (((d >> 16) & 0xFFu) * inv + 127u) / 255u;
                uint32_t gg = ((sp >> 8) & 0xFFu) +
                              (((d >> 8) & 0xFFu) * inv + 127u) / 255u;
                uint32_t bb = (sp & 0xFFu) +
                              ((d & 0xFFu) * inv + 127u) / 255u;

                if (rr > 255)
                    rr = 255;
                if (gg > 255)
                    gg = 255;
                if (bb > 255)
                    bb = 255;
                dst[doff + i] = (rr << 16) | (gg << 8) | bb;
            }
        }
    }
}
