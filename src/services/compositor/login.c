#include "comp.h"
#include "calendar.h"
#include "i18n.h"
#include "ime.h"
#include "menu.h"
#include "tfont.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <userdb.h>

#define LOGIN_HOVER_NONE -1
#define LOGIN_HOVER_BUTTON 100

typedef struct login_layout
{
    int s;
    uint32_t cx;
    uint32_t avatar_size;
    uint32_t avatar_x;
    uint32_t avatar_y;
    uint32_t name_y;
    uint32_t field_x;
    uint32_t field_y;
    uint32_t field_w;
    uint32_t field_h;
    uint32_t msg_y;
    uint32_t btn_x;
    uint32_t btn_y;
    uint32_t btn_w;
    uint32_t btn_h;
} login_layout_t;

static int login_scale(cs_login_t *self)
{
    int s = (int)self->owner->renderer.scale;

    return s < 1 ? 1 : s;
}

static void login_layout(cs_login_t *self, uint32_t width, uint32_t height,
                         login_layout_t *l)
{
    int s = login_scale(self);
    uint32_t av;
    uint32_t fw;

    memset(l, 0, sizeof(*l));
    l->s = s;
    l->cx = width / 2u;

    av = height * 9u / 100u;
    if (av < 64u * (uint32_t)s)
        av = 64u * (uint32_t)s;
    if (av > 120u * (uint32_t)s)
        av = 120u * (uint32_t)s;
    av &= ~1u;
    if (av < 32u)
        av = 32u;
    l->avatar_size = av;
    if (av > width)
        av = width;
    l->avatar_x = width > av ? (width - av) / 2u : 0u;
    l->avatar_y = height * 23u / 100u;
    if (l->avatar_y + av > height)
        l->avatar_y = height > av ? height - av : 0u;
    l->name_y = l->avatar_y + av + 18u * (uint32_t)s;

    fw = 340u * (uint32_t)s;
    if (fw + 48u * (uint32_t)s > width)
        fw = width > 48u * (uint32_t)s ? width - 48u * (uint32_t)s : width;
    if (fw < 120u)
        fw = width > 120u ? 120u : width;
    l->field_w = fw;
    l->field_h = 40u * (uint32_t)s;
    l->field_x = l->cx > fw / 2u ? l->cx - fw / 2u : 0u;
    l->field_y = l->name_y + 58u * (uint32_t)s;
    l->msg_y = l->field_y + l->field_h + 10u * (uint32_t)s;
    l->btn_w = fw;
    l->btn_h = 40u * (uint32_t)s;
    l->btn_x = l->field_x;
    l->btn_y = l->field_y + l->field_h + 36u * (uint32_t)s;
}

static void lp_blend(uint32_t *dst, uint32_t stride, uint32_t width,
                     uint32_t height, int x, int y, uint32_t color,
                     uint32_t alpha)
{
    uint32_t *p;
    uint32_t d;
    uint32_t dr;
    uint32_t dg;
    uint32_t db;

    if (x < 0 || y < 0 || (uint32_t)x >= width || (uint32_t)y >= height ||
        alpha == 0)
        return;
    if (alpha > 255)
        alpha = 255;
    p = &dst[(unsigned long)y * stride + (uint32_t)x];
    if (alpha == 255)
    {
        *p = color & 0x00FFFFFFu;
        return;
    }
    d = *p;
    dr = (d >> 16) & 0xFFu;
    dg = (d >> 8) & 0xFFu;
    db = d & 0xFFu;
    {
        uint32_t sr = (color >> 16) & 0xFFu;
        uint32_t sg = (color >> 8) & 0xFFu;
        uint32_t sb = color & 0xFFu;
        uint32_t inv = 255u - alpha;

        dr = (sr * alpha + dr * inv + 127u) / 255u;
        dg = (sg * alpha + dg * inv + 127u) / 255u;
        db = (sb * alpha + db * inv + 127u) / 255u;
    }
    *p = (dr << 16) | (dg << 8) | db;
}

static void lp_fill_rect_a(uint32_t *dst, uint32_t stride, uint32_t width,
                           uint32_t height, int x, int y, int w, int h,
                           uint32_t color, uint32_t alpha)
{
    int i;
    int j;

    if (w <= 0 || h <= 0 || alpha == 0)
        return;
    for (j = y; j < y + h; j++)
    {
        if (j < 0 || (uint32_t)j >= height)
            continue;
        for (i = x; i < x + w; i++)
        {
            if (i >= 0 && (uint32_t)i < width)
                lp_blend(dst, stride, width, height, i, j, color, alpha);
        }
    }
}

static int lp_corner_bit(int px, int py, int w, int h, int r)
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

static uint32_t lp_corner_cov(int px, int py, int w, int h, int r, int bit)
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
    else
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

static void lp_fill_round_a(uint32_t *dst, uint32_t stride, uint32_t width,
                            uint32_t height, int x, int y, int w, int h,
                            int radius, uint32_t color, uint32_t alpha)
{
    int r = radius;
    int i;
    int j;

    if (w <= 0 || h <= 0 || alpha == 0)
        return;
    if (r < 0)
        r = 0;
    if ((int64_t)r * 2 > w)
        r = w / 2;
    if ((int64_t)r * 2 > h)
        r = h / 2;
    for (j = y; j < y + h; j++)
    {
        if (j < 0 || (uint32_t)j >= height)
            continue;
        for (i = x; i < x + w; i++)
        {
            int rx = i - x;
            int ry = j - y;
            int bit;
            uint32_t cov;

            if (i < 0 || (uint32_t)i >= width)
                continue;
            bit = lp_corner_bit(rx, ry, w, h, r);
            cov = bit ? lp_corner_cov(rx, ry, w, h, r, bit) : 16u;
            if (cov)
                lp_blend(dst, stride, width, height, i, j, color,
                         alpha * cov / 16u);
        }
    }
}

static void lp_fill_round(uint32_t *dst, uint32_t stride, uint32_t width,
                          uint32_t height, int x, int y, int w, int h,
                          int radius, uint32_t color)
{
    lp_fill_round_a(dst, stride, width, height, x, y, w, h, radius, color,
                    255u);
}

static uint32_t lp_text_width_scaled(const char *s, uint32_t scale)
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
        const uint8_t *a;
        int cells = 1;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        a = tfont_glyph_cp(cp, scale, &cells);
        if (a == NULL)
        {
            i += nb;
            continue;
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        dx += (uint32_t)cells * COMP_FONT_W * scale;
        i += nb;
    }
    return dx;
}

static void lp_draw_text_scaled(uint32_t *dst, uint32_t stride,
                                uint32_t width, uint32_t height, int x,
                                int y, const char *s, uint32_t fg,
                                uint32_t scale)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t ch = COMP_FONT_H * scale;
    uint32_t dx = 0;

    if (p == NULL || scale == 0)
        return;
    while (p[len] != '\0')
        len++;
    while (i < len)
    {
        uint32_t cp;
        unsigned long nb;
        const uint8_t *a;
        int cells = 1;
        uint32_t cw;
        uint32_t r;
        uint32_t c;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        a = tfont_glyph_cp(cp, scale, &cells);
        if (a == NULL)
        {
            i += nb;
            continue;
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        cw = (uint32_t)cells * COMP_FONT_W * scale;
        for (r = 0; r < ch; r++)
        {
            for (c = 0; c < cw; c++)
            {
                uint32_t av = a[(unsigned long)r * cw + c];

                if (av)
                    lp_blend(dst, stride, width, height,
                             x + (int)dx + (int)c, y + (int)r, fg, av);
            }
        }
        dx += cw;
        i += nb;
    }
}

static void lp_ring(uint32_t *dst, uint32_t stride, uint32_t width,
                    uint32_t height, int cx, int cy, int r, int thick,
                    int top_open, uint32_t color, uint32_t alpha)
{
    int x0 = cx - r - 2;
    int x1 = cx + r + 2;
    int y0 = cy - r - 2;
    int y1 = cy + r + 2;
    int64_t ro2 = (int64_t)(r + thick / 2) * (r + thick / 2);
    int ri = r - (thick + 1) / 2;
    int64_t ri2 = ri > 0 ? (int64_t)ri * ri : 0;
    int x;
    int y;

    for (y = y0; y <= y1; y++)
    {
        for (x = x0; x <= x1; x++)
        {
            int dx = x - cx;
            int dy = y - cy;
            int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;

            if (d2 > ro2 || d2 < ri2)
                continue;
            if (top_open && dy < 0 && dx > -r / 2 && dx < r / 2)
                continue;
            lp_blend(dst, stride, width, height, x, y, color, alpha);
        }
    }
}

static void lp_disc(uint32_t *dst, uint32_t stride, uint32_t width,
                    uint32_t height, int cx, int cy, int r, uint32_t color,
                    uint32_t alpha)
{
    lp_fill_round_a(dst, stride, width, height, cx - r, cy - r, 2 * r,
                    2 * r, r, color, alpha);
}

static void lp_soft_blob(uint32_t *dst, uint32_t stride, uint32_t width,
                         uint32_t height, int cx, int cy, int rx, int ry,
                         uint32_t color, uint32_t max_alpha)
{
    int x0 = cx - rx;
    int x1 = cx + rx;
    int y0 = cy - ry;
    int y1 = cy + ry;
    int64_t rx2;
    int64_t ry2;
    int64_t cap;
    int x;
    int y;

    if (rx <= 0 || ry <= 0)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (int)width)
        x1 = (int)width;
    if (y1 > (int)height)
        y1 = (int)height;
    rx2 = (int64_t)rx * rx;
    ry2 = (int64_t)ry * ry;
    cap = rx2 * ry2;
    for (y = y0; y < y1; y++)
    {
        int64_t dy = y - cy;
        int64_t dy_term = dy * dy * rx2;

        for (x = x0; x < x1; x++)
        {
            int64_t dx = x - cx;
            int64_t d = dx * dx * ry2 + dy_term;
            int64_t f;
            uint32_t a;

            if (d >= cap)
                continue;
            f = (cap - d) * 256 / cap;
            f = f * f / 256;
            a = (uint32_t)(max_alpha * f / 256);
            if (a)
                lp_blend(dst, stride, width, height, x, y, color, a);
        }
    }
}

static void login_build_background(cs_login_t *self, uint32_t width,
                                   uint32_t height)
{
    uint32_t *dst;
    uint32_t y;
    size_t need;

    if (width < 16 || height < 16)
        return;
    need = (size_t)width * (size_t)height;
    if (need > self->bg_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(self->bg_px);
        self->bg_px = np;
        self->bg_cap = need;
    }
    if (self->bg_px == NULL)
        return;
    dst = self->bg_px;
    for (y = 0; y < height; y++)
    {
        uint32_t t = height > 1 ? y * 255u / (height - 1u) : 0u;
        uint32_t r = (5u * (255u - t) + 8u * t) / 255u;
        uint32_t g = (17u * (255u - t) + 34u * t) / 255u;
        uint32_t b = (37u * (255u - t) + 74u * t) / 255u;
        uint32_t color = (r << 16) | (g << 8) | b;
        uint32_t *row = &dst[(unsigned long)y * width];
        uint32_t x;

        for (x = 0; x < width; x++)
            row[x] = color;
    }
    lp_soft_blob(dst, width, width, height,
                 (int)(width * 68u / 100u), (int)(height * 30u / 100u),
                 (int)(height * 62u / 100u), (int)(height * 48u / 100u),
                 0x001C5EA8u, 210u);
    lp_soft_blob(dst, width, width, height,
                 (int)(width * 30u / 100u), (int)(height * 72u / 100u),
                 (int)(height * 58u / 100u), (int)(height * 45u / 100u),
                 0x00227AC0u, 120u);
    lp_soft_blob(dst, width, width, height,
                 (int)(width * 52u / 100u), (int)(height * 46u / 100u),
                 (int)(height * 40u / 100u), (int)(height * 34u / 100u),
                 0x00164E96u, 130u);
    self->bg_w = width;
    self->bg_h = height;
    self->bg_valid = 1;
}

static void login_draw_avatar(uint32_t *dst, uint32_t stride, uint32_t width,
                              uint32_t height, int x, int y, int size,
                              int shadow)
{
    int s = size;
    int64_t r8 = (int64_t)size * 4;
    int64_t rr = r8 * r8;
    int i;
    int j;
    uint32_t bg = 0x00566C88u;
    uint32_t fg = 0x00F2F6FCu;

    if (size <= 0)
        return;
    if (shadow)
    {
        lp_fill_round_a(dst, stride, width, height, x - 8, y - 6,
                        size + 16, size + 16, (size + 16) / 2, 0x00000000u,
                        74u);
    }
    lp_fill_round_a(dst, stride, width, height, x, y, size, size, size / 2,
                    bg, 255u);
    for (j = 0; j < s; j++)
    {
        for (i = 0; i < s; i++)
        {
            uint32_t cov = 0;
            int sx;
            int sy;

            for (sy = 0; sy < 4; sy++)
            {
                for (sx = 0; sx < 4; sx++)
                {
                    int64_t px = (int64_t)i * 8 + 2 * sx + 1 - r8;
                    int64_t py = (int64_t)j * 8 + 2 * sy + 1 - r8;
                    int64_t d2 = px * px + py * py;
                    int64_t clip = r8 - 4;
                    int64_t head_y = -r8 * 17 / 100;
                    int64_t head_r = r8 * 22 / 100;
                    int64_t body_y = r8 * 45 / 100;
                    int64_t body_rx = r8 * 55 / 100;
                    int64_t body_ry = r8 * 42 / 100;
                    int in_outer;
                    int in_head;
                    int in_body;

                    if (d2 > clip * clip)
                        continue;
                    in_outer = 1;
                    in_head = (px * px + (py - head_y) * (py - head_y) <=
                               head_r * head_r);
                    in_body =
                        (body_rx > 0 && body_ry > 0 &&
                         px * px * body_ry * body_ry +
                                 (py - body_y) * (py - body_y) *
                                     body_rx * body_rx <=
                             body_rx * body_rx * body_ry * body_ry);
                    if (in_outer && (in_head || in_body))
                        cov++;
                }
            }
            if (cov)
                lp_blend(dst, stride, width, height, x + i, y + j, fg,
                         cov * 244u / 16u);
        }
    }
}

static void lp_draw_power_icon(uint32_t *dst, uint32_t stride,
                               uint32_t width, uint32_t height, int cx,
                               int cy, int r, uint32_t color, uint32_t alpha)
{
    int thick = r / 3;

    if (thick < 2)
        thick = 2;
    lp_ring(dst, stride, width, height, cx, cy, r, thick, 1, color, alpha);
    lp_fill_rect_a(dst, stride, width, height, cx - thick / 2,
                   cy - r - thick, thick, r + thick * 2, color, alpha);
}

static void lp_arc_upper(uint32_t *dst, uint32_t stride, uint32_t width,
                         uint32_t height, int cx, int cy, int r, int thick,
                         uint32_t color, uint32_t alpha)
{
    int x0 = cx - r - 2;
    int x1 = cx + r + 2;
    int y0 = cy - r - 2;
    int y1 = cy + 1;
    int64_t ro2 = (int64_t)(r + thick / 2) * (r + thick / 2);
    int ri = r - (thick + 1) / 2;
    int64_t ri2 = ri > 0 ? (int64_t)ri * ri : 0;
    int x;
    int y;

    for (y = y0; y <= y1; y++)
    {
        for (x = x0; x <= x1; x++)
        {
            int dx = x - cx;
            int dy = y - cy;
            int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;

            if (dy > 0 || d2 > ro2 || d2 < ri2)
                continue;
            lp_blend(dst, stride, width, height, x, y, color, alpha);
        }
    }
}

static void lp_draw_network_icon(uint32_t *dst, uint32_t stride,
                                 uint32_t width, uint32_t height, int cx,
                                 int cy, int r, uint32_t color,
                                 uint32_t alpha)
{
    int thick = r / 5;
    int base = cy + r * 3 / 5;

    if (thick < 2)
        thick = 2;
    lp_disc(dst, stride, width, height, cx, base, thick, color, alpha);
    lp_arc_upper(dst, stride, width, height, cx, base, r * 6 / 10, thick,
                 color, alpha);
    lp_arc_upper(dst, stride, width, height, cx, base, r * 11 / 10, thick,
                 color, alpha);
}

static void lp_draw_access_icon(uint32_t *dst, uint32_t stride,
                                uint32_t width, uint32_t height, int cx,
                                int cy, int r, uint32_t color, uint32_t alpha)
{
    int thick = r / 4;
    int i;

    if (thick < 2)
        thick = 2;
    lp_ring(dst, stride, width, height, cx, cy, r, thick, 0, color, alpha);
    lp_disc(dst, stride, width, height, cx, cy - r * 38 / 100, r / 5,
            color, alpha);
    for (i = cy - r * 10 / 100; i <= cy + r * 42 / 100; i++)
        lp_fill_rect_a(dst, stride, width, height, cx - thick / 2, i,
                       thick, 1, color, alpha);
    lp_fill_rect_a(dst, stride, width, height, cx - r * 55 / 100,
                   cy - r * 10 / 100, r * 110 / 100, thick, color, alpha);
}

static void login_user_rect(cs_login_t *self, int idx, uint32_t *rx,
                            uint32_t *ry, uint32_t *rw, uint32_t *rh)
{
    int s = login_scale(self);
    uint32_t width = self->owner->renderer.width;
    uint32_t height = self->owner->renderer.height;
    uint32_t margin = 40u * (uint32_t)s;
    uint32_t gap = 8u * (uint32_t)s;
    uint32_t item_h = 48u * (uint32_t)s;
    uint32_t item_w = 200u * (uint32_t)s;
    uint32_t avail;
    uint32_t total_h;
    int n = self->user_count;
    int i = idx < 0 ? 0 : idx;

    avail = width > 2u * margin ? width - 2u * margin : width;
    if (item_w > avail)
        item_w = avail;
    if (item_w < 96u * (uint32_t)s)
        item_w = 96u * (uint32_t)s;
    if (n <= 0)
        n = 1;
    total_h = (uint32_t)n * item_h + (uint32_t)(n - 1) * gap;
    *rx = margin;
    if (height > margin + total_h)
        *ry = height - margin - total_h +
              (uint32_t)i * (item_h + gap);
    else
        *ry = (uint32_t)i * (item_h + gap);
    *rw = item_w;
    *rh = item_h;
}

static void login_load_users(cs_login_t *self)
{
    FILE *fp;
    char line[512];
    int i;

    self->user_count = 0;
    fp = fopen("/etc/passwd", "r");
    if (fp != NULL)
    {
        while (fgets(line, (int)sizeof(line), fp) != NULL &&
               self->user_count < LOGIN_MAX_USERS)
        {
            char *f[7];
            int n = 1;
            char *p = line;
            unsigned long uid;
            unsigned long gid;
            char *end;
            size_t len;

            len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                line[--len] = '\0';
            if (line[0] == '\0' || line[0] == '#')
                continue;
            f[0] = line;
            for (p = line; *p != '\0'; p++)
            {
                if (*p == ':')
                {
                    if (n >= 7)
                        break;
                    *p = '\0';
                    f[n++] = p + 1;
                }
            }
            if (n != 7)
                continue;
            errno = 0;
            uid = strtoul(f[2], &end, 10);
            if (errno != 0 || end == f[2] || *end != '\0')
                continue;
            errno = 0;
            gid = strtoul(f[3], &end, 10);
            if (errno != 0 || end == f[3] || *end != '\0')
                continue;
            if (!(uid == 0 || (uid >= 1000UL && uid < 65534UL)))
                continue;
            if (strstr(f[6], "nologin") != NULL)
                continue;
            if (f[0][0] == '\0' || strlen(f[0]) >= LOGIN_NAME_MAX)
                continue;
            if (uid >= 0xFFFFFFFFUL || gid >= 0xFFFFFFFFUL)
                continue;
            {
                cs_login_user_t *u = &self->users[self->user_count++];

                memset(u, 0, sizeof(*u));
                strncpy(u->name, f[0], sizeof(u->name) - 1);
                strncpy(u->gecos, f[4], sizeof(u->gecos) - 1);
                {
                    char *comma = strchr(u->gecos, ',');
                    char *amp = strchr(u->gecos, '&');

                    if (comma != NULL)
                        *comma = '\0';
                    if (amp != NULL)
                    {
                        char cap = u->name[0];

                        if (cap >= 'a' && cap <= 'z')
                            cap = (char)(cap - 'a' + 'A');
                        amp[0] = cap;
                    }
                }
                u->uid = (uint32_t)uid;
                u->gid = (uint32_t)gid;
            }
        }
        fclose(fp);
    }
    if (self->user_count == 0)
    {
        cs_login_user_t *u = &self->users[0];

        memset(u, 0, sizeof(*u));
        strcpy(u->name, "root");
        strcpy(u->gecos, "root");
        u->uid = 0;
        u->gid = 0;
        self->user_count = 1;
    }
    i = 0;
    while (i < self->user_count)
    {
        if (strcmp(self->users[i].name, "csos") == 0)
            break;
        i++;
    }
    if (self->selected < 0 || self->selected >= self->user_count)
        self->selected = i < self->user_count ? i : 0;
}

static int login_default_user(cs_login_t *self)
{
    int i;

    for (i = 0; i < self->user_count; i++)
    {
        if (strcmp(self->users[i].name, "csos") == 0)
            return i;
    }
    return 0;
}

static void login_select_index(cs_login_t *self, int idx)
{
    if (self->user_count <= 0)
        return;
    idx %= self->user_count;
    if (idx < 0)
        idx += self->user_count;
    if (idx == self->selected)
        return;
    self->selected = idx;
    self->pw_len = 0;
    self->password[0] = '\0';
    self->message[0] = '\0';
    self->message_kind = 0;
    self->layer_valid = 0;
    self->owner->renderer.dirty = 1;
}

static void login_set_message(cs_login_t *self, int kind, const char *msg)
{
    if (msg == NULL)
        msg = "";
    strncpy(self->message, msg, sizeof(self->message) - 1);
    self->message[sizeof(self->message) - 1] = '\0';
    self->message_kind = kind;
    self->layer_valid = 0;
    self->owner->renderer.dirty = 1;
}

static void login_close_popups(cs_login_t *self)
{
    if (self->owner->startmenu.active(&self->owner->startmenu))
        self->owner->startmenu.close(&self->owner->startmenu);
    menu_close();
    calendar_close();
    ime_cancel_composition();
}

static void login_close_windows(cs_login_t *self)
{
    while (self->owner->desktop.window_head != NULL)
        do_close(self->owner->desktop.window_head);
}

static void login_submit(cs_login_t *self)
{
    int idx;
    cs_login_user_t *u;
    int same_user;

    if (self->user_count <= 0)
        return;
    if (self->pw_len == 0)
    {
        login_set_message(self, 1, comp_tr(STR_LOGIN_EMPTY_PASSWORD));
        return;
    }
    idx = self->selected;
    if (idx < 0 || idx >= self->user_count)
        idx = 0;
    u = &self->users[idx];
    if (userdb_check_login(u->name, self->password) != 0)
    {
        self->pw_len = 0;
        self->password[0] = '\0';
        login_set_message(self, 1, comp_tr(STR_LOGIN_WRONG_PASSWORD));
        log_failure("COMP", "login failed user=%s\n", u->name);
        return;
    }
    same_user = self->has_current && self->current_uid == u->uid;
    if (!self->has_current || !same_user)
        login_close_windows(self);
    self->has_current = 1;
    strncpy(self->current_name, u->name, sizeof(self->current_name) - 1);
    self->current_name[sizeof(self->current_name) - 1] = '\0';
    self->current_uid = u->uid;
    self->current_gid = u->gid;
    self->pw_len = 0;
    self->password[0] = '\0';
    self->message[0] = '\0';
    self->message_kind = 0;
    self->active = 0;
    self->locked = 0;
    self->hover = LOGIN_HOVER_NONE;
    self->layer_valid = 0;
    login_close_popups(self);
    self->owner->renderer.repaint_all_composite(&self->owner->renderer);
    self->owner->renderer.dirty = 1;
    log_success("COMP", "login user=%s uid=%u\n", u->name,
                (unsigned)u->uid);
}

static void login_build_layer(cs_login_t *self)
{
    uint32_t width = self->owner->renderer.width;
    uint32_t height = self->owner->renderer.height;
    uint32_t *dst;
    uint32_t stride;
    login_layout_t l;
    int s;
    int i;
    uint32_t fh;
    size_t need;

    if (width < 16 || height < 16)
        return;
    need = (size_t)width * (size_t)height;
    if (!self->bg_valid || self->bg_w != width || self->bg_h != height)
        login_build_background(self, width, height);
    if (self->bg_px == NULL)
        return;
    if (need > self->layer_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(self->layer_px);
        self->layer_px = np;
        self->layer_cap = need;
    }
    if (self->layer_px == NULL)
        return;
    self->layer_w = width;
    self->layer_h = height;
    dst = self->layer_px;
    stride = width;
    memcpy(dst, self->bg_px, need * sizeof(uint32_t));
    s = login_scale(self);
    fh = COMP_FONT_H * (uint32_t)s;
    login_layout(self, width, height, &l);

    if (self->locked)
    {
        const char *lt = comp_tr(STR_LOGIN_LOCKED);
        uint32_t tw = lp_text_width_scaled(lt, (uint32_t)s);
        uint32_t pw = tw + 34u * (uint32_t)s;
        int px = (int)(l.cx - pw / 2u);
        int py = 36 * s;

        lp_fill_round_a(dst, stride, width, height, px, py, (int)pw,
                        (int)(fh + 16u * (uint32_t)s), 14 * s, 0x00000000u,
                        96u);
        lp_draw_text_scaled(dst, stride, width, height,
                            px + 17 * s, py + 8 * s, lt, 0x00FFFFFFu,
                            (uint32_t)s);
    }

    if (self->user_count > 0)
    {
        cs_login_user_t *u = &self->users[self->selected];
        uint32_t nscale = (uint32_t)s * 2u;
        uint32_t tw;
        int fx;
        int fy;

        login_draw_avatar(dst, stride, width, height, (int)l.avatar_x,
                          (int)l.avatar_y, (int)l.avatar_size, 1);
        tw = lp_text_width_scaled(u->name, nscale);
        lp_draw_text_scaled(dst, stride, width, height,
                            (int)(l.cx > tw / 2u ? l.cx - tw / 2u : 0u),
                            (int)l.name_y, u->name, 0x00F7FAFFu, nscale);

        lp_fill_round_a(dst, stride, width, height, (int)l.field_x,
                        (int)l.field_y, (int)l.field_w, (int)l.field_h,
                        4 * s, 0x00FFFFFFu, 120u);
        lp_fill_round_a(dst, stride, width, height,
                        (int)l.field_x + s, (int)l.field_y + s,
                        (int)l.field_w - 2 * s, (int)l.field_h - 2 * s,
                        3 * s, 0x00132134u, 238u);
        lp_fill_rect_a(dst, stride, width, height,
                       (int)l.field_x + 4 * s,
                       (int)(l.field_y + l.field_h - 2u * (uint32_t)s),
                       (int)l.field_w - 8 * s, 2 * s, 0x0060CDFFu, 235u);

        if (self->pw_len == 0)
        {
            lp_draw_text_scaled(dst, stride, width, height,
                                (int)l.field_x + 13 * s,
                                (int)(l.field_y +
                                      (l.field_h > fh ? (l.field_h - fh) / 2u
                                                      : 0u)),
                                comp_tr(STR_LOGIN_PASSWORD), 0x00A9BCD4u,
                                (uint32_t)s);
        }
        else
        {
            int maxdots = ((int)l.field_w - 28 * s) / (10 * s);
            int show = self->pw_len;
            int k;
            int dot_r = 2 * s;
            int cy = (int)(l.field_y + l.field_h / 2u);

            if (maxdots < 1)
                maxdots = 1;
            if (show > maxdots)
                show = maxdots;
            for (k = 0; k < show; k++)
            {
                lp_disc(dst, stride, width, height,
                        (int)l.field_x + 16 * s + k * 10 * s, cy, dot_r,
                        0x00F7FAFFu, 255u);
            }
            if (self->pw_len <= maxdots)
            {
                int caret_x = (int)l.field_x + 16 * s + show * 10 * s - 1 * s;

                lp_fill_rect_a(dst, stride, width, height, caret_x,
                               cy - 8 * s, 1 * s, 16 * s, 0x00FFFFFFu, 220u);
            }
        }

        if (self->message[0] != '\0')
        {
            uint32_t mc = self->message_kind == 1 ? 0x00FF98A4u
                                                   : 0x00C5D6EAu;
            uint32_t mw = lp_text_width_scaled(self->message,
                                               (uint32_t)s);

            lp_draw_text_scaled(dst, stride, width, height,
                                (int)(l.cx > mw / 2u ? l.cx - mw / 2u : 0u),
                                (int)l.msg_y, self->message, mc,
                                (uint32_t)s);
        }

        {
            uint32_t bc = self->hover == LOGIN_HOVER_BUTTON
                              ? 0x001E84DEu : 0x000067C0u;
            const char *label = comp_tr(STR_LOGIN_SIGNIN);
            uint32_t twl = lp_text_width_scaled(label, (uint32_t)s);

            lp_fill_round(dst, stride, width, height, (int)l.btn_x,
                          (int)l.btn_y, (int)l.btn_w, (int)l.btn_h, 4 * s,
                          bc);
            lp_fill_round_a(dst, stride, width, height, (int)l.btn_x,
                            (int)l.btn_y, (int)l.btn_w, 1, 0, 0x00FFFFFFu,
                            45u);
            lp_draw_text_scaled(
                dst, stride, width, height,
                (int)(l.btn_x + (l.btn_w > twl ? (l.btn_w - twl) / 2u : 0u)),
                (int)(l.btn_y + (l.btn_h > fh ? (l.btn_h - fh) / 2u : 0u)),
                label, 0x00FFFFFFu, (uint32_t)s);
        }
    }

    for (i = 0; i < self->user_count; i++)
    {
        cs_login_user_t *u = &self->users[i];
        uint32_t rx;
        uint32_t ry;
        uint32_t rw;
        uint32_t rh;
        uint32_t av = 32u * (uint32_t)s;
        int selected = (i == self->selected);
        int hover = (self->hover == i);
        uint32_t fg = selected ? 0x00FFFFFFu : 0x00C8D6E8u;

        login_user_rect(self, i, &rx, &ry, &rw, &rh);
        if (selected)
            lp_fill_round_a(dst, stride, width, height, (int)rx, (int)ry,
                            (int)rw, (int)rh, 4 * s, 0x00FFFFFFu, 24u);
        else if (hover)
            lp_fill_round_a(dst, stride, width, height, (int)rx, (int)ry,
                            (int)rw, (int)rh, 4 * s, 0x00FFFFFFu, 12u);
        login_draw_avatar(dst, stride, width, height, (int)rx + 11 * s,
                          (int)ry + (int)((rh > av ? (rh - av) / 2u : 0u)),
                          (int)av, 0);
        lp_draw_text_scaled(dst, stride, width, height,
                            (int)rx + 51 * s,
                            (int)(ry + (rh > fh ? (rh - fh) / 2u : 0u)),
                            u->name, fg, (uint32_t)s);
        if (selected)
            lp_fill_round(dst, stride, width, height, (int)rx + 10 * s,
                          (int)(ry + rh - 3u * (uint32_t)s),
                          (int)rw - 20 * s, 3 * s, 1, 0x0060CDFFu);
    }

    {
        int icon_r = 10 * s;
        int icon_y = (int)height - 40 * s;
        int px = (int)width - 48 * s;
        int nx = px - 48 * s;
        int ax = nx - 48 * s;

        if (px > 20 * s && icon_y > 20 * s)
        {
            lp_draw_access_icon(dst, stride, width, height, ax, icon_y,
                                icon_r, 0x00E8F1FFu, 195u);
            lp_draw_network_icon(dst, stride, width, height, nx, icon_y,
                                 icon_r, 0x00E8F1FFu, 195u);
            lp_draw_power_icon(dst, stride, width, height, px, icon_y,
                               icon_r, 0x00E8F1FFu, 215u);
        }
    }
    self->layer_valid = 1;
}

static void login_draw_overlay(cs_login_t *self, uint32_t *dst,
                               uint32_t stride, uint32_t width,
                               uint32_t height)
{
    uint32_t y;

    if (dst == NULL || !self->active)
        return;
    if (!self->layer_valid || self->layer_px == NULL ||
        self->layer_w != width || self->layer_h != height)
        login_build_layer(self);
    if (!self->layer_valid || self->layer_px == NULL)
        return;
    for (y = 0; y < height && y < self->layer_h; y++)
        memcpy(dst + (unsigned long)y * stride,
               self->layer_px + (unsigned long)y * self->layer_w,
               (size_t)(width < self->layer_w ? width : self->layer_w) *
                   sizeof(uint32_t));
}

static int login_is_active(cs_login_t *self)
{
    return self->active;
}

static int login_hit_target(cs_login_t *self, uint32_t x, uint32_t y)
{
    login_layout_t l;
    int i;

    login_layout(self, self->owner->renderer.width,
                 self->owner->renderer.height, &l);
    for (i = 0; i < self->user_count; i++)
    {
        uint32_t rx;
        uint32_t ry;
        uint32_t rw;
        uint32_t rh;

        login_user_rect(self, i, &rx, &ry, &rw, &rh);
        if (x >= rx && x < rx + rw && y >= ry && y < ry + rh)
            return i;
    }
    if (self->user_count > 0 && x >= l.btn_x && x < l.btn_x + l.btn_w &&
        y >= l.btn_y && y < l.btn_y + l.btn_h)
        return LOGIN_HOVER_BUTTON;
    return LOGIN_HOVER_NONE;
}

static void login_on_click(cs_login_t *self, uint32_t x, uint32_t y)
{
    int target;

    if (!self->active)
        return;
    target = login_hit_target(self, x, y);
    if (target >= 0 && target < LOGIN_HOVER_BUTTON)
    {
        login_select_index(self, target);
        self->hover = target;
        self->layer_valid = 0;
        self->owner->renderer.dirty = 1;
    }
    else if (target == LOGIN_HOVER_BUTTON)
    {
        login_submit(self);
    }
}

static void login_on_motion(cs_login_t *self, uint32_t x, uint32_t y)
{
    int target;

    if (!self->active)
        return;
    target = login_hit_target(self, x, y);
    if (target != self->hover)
    {
        self->hover = target;
        self->layer_valid = 0;
        self->owner->renderer.dirty = 1;
    }
}

static void login_on_key(cs_login_t *self, uint16_t code, int value)
{
    char ch;

    if (!self->active)
        return;
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        if (value == INPUT_KEY_PRESS || value == INPUT_KEY_RELEASE)
        {
            uint16_t bit = code == INPUT_KEY_LEFTSHIFT ? 1 : 2;

            if (value == INPUT_KEY_PRESS)
                self->shift |= bit;
            else
                self->shift &= (int)~bit;
        }
        return;
    }
    if (value != INPUT_KEY_PRESS)
        return;
    if (code == INPUT_KEY_TAB || code == INPUT_KEY_DOWN ||
        code == INPUT_KEY_RIGHT)
    {
        login_select_index(self, self->selected + 1);
        return;
    }
    if (code == INPUT_KEY_UP || code == INPUT_KEY_LEFT)
    {
        login_select_index(self, self->selected - 1);
        return;
    }
    if (code == INPUT_KEY_BACKSPACE)
    {
        if (self->pw_len > 0)
        {
            self->pw_len--;
            self->password[self->pw_len] = '\0';
            self->message[0] = '\0';
            self->message_kind = 0;
            self->layer_valid = 0;
            self->owner->renderer.dirty = 1;
        }
        return;
    }
    if (code == INPUT_KEY_ESC)
    {
        self->pw_len = 0;
        self->password[0] = '\0';
        self->message[0] = '\0';
        self->message_kind = 0;
        self->layer_valid = 0;
        self->owner->renderer.dirty = 1;
        return;
    }
    if (code == INPUT_KEY_ENTER)
    {
        login_submit(self);
        return;
    }
    ch = input_key_to_ascii_shift(code, self->shift != 0);
    if (ch >= 0x20 && ch <= 0x7E && self->pw_len + 1 < LOGIN_PW_MAX)
    {
        self->password[self->pw_len++] = ch;
        self->password[self->pw_len] = '\0';
        self->message[0] = '\0';
        self->message_kind = 0;
        self->layer_valid = 0;
        self->owner->renderer.dirty = 1;
    }
}

static void login_pick_current(cs_login_t *self)
{
    int i;

    if (!self->has_current)
    {
        self->selected = login_default_user(self);
        return;
    }
    for (i = 0; i < self->user_count; i++)
    {
        if (self->users[i].uid == self->current_uid &&
            strcmp(self->users[i].name, self->current_name) == 0)
        {
            self->selected = i;
            return;
        }
    }
    self->selected = login_default_user(self);
}

static void login_begin(cs_login_t *self)
{
    login_load_users(self);
    self->active = 1;
    self->locked = 0;
    self->has_current = 0;
    self->current_name[0] = '\0';
    self->current_uid = 0;
    self->current_gid = 0;
    self->selected = login_default_user(self);
    self->pw_len = 0;
    self->password[0] = '\0';
    self->hover = LOGIN_HOVER_NONE;
    self->shift = 0;
    self->layer_valid = 0;
    login_set_message(self, 0, "");
    log_success("COMP", "login screen ready (%d user(s))\n",
                self->user_count);
}

static void login_lock_screen(cs_login_t *self)
{
    if (self->active)
        return;
    login_load_users(self);
    if (self->selected < 0 || self->selected >= self->user_count)
        self->selected = 0;
    login_pick_current(self);
    self->active = 1;
    self->locked = 1;
    self->pw_len = 0;
    self->password[0] = '\0';
    self->hover = LOGIN_HOVER_NONE;
    self->shift = 0;
    self->layer_valid = 0;
    login_close_popups(self);
    login_set_message(self, 0, "");
    log_success("COMP", "screen locked user=%s\n",
                self->current_name[0] ? self->current_name : "?");
}

static void login_logout(cs_login_t *self)
{
    login_close_popups(self);
    self->active = 1;
    self->locked = 0;
    login_close_windows(self);
    self->has_current = 0;
    self->current_name[0] = '\0';
    self->current_uid = 0;
    self->current_gid = 0;
    login_load_users(self);
    self->selected = login_default_user(self);
    self->pw_len = 0;
    self->password[0] = '\0';
    self->hover = LOGIN_HOVER_NONE;
    self->shift = 0;
    self->layer_valid = 0;
    login_set_message(self, 0, "");
    self->owner->renderer.repaint_all_composite(&self->owner->renderer);
    self->owner->renderer.dirty = 1;
    log_success("COMP", "logout -> login screen\n");
}

void cs_login_init(cs_login_t *self, cs_compositor_t *owner)
{
    if (self == NULL)
        return;
    memset(self, 0, sizeof(*self));
    self->owner = owner;
    self->selected = 0;
    self->hover = LOGIN_HOVER_NONE;
    self->begin = login_begin;
    self->lock_screen = login_lock_screen;
    self->logout = login_logout;
    self->is_active = login_is_active;
    self->on_key = login_on_key;
    self->on_click = login_on_click;
    self->on_motion = login_on_motion;
    self->draw_overlay = login_draw_overlay;
}
