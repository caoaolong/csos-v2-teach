#include "comp.h"
#include "calendar.h"
#include "i18n.h"
#include "ime.h"
#include "tfont.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <abi.h>
#include <timezone.h>

#define TASKBAR_H 44
#define TASKBTN_FACE 0x00282828u
#define WINBTN_LABEL_W 10
#define WINBTN_LABEL_MINW 44
#define TRAY_BTN_W 34u
#define TRAY_BTN_GAP 2u

static uint32_t taskbar_button_shade(uint32_t c, int pct)
{
    int r = (int)((c >> 16) & 0xFFu);
    int g = (int)((c >> 8) & 0xFFu);
    int b = (int)(c & 0xFFu);

    r += r * pct / 100;
    g += g * pct / 100;
    b += b * pct / 100;
    if (r < 0)
        r = 0;
    if (r > 255)
        r = 255;
    if (g < 0)
        g = 0;
    if (g > 255)
        g = 255;
    if (b < 0)
        b = 0;
    if (b > 255)
        b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void taskbar_button_set_colors(cw_button_t *b, uint32_t base,
                                      uint32_t fg)
{
    b->base = base;
    b->base_hover = taskbar_button_shade(base, 12);
    b->base_pressed = taskbar_button_shade(base, -16);
    b->base_disabled = taskbar_button_shade(base, -10);
    b->fg = fg;
    b->fg_hover = fg;
    b->fg_pressed = fg;
    b->fg_disabled = fg;
    b->muted = 0;
}

static uint32_t taskbar_height(cs_taskbar_t *self)
{
    return TASKBAR_H * self->owner->renderer.scale;
}

static int taskbar_window_count(cs_taskbar_t *self)
{
    cs_desktop_t *d = &self->owner->desktop;
    return d->taskbar_count != NULL ? d->taskbar_count(d) : 0;
}

static cs_window_t *taskbar_window_nth(cs_taskbar_t *self, int n)
{
    cs_desktop_t *d = &self->owner->desktop;
    return d->taskbar_nth != NULL ? d->taskbar_nth(d, n) : NULL;
}

static void taskbar_paint(cs_taskbar_t *self);
static void taskbar_repaint(cs_taskbar_t *self);

static uint32_t taskbar_clock_w(cs_taskbar_t *self)
{
    return (uint32_t)(10 * COMP_FONT_W + 12) * self->owner->renderer.scale;
}


static int taskbar_volume_muted(cs_taskbar_t *self)
{
    return self->muted;
}

static void taskbar_toggle_volume(cs_taskbar_t *self)
{
    self->muted = !self->muted;
}

static int tray_battery_present(cs_taskbar_t *self)
{
    if (self->battery_cached < 0)
    {
        long caps = hw_caps();

        self->battery_cached =
            (caps > 0 && (caps & HWINFO_CAP_BATTERY) != 0) ? 1 : 0;
    }
    return self->battery_cached;
}

static void taskbar_tray_layout(cs_taskbar_t *self, comp_rect_t *clk,
                                comp_rect_t rects[TRAY_BTN_COUNT])
{
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;
    uint32_t bh = taskbar_height(self);
    uint32_t bh2 = bh > 8 * s ? bh - 8 * s : bh;
    uint32_t gap = TRAY_BTN_GAP * s;
    uint32_t clock_gap = 6 * s;
    uint32_t y = self->owner->renderer.height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    uint32_t cw = taskbar_clock_w(self);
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
    if (self->owner->renderer.height <= bh)
        return;
    clk->w = cw > self->owner->renderer.width ? self->owner->renderer.width : cw;
    clk->h = bh2;
    clk->x = self->owner->renderer.width > 8 * s + clk->w ? self->owner->renderer.width - 8 * s - clk->w : 0;
    clk->y = y;

    if (tray_battery_present(self))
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

static void taskbar_tray_rect(cs_taskbar_t *self, int id, comp_rect_t *r)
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
    taskbar_tray_layout(self, &clk, rects);
    *r = rects[id];
}

static int taskbar_tray_hit(cs_taskbar_t *self, int id, uint32_t x, uint32_t y)
{
    comp_rect_t r;

    taskbar_tray_rect(self, id, &r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

static void taskbar_ime_rect(cs_taskbar_t *self, comp_rect_t *r)
{
    taskbar_tray_rect(self, TRAY_BTN_IME, r);
}

static int taskbar_ime_hit(cs_taskbar_t *self, uint32_t x, uint32_t y)
{
    comp_rect_t r;

    taskbar_ime_rect(self, &r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

static void taskbar_clock_rect(cs_taskbar_t *self, comp_rect_t *r)
{
    comp_rect_t rects[TRAY_BTN_COUNT];

    if (r == 0)
        return;
    taskbar_tray_layout(self, r, rects);
}

static int taskbar_clock_hit(cs_taskbar_t *self, uint32_t x, uint32_t y)
{
    comp_rect_t r;

    taskbar_clock_rect(self, &r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

static void taskbar_start_rect(cs_taskbar_t *self, comp_rect_t *r)
{
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;
    uint32_t bh = taskbar_height(self);
    uint32_t bh2 = bh > 8 * s ? bh - 8 * s : bh;

    r->x = 4 * s;
    r->y = self->owner->renderer.height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    r->w = bh2;
    r->h = bh2;
    if (self->owner->renderer.height <= bh)
    {
        r->x = 0;
        r->y = 0;
        r->w = 0;
        r->h = 0;
    }
}

static int taskbar_start_hit(cs_taskbar_t *self, uint32_t x, uint32_t y)
{
    comp_rect_t r;

    taskbar_start_rect(self, &r);
    return r.w != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
           y < r.y + r.h;
}

/* 任务栏布局：左侧开始按钮 + 窗口按钮，右侧托盘（语言/时钟）+ 设置钮。 */
static void taskbar_win_rect(cs_taskbar_t *self, int n, comp_rect_t *r)
{
    uint32_t bh = taskbar_height(self);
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
    if (self->owner->renderer.height <= bh)
        return;
    gap = 4 * self->owner->renderer.scale;
    defw = (uint32_t)(WINBTN_LABEL_W * COMP_FONT_W + 12) * self->owner->renderer.scale;
    bh2 = bh > 8 * self->owner->renderer.scale ? bh - 8 * self->owner->renderer.scale : bh;
    x0 = 4 * self->owner->renderer.scale + bh2 + gap;
    cnt = taskbar_window_count(self);
    bw = defw;
    if (cnt > 0)
    {
        comp_rect_t tray_left;
        uint32_t right;

        taskbar_tray_rect(self, TRAY_BTN_CHEVRON, &tray_left);
        right = tray_left.x > gap ? tray_left.x - gap : 0;
        {
            uint32_t avail = right > x0 ? right - x0 : 0;

            if ((uint32_t)cnt * (defw + gap) > avail)
            {
                bw = avail / (uint32_t)cnt > gap
                         ? avail / (uint32_t)cnt - gap
                         : 0;
                if (bw < WINBTN_LABEL_MINW * self->owner->renderer.scale && bw != 0)
                    bw = WINBTN_LABEL_MINW * self->owner->renderer.scale;
            }
        }
    }
    r->x = x0 + (uint32_t)n * (bw + gap);
    r->y = self->owner->renderer.height - bh + (bh > bh2 ? (bh - bh2) / 2 : 0);
    r->w = bw;
    r->h = bh2;
    if (bw == 0 || r->x + r->w > self->owner->renderer.width)
    {
        r->w = 0;
        r->h = 0;
    }
}

static void taskbar_settings_rect(cs_taskbar_t *self, comp_rect_t *r)
{
    /* 设置入口已收进开始菜单；任务栏最右侧留给时钟，托盘按钮左移 */
    if (r == 0)
        return;
    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
}

static int taskbar_settings_hit(cs_taskbar_t *self, uint32_t x, uint32_t y)
{
    return cw_button_hit(&self->settings_btn, x, y);
}

static void taskbar_settings_build(cs_taskbar_t *self, cw_button_t *b)
{
    comp_rect_t r;
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;

    taskbar_settings_rect(self, &r);
    cw_button_init(b, r.x, r.y, r.w, r.h, NULL, CW_BTN_ICON_GEAR,
                   (uint8_t)(COMP_FONT_W * s), (uint8_t)(COMP_FONT_H * s),
                   (uint8_t)s);
    b->base = 0;
    b->base_hover = 0x00353535u;
    b->base_pressed = 0x00212121u;
    b->base_disabled = 0;
    b->radius = 5u * s;
    b->fg = COMP_FG_RGB;
    b->fg_hover = COMP_FG_RGB;
    b->fg_pressed = COMP_FG_RGB;
    b->fg_disabled = COMP_FG_RGB;
}

static int taskbar_win_at(cs_taskbar_t *self, uint32_t x, uint32_t y)
{
    int n;

    for (n = 0;; n++)
    {
        comp_rect_t b;

        if (taskbar_window_nth(self, n) == NULL)
            return -1;
        taskbar_win_rect(self, n, &b);
        if (b.w != 0 && x >= b.x && x < b.x + b.w && y >= b.y &&
            y < b.y + b.h)
            return n;
    }
}

static void taskbar_set_timezone(cs_taskbar_t *self, int minutes)
{
    if (minutes < CSOS_TZ_MIN_MINUTES)
        minutes = CSOS_TZ_MIN_MINUTES;
    if (minutes > CSOS_TZ_MAX_MINUTES)
        minutes = CSOS_TZ_MAX_MINUTES;
    self->tz_minutes = minutes;
    taskbar_repaint(self);
}

static int taskbar_tz_minutes(cs_taskbar_t *self)
{
    if (self->tz_minutes == 0x7fffffff)
        self->tz_minutes = csos_timezone_load();
    return self->tz_minutes;
}

static long taskbar_local_seconds(cs_taskbar_t *self)
{
    long t = wall_time();

    if (t <= 0)
        t = 0;
    return t + (long)taskbar_tz_minutes(self) * 60L;
}

static long taskbar_local_wall_time(cs_taskbar_t *self)
{
    return taskbar_local_seconds(self);
}

static uint32_t taskbar_minutes(cs_taskbar_t *self)
{
    long local = taskbar_local_seconds(self);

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

static void taskbar_tick(cs_taskbar_t *self)
{
    static uint32_t last = 0xFFFFFFFFu;
    uint32_t m = taskbar_minutes(self);

    if (last != 0xFFFFFFFFu && m != last)
    {
        last = m;
        taskbar_repaint(self);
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

static void tray_draw_mask(cs_taskbar_t *self, const char *const rows[16],
                           uint32_t x, uint32_t y, uint32_t fg, uint32_t fill,
                           const comp_rect_t *clip)
{
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;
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
                g_compositor.renderer.fill_clip(&g_compositor.renderer, x + col, y + row, 1u, 1u, fg, clip);
            else if (ch == 'G' && fill != 0)
                g_compositor.renderer.fill_clip(&g_compositor.renderer, x + col, y + row, 1u, 1u, fill, clip);
        }
    }
}

static void tray_paint_button_bg(cs_taskbar_t *self, const comp_rect_t *r,
                                 int hover, const comp_rect_t *clip)
{
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;

    if (!hover || r->w == 0 || r->h == 0)
        return;
    g_compositor.renderer.fill_round_clip(&g_compositor.renderer, r->x, r->y, r->w, r->h, 4u * s, COMP_ROUND_ALL,
                         0x00303030u, clip);
}

static void tray_paint_icons(cs_taskbar_t *self, const comp_rect_t *clip)
{
    uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;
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

        taskbar_tray_rect(self, id, &r);
        if (r.w == 0 || r.h == 0)
            continue;
        hover = taskbar_tray_hit(self, id, self->owner->renderer.cx, self->owner->renderer.cy);
        tray_paint_button_bg(self, &r, hover, clip);
        ix = r.x + (r.w > mw ? (r.w - mw) / 2u : 0u);
        iy = r.y + (r.h > mw ? (r.h - mw) / 2u : 0u);
        cx = r.x + r.w / 2u;
        cy = r.y + r.h / 2u;
        if (id == TRAY_BTN_CHEVRON)
        {
            tray_draw_mask(self, g_tray_icon_chevron, ix, iy, 0x00D0D0D0u, 0,
                           clip);
        }
        else if (id == TRAY_BTN_LANG)
        {
            const char *lt = g_lang ? "\xE4\xB8\xAD" : "EN";
            unsigned long ln = g_lang ? 3 : 2;
            uint32_t tw = g_compositor.renderer.text_width(&g_compositor.renderer, lt, ln);
            uint32_t fh = COMP_FONT_H * s;

            g_compositor.renderer.text_clip(&g_compositor.renderer, r.x + (r.w > tw ? (r.w - tw) / 2u : 0u),
                           r.y + (r.h > fh ? (r.h - fh) / 2u : 0u), lt, ln,
                           0x00E0E0E0u, clip);
        }
        else if (id == TRAY_BTN_IME)
        {
            const char *it = ime_active() ? "\xE6\x8B\xBC" : "A";
            unsigned long in = ime_active() ? 3 : 1;
            uint32_t tw = g_compositor.renderer.text_width(&g_compositor.renderer, it, in);
            uint32_t fh = COMP_FONT_H * s;
            uint32_t d = 24u * s;

            g_compositor.renderer.fill_round_clip(&g_compositor.renderer, cx - d / 2u, cy - d / 2u, d, d, d / 2u,
                                 COMP_ROUND_ALL, 0x001FAE58u, clip);
            g_compositor.renderer.text_clip(&g_compositor.renderer, cx - tw / 2u, cy - fh / 2u, it, in,
                           0x00FFFFFFu, clip);
        }
        else if (id == TRAY_BTN_WIFI)
        {
            tray_draw_mask(self, g_tray_icon_wifi, ix, iy, 0x00E2E2E2u, 0, clip);
        }
        else if (id == TRAY_BTN_VOLUME)
        {
            tray_draw_mask(self, g_tray_icon_volume, ix, iy,
                           self->muted ? 0x00808080u
                                               : 0x00E2E2E2u,
                           0, clip);
            if (self->muted)
            {
                uint32_t i;
                uint32_t m = 9u * s;

                for (i = 0; i < m; i++)
                {
                    g_compositor.renderer.fill_clip(&g_compositor.renderer, cx - 12u * s + i, cy - 5u * s + i,
                                   (uint32_t)s, (uint32_t)s, 0x00B0B0B0u,
                                   clip);
                    g_compositor.renderer.fill_clip(&g_compositor.renderer, cx - 3u * s - i, cy - 5u * s + i,
                                   (uint32_t)s, (uint32_t)s, 0x00B0B0B0u,
                                   clip);
                }
            }
        }
        else if (id == TRAY_BTN_BATTERY)
        {
            tray_draw_mask(self, g_tray_icon_battery, ix, iy, 0x00E4E4E4u,
                           0x008FD37Bu, clip);
        }
    }
}

static void taskbar_paint(cs_taskbar_t *self)
{
    comp_rect_t r;
    comp_rect_t clip;
    cw_button_t b;
    uint32_t sbh = taskbar_height(self);
    uint32_t sbh2 = sbh > 8 * self->owner->renderer.scale ? sbh - 8 * self->owner->renderer.scale : sbh;
    int n;

    clip.x = 0;
    clip.y = 0;
    clip.w = self->owner->renderer.width;
    clip.h = self->owner->renderer.height;
    taskbar_start_rect(self, &r);
    if (r.w != 0)
    {
        uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;
        uint32_t cell = 5u * s;
        uint32_t lg = 2u * s;
        uint32_t total = 2u * cell + lg;
        uint32_t lx = r.x + (r.w > total ? (r.w - total) / 2u : 0u);
        uint32_t ly = r.y + (r.h > total ? (r.h - total) / 2u : 0u);

        if (g_compositor.startmenu.active(&g_compositor.startmenu) || taskbar_start_hit(self, self->owner->renderer.cx, self->owner->renderer.cy))
        {
            g_compositor.renderer.fill_round_clip(&g_compositor.renderer, r.x, r.y, r.w, r.h, 4u * s,
                                 COMP_ROUND_ALL,
                                 g_compositor.startmenu.active(&g_compositor.startmenu) ? 0x003A3A3Au
                                                    : 0x00323232u,
                                 &clip);
        }
        g_compositor.renderer.fill_clip(&g_compositor.renderer, lx, ly, cell, cell, COMP_ACCENT, &clip);
        g_compositor.renderer.fill_clip(&g_compositor.renderer, lx + cell + lg, ly, cell, cell, COMP_ACCENT, &clip);
        g_compositor.renderer.fill_clip(&g_compositor.renderer, lx, ly + cell + lg, cell, cell, COMP_ACCENT, &clip);
        g_compositor.renderer.fill_clip(&g_compositor.renderer, lx + cell + lg, ly + cell + lg, cell, cell,
                       COMP_ACCENT, &clip);
    }
    for (n = 0;; n++)
    {
        cs_window_t *w = taskbar_window_nth(self, n);

        if (w == NULL)
            break;
        taskbar_win_rect(self, n, &r);
        if (r.w == 0)
            break;
        {
            uint32_t s = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;

            cw_button_init(&b, r.x, r.y, r.w, r.h, comp_window_title(w->title),
                           CW_BTN_ICON_TEXT, (uint8_t)(COMP_FONT_W * s),
                           (uint8_t)(COMP_FONT_H * s), (uint8_t)s);
            b.radius = 5u * s;
            b.align = CW_BTN_ALIGN_LEFT;
            if (w->focused)
                taskbar_button_set_colors(&b, 0x00383838u, 0x00FFFFFFu);
            else if (w->minimized)
                taskbar_button_set_colors(&b, taskbar_button_shade(0x00202020u, -10),
                                          0x00888888u);
            else
                taskbar_button_set_colors(&b, 0x002B2B2Bu, 0x00D8D8D8u);
            cw_button_set_state(&b, cw_button_hit(&b, self->owner->renderer.cx,
                                                  self->owner->renderer.cy),
                                0, 0);
            cw_button_paint(&b);
        }
        if (w->focused && r.w > 24u * self->owner->renderer.scale)
        {
            g_compositor.renderer.fill_round_clip(&g_compositor.renderer, r.x + 10u * self->owner->renderer.scale,
                                 r.y + r.h - 4u * self->owner->renderer.scale,
                                 r.w - 20u * self->owner->renderer.scale, 2u * self->owner->renderer.scale,
                                 self->owner->renderer.scale, COMP_ROUND_ALL, COMP_ACCENT, &clip);
        }
    }
    {
        comp_rect_t cr;
        char tbuf[6];
        char dbuf[11];
        uint32_t m = taskbar_minutes(self);
        uint32_t line_h = COMP_FONT_H * self->owner->renderer.scale;

        taskbar_clock_rect(self, &cr);
        taskbar_time_str(m, tbuf);
        taskbar_date_str(taskbar_local_seconds(self), dbuf);
        if (cr.w != 0)
        {
            uint32_t tw = g_compositor.renderer.text_width(&g_compositor.renderer, tbuf, 5);
            uint32_t dw = g_compositor.renderer.text_width(&g_compositor.renderer, dbuf, 10);
            uint32_t total_h = line_h * 2u;
            uint32_t cy0 = cr.y + (cr.h > total_h ? (cr.h - total_h) / 2u : 0u);
            uint32_t cs = self->owner->renderer.scale < 1 ? 1 : self->owner->renderer.scale;

            if (calendar_active() || taskbar_clock_hit(self, self->owner->renderer.cx, self->owner->renderer.cy))
                g_compositor.renderer.fill_round_clip(&g_compositor.renderer, cr.x, cr.y, cr.w, cr.h, 4u * cs,
                                     COMP_ROUND_ALL,
                                     calendar_active() ? 0x00323232u
                                                       : 0x002A2A2Au,
                                     &clip);
            g_compositor.renderer.text_clip(&g_compositor.renderer, cr.x + (cr.w > tw ? (cr.w - tw) / 2u : 0u),
                           cy0, tbuf, 5, 0x00E8E8E8u, &clip);
            g_compositor.renderer.text_clip(&g_compositor.renderer, cr.x + (cr.w > dw ? (cr.w - dw) / 2u : 0u),
                           cy0 + line_h, dbuf, 10, 0x00C8C8C8u, &clip);
        }
    }
    tray_paint_icons(self, &clip);
    (void)sbh2;
}

static void taskbar_repaint(cs_taskbar_t *self)
{
    uint32_t bh = taskbar_height(self);

    if (self->owner->renderer.height <= bh)
        return;
    g_compositor.renderer.paint_desktop_rect(&g_compositor.renderer, 0, self->owner->renderer.height - bh, self->owner->renderer.width, bh);
    taskbar_paint(self);
}

void cs_taskbar_init(cs_taskbar_t *self, cs_compositor_t *owner)
{
    if (self == NULL)
        return;
    memset(self, 0, sizeof(*self));
    self->owner = owner;
    self->battery_cached = -1;
    self->tz_minutes = 0x7fffffff;
    self->last_minute = 0xFFFFFFFFu;

    self->height = taskbar_height;
    self->paint = taskbar_paint;
    self->repaint = taskbar_repaint;
    self->tick = taskbar_tick;
    self->set_timezone = taskbar_set_timezone;
    self->local_wall_time = taskbar_local_wall_time;
    self->toggle_volume = taskbar_toggle_volume;
    self->volume_muted = taskbar_volume_muted;
    self->start_rect = taskbar_start_rect;
    self->start_hit = taskbar_start_hit;
    self->win_rect = taskbar_win_rect;
    self->win_at = taskbar_win_at;
    self->tray_rect = taskbar_tray_rect;
    self->tray_hit = taskbar_tray_hit;
    self->ime_rect = taskbar_ime_rect;
    self->ime_hit = taskbar_ime_hit;
    self->clock_rect = taskbar_clock_rect;
    self->clock_hit = taskbar_clock_hit;
    self->settings_rect = taskbar_settings_rect;
    self->settings_hit = taskbar_settings_hit;
    self->window_count = taskbar_window_count;
    self->window_nth = taskbar_window_nth;

    taskbar_settings_build(self, &self->settings_btn);
}
