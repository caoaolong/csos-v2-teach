#include "comp.h"
#include "switcher.h"
#include "i18n.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SWITCH_MAX 16
#define SW_ROW_H 34u
#define SW_PAD 6u
#define SW_RADIUS 8u

static int g_open;
static int g_count;
static int g_sel;
static unsigned long g_seqs[SWITCH_MAX];
static char g_titles[SWITCH_MAX][64];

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

static int corner_bit(int px, int py, int w, int h, int r)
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

static uint32_t corner_cov(int px, int py, int w, int h, int r, int bit)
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
            int bit = corner_bit(rx, ry, w, h, r);
            uint32_t cov = bit ? corner_cov(rx, ry, w, h, r, bit) : 16u;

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

static uint32_t text_width(const char *s)
{
    unsigned long n = 0;

    while (s[n] != '\0')
        n++;
    return g_compositor.renderer.text_width(&g_compositor.renderer, s, n);
}

static void rebuild_layer(void)
{
    int s = sscale();
    uint32_t pad = SW_PAD * (uint32_t)s;
    uint32_t row_h = SW_ROW_H * (uint32_t)s;
    uint32_t maxw = 0;
    uint32_t w;
    uint32_t h;
    uint32_t work_h;
    uint32_t x;
    uint32_t y;
    size_t need;
    int i;

    g_layer_valid = 0;
    if (!g_open || g_count <= 0)
        return;
    for (i = 0; i < g_count; i++)
    {
        uint32_t tw = text_width(g_titles[i]);

        if (tw > maxw)
            maxw = tw;
    }
    w = maxw + 36u * (uint32_t)s;
    if (w < 240u * (uint32_t)s)
        w = 240u * (uint32_t)s;
    if (g_compositor.renderer.width > 40u * (uint32_t)s && w > g_compositor.renderer.width - 40u * (uint32_t)s)
        w = g_compositor.renderer.width - 40u * (uint32_t)s;
    work_h = g_compositor.renderer.height > g_compositor.taskbar.height(&g_compositor.taskbar) ? g_compositor.renderer.height - g_compositor.taskbar.height(&g_compositor.taskbar) : g_compositor.renderer.height;
    h = (uint32_t)g_count * row_h + 2u * pad;
    if (h > work_h)
        h = work_h;
    x = g_compositor.renderer.width > w ? (g_compositor.renderer.width - w) / 2u : 0u;
    y = work_h > h ? (work_h - h) / 2u : 0u;
    g_layer_x = x;
    g_layer_y = y;
    g_layer_w = w;
    g_layer_h = h;
    need = (size_t)w * (size_t)h;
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
    fill_round((int)x, (int)y, (int)w, (int)h, SW_RADIUS * (uint32_t)s,
               0x003F3F3Fu, 255);
    if (w > 2u * (uint32_t)s && h > 2u * (uint32_t)s)
        fill_round((int)x + s, (int)y + s, (int)w - 2 * s, (int)h - 2 * s,
                   SW_RADIUS * (uint32_t)s > (uint32_t)s
                       ? (SW_RADIUS - 1u) * (uint32_t)s
                       : 0u,
                   0x00252525u, 255);
    for (i = 0; i < g_count; i++)
    {
        uint32_t ry = y + pad + (uint32_t)i * row_h;
        uint32_t rx = x + pad;
        uint32_t rw = w - 2u * pad;
        uint32_t ch = COMP_FONT_H * g_compositor.renderer.scale;
        int ty = (int)ry + (int)((row_h > ch ? (row_h - ch) / 2u : 0u));
        uint32_t tw = text_width(g_titles[i]);
        int tx = (int)rx + (int)((rw > tw ? (rw - tw) / 2u : 0u));
        uint32_t fg = i == g_sel ? 0x00FFFFFFu : 0x00E8E8E8u;

        if (ry + row_h > y + h - pad && i + 1 == g_count)
            break;
        if (i == g_sel)
            fill_round((int)rx, (int)ry, (int)rw, (int)row_h - s,
                       4u * (uint32_t)s, COMP_ACCENT_DIM, 255);
        draw_text(tx, ty, g_titles[i], fg);
    }
    g_layer_valid = 1;
}

static void gather_windows(void)
{
    cs_window_t *w;
    int n = 0;

    g_count = 0;
    for (w = g_compositor.desktop.first_window(&g_compositor.desktop); w != NULL && n < SWITCH_MAX; w = g_compositor.desktop.next_window(&g_compositor.desktop, w))
    {
        g_seqs[g_count] = w->seq;
        {
            const char *t = comp_window_title(w->title);
            unsigned long k = 0;

            while (t[k] != '\0' && k + 1 < sizeof(g_titles[0]))
            {
                g_titles[g_count][k] = t[k];
                k++;
            }
            g_titles[g_count][k] = '\0';
        }
        g_count++;
        n++;
    }
}

void switcher_open(int reverse)
{
    int i;
    int focus_idx = -1;

    gather_windows();
    if (g_count <= 0)
        return;
    if (g_compositor.desktop.focused_window != NULL)
    {
        for (i = 0; i < g_count; i++)
        {
            if (g_seqs[i] == g_compositor.desktop.focused_window->seq)
            {
                focus_idx = i;
                break;
            }
        }
    }
    if (focus_idx >= 0)
        g_sel = (focus_idx + (reverse ? -1 : 1) + g_count) % g_count;
    else
        g_sel = reverse ? g_count - 1 : 0;
    g_open = 1;
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
}

void switcher_cycle(int reverse)
{
    if (!g_open || g_count <= 0)
        return;
    g_sel = (g_sel + (reverse ? -1 : 1) + g_count) % g_count;
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
}

void switcher_commit(void)
{
    cs_window_t *target = NULL;

    if (!g_open)
        return;
    if (g_count > 0 && g_sel >= 0 && g_sel < g_count)
        target = g_compositor.desktop.by_sequence(&g_compositor.desktop, g_seqs[g_sel]);
    g_open = 0;
    g_layer_valid = 0;
    g_compositor.renderer.dirty = 1;
    if (target != NULL)
        (void)g_compositor.desktop.focus_raise(&g_compositor.desktop, target);
}

void switcher_cancel(void)
{
    if (!g_open)
        return;
    g_open = 0;
    g_layer_valid = 0;
    g_compositor.renderer.dirty = 1;
}

int switcher_active(void)
{
    return g_open;
}

int switcher_bounds(comp_rect_t *r)
{
    if (r == NULL || !g_open || !g_layer_valid || g_layer_px == NULL)
        return 0;
    r->x = g_layer_x;
    r->y = g_layer_y;
    r->w = g_layer_w;
    r->h = g_layer_h;
    return 1;
}

void switcher_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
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
