#include "comp.h"
#include "i18n.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SW_ROW_H 34u
#define SW_PAD 6u
#define SW_RADIUS 8u

static int sscale(cs_switcher_t *self)
{
    return self->owner->renderer.scale < 1 ? 1 : (int)self->owner->renderer.scale;
}

static void lpx_blend(cs_switcher_t *self, int x, int y, uint32_t color,
                      uint32_t alpha)
{
    uint32_t *p;
    uint32_t sr;
    uint32_t sg;
    uint32_t sb;
    uint32_t inv;
    uint32_t d;

    if (x < 0 || y < 0 || (uint32_t)x >= self->layer_w ||
        (uint32_t)y >= self->layer_h || alpha == 0)
        return;
    if (alpha > 255)
        alpha = 255;
    sr = ((color >> 16) & 0xFFu) * alpha / 255u;
    sg = ((color >> 8) & 0xFFu) * alpha / 255u;
    sb = (color & 0xFFu) * alpha / 255u;
    p = &self->layer_px[(unsigned long)y * self->layer_w + (uint32_t)x];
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

static void fill_round(cs_switcher_t *self, int x, int y, int w, int h,
                       uint32_t radius, uint32_t color, uint32_t alpha)
{
    int lx0 = x - (int)self->layer_x;
    int ly0 = y - (int)self->layer_y;
    int lx1 = lx0 + w;
    int ly1 = ly0 + h;
    int r = (int)radius;
    int cx0 = lx0 < 0 ? 0 : lx0;
    int cy0 = ly0 < 0 ? 0 : ly0;
    int cx1 = lx1 > (int)self->layer_w ? (int)self->layer_w : lx1;
    int cy1 = ly1 > (int)self->layer_h ? (int)self->layer_h : ly1;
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
                lpx_blend(self, i, j, color, alpha * cov / 16u);
        }
    }
}

static void draw_text(cs_switcher_t *self, int x, int y, const char *s,
                      uint32_t fg)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t dx = 0;
    uint32_t ch = COMP_FONT_H * self->owner->renderer.scale;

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
        a = tfont_glyph_cp(cp, self->owner->renderer.scale, &cells);
        if (a == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            self->owner->fatal(self->owner, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        cw = (uint32_t)cells * COMP_FONT_W * self->owner->renderer.scale;
        for (r = 0; r < ch; r++)
        {
            int ly = y - (int)self->layer_y + (int)r;

            if (ly < 0 || (uint32_t)ly >= self->layer_h)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t av = a[(unsigned long)r * cw + c];
                int lx = x - (int)self->layer_x + (int)dx + (int)c;

                if (av)
                    lpx_blend(self, lx, ly, fg, av);
            }
        }
        dx += cw;
        i += nb;
    }
}

static uint32_t text_width(cs_switcher_t *self, const char *s)
{
    unsigned long n = 0;

    while (s[n] != '\0')
        n++;
    return self->owner->renderer.text_width(&self->owner->renderer, s, n);
}

static void rebuild_layer(cs_switcher_t *self)
{
    int s = sscale(self);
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

    self->layer_valid = 0;
    if (!self->opened || self->count <= 0)
        return;
    for (i = 0; i < self->count; i++)
    {
        uint32_t tw = text_width(self, self->titles[i]);

        if (tw > maxw)
            maxw = tw;
    }
    w = maxw + 36u * (uint32_t)s;
    if (w < 240u * (uint32_t)s)
        w = 240u * (uint32_t)s;
    if (self->owner->renderer.width > 40u * (uint32_t)s && w > self->owner->renderer.width - 40u * (uint32_t)s)
        w = self->owner->renderer.width - 40u * (uint32_t)s;
    work_h = self->owner->renderer.height > self->owner->taskbar.height(&self->owner->taskbar) ? self->owner->renderer.height - self->owner->taskbar.height(&self->owner->taskbar) : self->owner->renderer.height;
    h = (uint32_t)self->count * row_h + 2u * pad;
    if (h > work_h)
        h = work_h;
    x = self->owner->renderer.width > w ? (self->owner->renderer.width - w) / 2u : 0u;
    y = work_h > h ? (work_h - h) / 2u : 0u;
    self->layer_x = x;
    self->layer_y = y;
    self->layer_w = w;
    self->layer_h = h;
    need = (size_t)w * (size_t)h;
    if (need > self->layer_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(self->layer_px);
        self->layer_px = np;
        self->layer_cap = need;
    }
    memset(self->layer_px, 0, need * sizeof(uint32_t));
    fill_round(self, (int)x, (int)y, (int)w, (int)h, SW_RADIUS * (uint32_t)s,
               0x003F3F3Fu, 255);
    if (w > 2u * (uint32_t)s && h > 2u * (uint32_t)s)
        fill_round(self, (int)x + s, (int)y + s, (int)w - 2 * s, (int)h - 2 * s,
                   SW_RADIUS * (uint32_t)s > (uint32_t)s
                       ? (SW_RADIUS - 1u) * (uint32_t)s
                       : 0u,
                   0x00252525u, 255);
    for (i = 0; i < self->count; i++)
    {
        uint32_t ry = y + pad + (uint32_t)i * row_h;
        uint32_t rx = x + pad;
        uint32_t rw = w - 2u * pad;
        uint32_t ch = COMP_FONT_H * self->owner->renderer.scale;
        int ty = (int)ry + (int)((row_h > ch ? (row_h - ch) / 2u : 0u));
        uint32_t tw = text_width(self, self->titles[i]);
        int tx = (int)rx + (int)((rw > tw ? (rw - tw) / 2u : 0u));
        uint32_t fg = i == self->sel ? 0x00FFFFFFu : 0x00E8E8E8u;

        if (ry + row_h > y + h - pad && i + 1 == self->count)
            break;
        if (i == self->sel)
            fill_round(self, (int)rx, (int)ry, (int)rw, (int)row_h - s,
                       4u * (uint32_t)s, COMP_ACCENT_DIM, 255);
        draw_text(self, tx, ty, self->titles[i], fg);
    }
    self->layer_valid = 1;
}

static void gather_windows(cs_switcher_t *self)
{
    cs_window_t *w;
    int n = 0;

    self->count = 0;
    for (w = self->owner->desktop.first_window(&self->owner->desktop); w != NULL && n < SWITCHER_MAX; w = self->owner->desktop.next_window(&self->owner->desktop, w))
    {
        self->seqs[self->count] = w->seq;
        {
            const char *t = comp_window_title(w->title);
            unsigned long k = 0;

            while (t[k] != '\0' && k + 1 < sizeof(self->titles[0]))
            {
                self->titles[self->count][k] = t[k];
                k++;
            }
            self->titles[self->count][k] = '\0';
        }
        self->count++;
        n++;
    }
}

static void switcher_open(cs_switcher_t *self, int reverse)
{
    int i;
    int focus_idx = -1;

    gather_windows(self);
    if (self->count <= 0)
        return;
    if (self->owner->desktop.focused_window != NULL)
    {
        for (i = 0; i < self->count; i++)
        {
            if (self->seqs[i] == self->owner->desktop.focused_window->seq)
            {
                focus_idx = i;
                break;
            }
        }
    }
    if (focus_idx >= 0)
        self->sel = (focus_idx + (reverse ? -1 : 1) + self->count) % self->count;
    else
        self->sel = reverse ? self->count - 1 : 0;
    self->opened = 1;
    rebuild_layer(self);
    self->owner->renderer.dirty = 1;
}

static void switcher_cycle(cs_switcher_t *self, int reverse)
{
    if (!self->opened || self->count <= 0)
        return;
    self->sel = (self->sel + (reverse ? -1 : 1) + self->count) % self->count;
    rebuild_layer(self);
    self->owner->renderer.dirty = 1;
}

static void switcher_commit(cs_switcher_t *self)
{
    cs_window_t *target = NULL;

    if (!self->opened)
        return;
    if (self->count > 0 && self->sel >= 0 && self->sel < self->count)
        target = self->owner->desktop.by_sequence(&self->owner->desktop, self->seqs[self->sel]);
    self->opened = 0;
    self->layer_valid = 0;
    self->owner->renderer.dirty = 1;
    if (target != NULL)
        (void)self->owner->desktop.focus_raise(&self->owner->desktop, target);
}

static void switcher_cancel(cs_switcher_t *self)
{
    if (!self->opened)
        return;
    self->opened = 0;
    self->layer_valid = 0;
    self->owner->renderer.dirty = 1;
}

static int switcher_active(cs_switcher_t *self)
{
    return self->opened;
}

static int switcher_bounds(cs_switcher_t *self, comp_rect_t *r)
{
    if (r == NULL || !self->opened || !self->layer_valid || self->layer_px == NULL)
        return 0;
    r->x = self->layer_x;
    r->y = self->layer_y;
    r->w = self->layer_w;
    r->h = self->layer_h;
    return 1;
}

static void switcher_draw_overlay(cs_switcher_t *self, uint32_t *dst,
                                  uint32_t stride, uint32_t width,
                                  uint32_t height)
{
    uint32_t i;
    uint32_t j;

    if (dst == NULL || !self->opened || !self->layer_valid || self->layer_px == NULL)
        return;
    for (j = 0; j < self->layer_h; j++)
    {
        uint32_t sy = self->layer_y + j;
        unsigned long doff;
        unsigned long soff;

        if (sy >= height)
            continue;
        doff = (unsigned long)sy * stride + self->layer_x;
        soff = (unsigned long)j * self->layer_w;
        for (i = 0; i < self->layer_w; i++)
        {
            uint32_t sx = self->layer_x + i;
            uint32_t sp;
            uint32_t sa;
            uint32_t d;

            if (sx >= width)
                break;
            sp = self->layer_px[soff + i];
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

void cs_switcher_init(cs_switcher_t *self, cs_compositor_t *owner)
{
    if (self == NULL)
        return;
    memset(self, 0, sizeof(*self));
    self->owner = owner;
    self->open = switcher_open;
    self->cycle = switcher_cycle;
    self->commit = switcher_commit;
    self->cancel = switcher_cancel;
    self->active = switcher_active;
    self->bounds = switcher_bounds;
    self->draw_overlay = switcher_draw_overlay;
}
