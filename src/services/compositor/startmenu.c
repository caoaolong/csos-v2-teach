#include "comp.h"
#include "startmenu.h"
#include "app_icons.h"
#include "desk_icon.h"
#include "i18n.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SM_W 360u
#define SM_PAD 8u
#define SM_TOP 14u
#define SM_SEARCH_H 32u
#define SM_GAP 10u
#define SM_ROW_H 36u
#define SM_POWER_H 34u
#define SM_RADIUS 8u
#define SM_SEP_GAP 8u
#define SM_BOTTOM 8u
#define SM_NAPP 4
#define SM_SEARCH_MAX 48

#define SM_T_NONE -1
#define SM_T_SEARCH 0
#define SM_T_APP_BASE 100
#define SM_T_SHUTDOWN 200
#define SM_T_RESTART 201

typedef struct start_app
{
    uint8_t app_id; /* 0 explorer,1 terminal,2 notepad,3 settings */
    uint8_t str_id;
    const char *icon_name;
} start_app_t;

static const start_app_t g_apps[SM_NAPP] = {
    {0, STR_APP_EXPLORER, "explorer"},
    {1, STR_APP_TERMINAL, "terminal"},
    {2, STR_APP_NOTEPAD, "notepad"},
    {3, STR_APP_SETTINGS, "settings"},
};

static const char g_icon_power[] =
    "................"
    ".......##......."
    ".......##......."
    ".......##......."
    "...###.##.###..."
    "..##...##...##.."
    "..##........##.."
    ".##..........##."
    ".##..........##."
    ".##..........##."
    "..##........##.."
    "..##........##.."
    "...###....###..."
    ".....######....."
    "................"
    "................";

static const char g_icon_restart[] =
    "................"
    "......####...##."
    "....###..###.###"
    "...##......#####"
    "..##........###."
    "..##........##.."
    "..##............"
    "..##............"
    "..##........##.."
    "..##........##.."
    "...##......##..."
    "....###..###...."
    "......####......"
    "................"
    "................"
    "................";

static int g_open;
static int g_hover = SM_T_NONE;
static int g_search_focus;
static char g_search[SM_SEARCH_MAX];
static int g_search_len;
static int g_shift;
static int g_filtered[SM_NAPP];
static int g_nfiltered;

static uint32_t *g_layer_px;
static size_t g_layer_cap;
static uint32_t g_layer_x;
static uint32_t g_layer_y;
static uint32_t g_layer_w;
static uint32_t g_layer_h;
static int g_layer_valid;

static int sscale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : (int)g_compositor.renderer.scale;
}

static uint32_t work_h(void)
{
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);

    return g_compositor.renderer.height > bh ? g_compositor.renderer.height - bh : g_compositor.renderer.height;
}

static void panel_rect(comp_rect_t *r)
{
    int s = sscale();
    uint32_t w = SM_W * (uint32_t)s;
    uint32_t h = (SM_TOP + SM_SEARCH_H + SM_GAP + SM_NAPP * SM_ROW_H +
                  SM_SEP_GAP + 1u + SM_SEP_GAP + 2u * SM_POWER_H +
                  SM_BOTTOM) *
                 (uint32_t)s;
    uint32_t wh = work_h();
    uint32_t x = 4u * (uint32_t)s;
    uint32_t y;

    if (w > g_compositor.renderer.width)
        w = g_compositor.renderer.width;
    if (h > wh)
        h = wh;
    if (x + w > g_compositor.renderer.width)
        x = g_compositor.renderer.width > w ? g_compositor.renderer.width - w : 0u;
    y = wh > h + 4u * (uint32_t)s ? wh - h - 4u * (uint32_t)s : 0u;
    r->x = x;
    r->y = y;
    r->w = w;
    r->h = h;
}

static void search_rect(const comp_rect_t *p, comp_rect_t *r)
{
    int s = sscale();

    r->x = p->x + SM_TOP * 0 + SM_TOP * (uint32_t)s;
    r->y = p->y + SM_TOP * (uint32_t)s;
    r->w = p->w > 2u * SM_TOP * (uint32_t)s
               ? p->w - 2u * SM_TOP * (uint32_t)s
               : 0u;
    r->h = SM_SEARCH_H * (uint32_t)s;
}

static uint32_t apps_y(const comp_rect_t *p)
{
    return p->y + (SM_TOP + SM_SEARCH_H + SM_GAP) * (uint32_t)sscale();
}

static uint32_t power_y(const comp_rect_t *p)
{
    int s = sscale();

    return p->y + (SM_TOP + SM_SEARCH_H + SM_GAP + SM_NAPP * SM_ROW_H +
                   SM_SEP_GAP + 1u + SM_SEP_GAP) *
                      (uint32_t)s;
}

static uint32_t sep_y(const comp_rect_t *p)
{
    int s = sscale();

    return p->y + (SM_TOP + SM_SEARCH_H + SM_GAP + SM_NAPP * SM_ROW_H +
                   SM_SEP_GAP) *
                      (uint32_t)s;
}

static int icontains(const char *hay, const char *needle)
{
    unsigned long i;
    unsigned long hn;
    unsigned long nn;

    if (needle == NULL || needle[0] == '\0')
        return 1;
    if (hay == NULL)
        return 0;
    hn = strlen(hay);
    nn = strlen(needle);
    if (nn > hn)
        return 0;
    for (i = 0; i + nn <= hn; i++)
    {
        unsigned long j;

        for (j = 0; j < nn; j++)
        {
            unsigned char a = (unsigned char)hay[i + j];
            unsigned char b = (unsigned char)needle[j];

            if (a >= 'A' && a <= 'Z')
                a = (unsigned char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z')
                b = (unsigned char)(b - 'A' + 'a');
            if (a != b)
                break;
        }
        if (j == nn)
            return 1;
    }
    return 0;
}

static void apply_filter(void)
{
    int i;

    g_nfiltered = 0;
    for (i = 0; i < SM_NAPP; i++)
    {
        const char *label = comp_tr(g_apps[i].str_id);

        if (g_search_len == 0 || icontains(label, g_search) ||
            icontains(g_apps[i].icon_name, g_search))
            g_filtered[g_nfiltered++] = i;
    }
}

static int hit_target(uint32_t x, uint32_t y)
{
    comp_rect_t p;
    comp_rect_t sr;
    int s = sscale();
    int i;
    uint32_t ay;
    uint32_t py;

    panel_rect(&p);
    if (x < p.x || x >= p.x + p.w || y < p.y || y >= p.y + p.h)
        return SM_T_NONE;
    search_rect(&p, &sr);
    if (x >= sr.x && x < sr.x + sr.w && y >= sr.y && y < sr.y + sr.h)
        return SM_T_SEARCH;
    ay = apps_y(&p);
    for (i = 0; i < g_nfiltered; i++)
    {
        uint32_t ry = ay + (uint32_t)i * SM_ROW_H * (uint32_t)s;

        if (y >= ry && y < ry + SM_ROW_H * (uint32_t)s)
            return SM_T_APP_BASE + i;
    }
    py = power_y(&p);
    for (i = 0; i < 2; i++)
    {
        uint32_t ry = py + (uint32_t)i * SM_POWER_H * (uint32_t)s;

        if (y >= ry && y < ry + SM_POWER_H * (uint32_t)s)
            return i == 0 ? SM_T_SHUTDOWN : SM_T_RESTART;
    }
    return SM_T_NONE;
}

/* ---- 预乘 ARGB 绘制 ---- */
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
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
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
    unsigned long n = 0;

    if (s == NULL)
        return 0;
    while (s[n] != '\0')
        n++;
    return g_compositor.renderer.text_width(&g_compositor.renderer, s, n);
}

static void draw_mask(int x, int y, const char *bmp, uint32_t fg)
{
    int s = sscale();
    int r;
    int c;

    for (r = 0; r < 16; r++)
    {
        for (c = 0; c < 16; c++)
        {
            if (bmp[r * 16 + c] != '#')
                continue;
            fill_round(x + c * s, y + r * s, s, s, 0, fg, 255);
        }
    }
}

static void draw_app_icon(const cs_app_icon_t *icon, int ix, int iy, int gw,
                          int gh)
{
    int dy;
    int dx;

    if (icon == NULL)
        return;
    for (dy = 0; dy < gh; dy++)
    {
        int sy = (dy + 1) * (int)APP_ICON_GLYPH_H / (gh + 1);

        if (sy >= (int)APP_ICON_GLYPH_H)
            sy = (int)APP_ICON_GLYPH_H - 1;
        for (dx = 0; dx < gw; dx++)
        {
            int sx = (dx + 1) * (int)APP_ICON_GLYPH_W / (gw + 1);
            uint32_t c;

            if (sx >= (int)APP_ICON_GLYPH_W)
                sx = (int)APP_ICON_GLYPH_W - 1;
            c = icon->pixels[(uint32_t)sy * APP_ICON_GLYPH_W + (uint32_t)sx];
            if (c != 0 && (c >> 24) != 0)
                lpx_blend(ix - (int)g_layer_x + dx,
                          iy - (int)g_layer_y + dy, c & 0x00FFFFFFu,
                          c >> 24);
        }
    }
}

static void rebuild_layer(void)
{
    int s = sscale();
    comp_rect_t p;
    comp_rect_t sr;
    uint32_t ay;
    uint32_t py;
    uint32_t sy;
    size_t need;
    int i;
    int width;
    int height;
    uint32_t fh;

    g_layer_valid = 0;
    if (!g_open)
        return;
    panel_rect(&p);
    if (p.w < 8 || p.h < 8)
        return;
    g_layer_x = p.x;
    g_layer_y = p.y;
    g_layer_w = p.w;
    g_layer_h = p.h;
    need = (size_t)p.w * (size_t)p.h;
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
    fill_round((int)p.x, (int)p.y, (int)p.w, (int)p.h,
               SM_RADIUS * (uint32_t)s, 0x003F3F3Fu, 255);
    if (p.w > 2u * (uint32_t)s && p.h > 2u * (uint32_t)s)
        fill_round((int)p.x + s, (int)p.y + s, (int)p.w - 2 * s,
                   (int)p.h - 2 * s,
                   SM_RADIUS > 1u ? (SM_RADIUS - 1u) * (uint32_t)s : 0u,
                   0x00252525u, 255);

    search_rect(&p, &sr);
    fill_round((int)sr.x, (int)sr.y, (int)sr.w, (int)sr.h, 4u * (uint32_t)s,
               g_search_focus ? COMP_ACCENT : 0x003C3C3Cu, 255);
    if (sr.w > 2u * (uint32_t)s && sr.h > 2u * (uint32_t)s)
        fill_round((int)sr.x + s, (int)sr.y + s, (int)sr.w - 2 * s,
                   (int)sr.h - 2 * s, 3u * (uint32_t)s, 0x001B1B1Bu, 255);
    fh = COMP_FONT_H * g_compositor.renderer.scale;
    {
        int sx = (int)sr.x + 8 * s;
        int ty = (int)sr.y + (int)((sr.h > fh ? (sr.h - fh) / 2u : 0u));

        if (g_search_len > 0)
            draw_text(sx, ty, g_search, 0x00F3F3F3u);
        else
            draw_text(sx, ty, comp_tr(STR_START_SEARCH), 0x008A8A8Au);
        if (g_search_focus)
        {
            uint32_t tw = g_search_len > 0 ? text_w(g_search) : 0u;
            uint32_t cx = (uint32_t)sx + tw;
            int cxm = (int)sr.x + (int)sr.w - 8 * s;

            if (cx > (uint32_t)cxm)
                cx = cxm > 0 ? (uint32_t)cxm : 0u;
            fill_round((int)cx, ty, 2 * s > 1 ? s : 1, (int)fh, 0,
                       0x00FFFFFFu, 255);
        }
    }

    ay = apps_y(&p);
    if (g_nfiltered == 0)
    {
        uint32_t tw = text_w(comp_tr(STR_START_NO_RESULTS));
        int tx = (int)p.x + ((int)p.w - (int)tw) / 2;
        int ty = (int)ay + (int)((SM_ROW_H * (uint32_t)s - fh) / 2u);

        draw_text(tx, ty, comp_tr(STR_START_NO_RESULTS), 0x008A8A8Au);
    }
    for (i = 0; i < g_nfiltered; i++)
    {
        const start_app_t *ap = &g_apps[g_filtered[i]];
        const char *label = comp_tr(ap->str_id);
        uint32_t ry = ay + (uint32_t)i * SM_ROW_H * (uint32_t)s;
        int rx = (int)p.x + SM_PAD * s;
        int rw = (int)p.w - 2 * SM_PAD * s;
        int rh = (int)(SM_ROW_H * (uint32_t)s);
        int gw = 20 * s;
        int gh = 15 * s;
        int ix = rx + 8 * s;
        int iy = (int)ry + (rh - gh) / 2;
        int tx = (int)p.x + 44 * s;
        int ty = (int)ry + (int)((SM_ROW_H * (uint32_t)s > fh
                                      ? (SM_ROW_H * (uint32_t)s - fh) / 2u
                                      : 0u));

        if (g_hover == SM_T_APP_BASE + i)
            fill_round(rx, (int)ry, rw, rh, 4u * (uint32_t)s, 0x003A3A3Au,
                       255);
        draw_app_icon(app_icons_lookup(ap->icon_name), ix, iy, gw, gh);
        draw_text(tx, ty, label, 0x00F3F3F3u);
    }

    sy = sep_y(&p);
    fill_round((int)p.x + 14 * s, (int)sy, (int)p.w - 28 * s,
               s > 0 ? s : 1, 0, 0x00404040u, 255);

    py = power_y(&p);
    for (i = 0; i < 2; i++)
    {
        uint32_t ry = py + (uint32_t)i * SM_POWER_H * (uint32_t)s;
        int rx = (int)p.x + SM_PAD * s;
        int rw = (int)p.w - 2 * SM_PAD * s;
        int rh = (int)(SM_POWER_H * (uint32_t)s);
        int target = i == 0 ? SM_T_SHUTDOWN : SM_T_RESTART;
        const char *label =
            comp_tr(i == 0 ? STR_START_SHUTDOWN : STR_START_RESTART);
        int ix = rx + 10 * s;
        int iy = (int)ry + (rh - 16 * s) / 2;
        int tx = (int)p.x + 44 * s;
        int ty = (int)ry + (int)((SM_POWER_H * (uint32_t)s > fh
                                      ? (SM_POWER_H * (uint32_t)s - fh) / 2u
                                      : 0u));

        if (g_hover == target)
            fill_round(rx, (int)ry, rw, rh, 4u * (uint32_t)s, 0x003A3A3Au,
                       255);
        draw_mask(ix, iy, i == 0 ? g_icon_power : g_icon_restart,
                  0x00D8D8D8u);
        draw_text(tx, ty, label, 0x00F3F3F3u);
    }
    (void)width;
    (void)height;
    g_layer_valid = 1;
}

static void launch_app(int app_id)
{
    if (app_id >= 0 && app_id <= 2)
    {
        desk_icon_open_at(app_id);
        return;
    }
    if (app_id == 3)
    {
        if (g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_SETTINGS, g_compositor.desktop.now_ms))
        {
            log_failure("COMP", "settings still launching, click ignored\n");
            return;
        }
        log_success("COMP", "start menu open settings\n");
        g_compositor.ipc.spawn_settings(&g_compositor.ipc);
    }
}

void startmenu_open(void)
{
    g_search_len = 0;
    g_search[0] = '\0';
    g_search_focus = 1;
    g_hover = SM_T_NONE;
    g_open = 1;
    apply_filter();
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
}

void startmenu_close(void)
{
    if (!g_open && !g_layer_valid)
        return;
    g_open = 0;
    g_layer_valid = 0;
    g_compositor.renderer.dirty = 1;
}

void startmenu_toggle(void)
{
    if (g_open)
        startmenu_close();
    else
        startmenu_open();
}

int startmenu_active(void)
{
    return g_open;
}

int startmenu_on_click(uint32_t x, uint32_t y)
{
    comp_rect_t p;
    int target;

    if (!g_open)
        return 0;
    panel_rect(&p);
    if (x < p.x || x >= p.x + p.w || y < p.y || y >= p.y + p.h)
    {
        startmenu_close();
        return 1;
    }
    target = hit_target(x, y);
    if (target == SM_T_SEARCH)
    {
        g_search_focus = 1;
        rebuild_layer();
        g_compositor.renderer.dirty = 1;
        return 1;
    }
    if (target >= SM_T_APP_BASE && target < SM_T_APP_BASE + SM_NAPP)
    {
        int idx = target - SM_T_APP_BASE;
        int app_id;

        if (idx < 0 || idx >= g_nfiltered)
            return 1;
        app_id = g_apps[g_filtered[idx]].app_id;
        startmenu_close();
        launch_app(app_id);
        return 1;
    }
    if (target == SM_T_SHUTDOWN)
    {
        startmenu_close();
        log_success("COMP", "start menu shutdown\n");
        power_off();
        return 1;
    }
    if (target == SM_T_RESTART)
    {
        startmenu_close();
        log_success("COMP", "start menu restart\n");
        reboot_system();
        return 1;
    }
    g_search_focus = 0;
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
    return 1;
}

int startmenu_on_motion(uint32_t x, uint32_t y)
{
    int target;

    if (!g_open)
        return 0;
    target = hit_target(x, y);
    if (target != g_hover)
    {
        g_hover = target;
        rebuild_layer();
        g_compositor.renderer.dirty = 1;
    }
    return 1;
}

int startmenu_on_key(uint16_t code, int value)
{
    char ch;

    if (!g_open)
        return 0;
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        g_shift = value ? 1 : 0;
        return 1;
    }
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        startmenu_close();
        return 1;
    }
    if (code == INPUT_KEY_BACKSPACE)
    {
        if (g_search_len > 0)
        {
            g_search_len--;
            while (g_search_len > 0 &&
                   ((unsigned char)g_search[g_search_len] & 0xC0) == 0x80)
                g_search_len--;
        }
        g_search[g_search_len] = '\0';
        apply_filter();
        g_hover = SM_T_NONE;
        rebuild_layer();
        g_compositor.renderer.dirty = 1;
        return 1;
    }
    if (code == INPUT_KEY_ENTER)
    {
        if (g_nfiltered > 0)
        {
            int app_id = g_apps[g_filtered[0]].app_id;

            startmenu_close();
            launch_app(app_id);
        }
        return 1;
    }
    ch = input_key_to_ascii_shift(code, g_shift);
    if (ch >= 0x20 && ch <= 0x7E && g_search_len + 1 < SM_SEARCH_MAX)
    {
        g_search[g_search_len++] = ch;
        g_search[g_search_len] = '\0';
        g_search_focus = 1;
        apply_filter();
        g_hover = SM_T_NONE;
        rebuild_layer();
        g_compositor.renderer.dirty = 1;
    }
    return 1;
}

int startmenu_text_cp(uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (!g_open || cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (g_search_len + (int)nb >= SM_SEARCH_MAX)
        return 0;
    for (i = 0; i < nb; i++)
        g_search[g_search_len++] = tmp[i];
    g_search[g_search_len] = '\0';
    g_search_focus = 1;
    apply_filter();
    g_hover = SM_T_NONE;
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
    return 1;
}

int startmenu_bounds(comp_rect_t *r)
{
    if (r == NULL || !g_open || !g_layer_valid || g_layer_px == NULL)
        return 0;
    r->x = g_layer_x;
    r->y = g_layer_y;
    r->w = g_layer_w;
    r->h = g_layer_h;
    return 1;
}

void startmenu_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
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
                uint32_t r = ((sp >> 16) & 0xFFu) +
                             (((d >> 16) & 0xFFu) * inv + 127u) / 255u;
                uint32_t g = ((sp >> 8) & 0xFFu) +
                             (((d >> 8) & 0xFFu) * inv + 127u) / 255u;
                uint32_t b = (sp & 0xFFu) +
                             ((d & 0xFFu) * inv + 127u) / 255u;

                if (r > 255)
                    r = 255;
                if (g > 255)
                    g = 255;
                if (b > 255)
                    b = 255;
                dst[doff + i] = (r << 16) | (g << 8) | b;
            }
        }
    }
}
