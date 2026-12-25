#include "comp.h"
#include "tfont.h"
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

int g_tfont_ok;
int g_cjk_ok;

#define TFONT_PATH_MAX 128

static char g_font_path[TFONT_PATH_MAX];
static char g_cjk_path[TFONT_PATH_MAX];

void tfont_set_paths(const char *font, const char *cjk)
{
    g_font_path[0] = '\0';
    g_cjk_path[0] = '\0';
    if (font != NULL)
        strncpy(g_font_path, font, sizeof(g_font_path) - 1);
    if (cjk != NULL)
        strncpy(g_cjk_path, cjk, sizeof(g_cjk_path) - 1);
    g_font_path[sizeof(g_font_path) - 1] = '\0';
    g_cjk_path[sizeof(g_cjk_path) - 1] = '\0';
}

typedef struct
{
    uint32_t tag;
    uint32_t off;
    uint32_t len;
} ttab_t;

#define TFONT_MAX_TABS 16
#define TF_GLYPHBUF_BYTES (64u * 1024u)

/* 双字体面：0=ASCII 主面（Cascadia），1=CJK（Noto） */
typedef struct
{
    uint8_t *file;
    uint32_t fsize;
    int parsed;
    ttab_t tabs[TFONT_MAX_TABS];
    int ntabs;
    uint16_t upem;
    uint16_t nglyphs;
    int loca_long;
    uint16_t nhmtx;
    int16_t asc;
    int16_t desc;
    uint32_t cmap4_off;
    uint32_t cmap4_len;
    uint16_t ascii_gid[95];
    long fd;
    uint8_t *loca;
    uint8_t *hmtx;
    uint8_t *cmap4_buf;
    uint8_t scratch[1024]; /* 元数据等零碎小段的现读缓冲 */
    uint8_t glyph[TF_GLYPHBUF_BYTES];
    uint32_t glyph_off; /* glyph 缓冲当前覆盖的文件偏移与长度 */
    uint32_t glyph_len;
} tface_t;

static tface_t g_face[2] = {{.fd = -1}, {.fd = -1}};
static int g_parsed;
static int g_sel;

#define g_file (g_face[g_sel].file)
#define g_fsize (g_face[g_sel].fsize)
#define g_tabs (g_face[g_sel].tabs)
#define g_ntabs (g_face[g_sel].ntabs)
#define g_upem (g_face[g_sel].upem)
#define g_nglyphs (g_face[g_sel].nglyphs)
#define g_loca_long (g_face[g_sel].loca_long)
#define g_nhmtx (g_face[g_sel].nhmtx)
#define g_asc (g_face[g_sel].asc)
#define g_desc (g_face[g_sel].desc)
#define g_ascii_gid (g_face[g_sel].ascii_gid)

/* 按需面的底层现读：从保持打开的 fd 把 [off, off+len) 读满进 dst */
static int tf_read_at(tface_t *f, uint32_t off, uint8_t *dst, uint32_t len)
{
    uint32_t got = 0;

    if (f == NULL || f->fd < 0)
        return -1;
    if (lseek((int)f->fd, (long)off, SEEK_SET) != (long)off)
        return -1;
    while (got < len)
    {
        long r = read((int)f->fd, dst + got, (unsigned long)(len - got));

        if (r <= 0)
            return -1;
        got += (uint32_t)r;
    }
    return 0;
}

static const uint8_t *tf_at_f(tface_t *f, uint32_t off, uint32_t len)
{
    uint64_t end;

    if (f == NULL)
        return NULL;
    end = (uint64_t)off + (uint64_t)len;
    if (end > (uint64_t)f->fsize)
        return NULL;
    if (f->fd < 0)
    {
        if (f->file == NULL)
            return NULL;
        return f->file + off;
    }
    /* ---- 以下为按需面 ---- */
    if (len == 0)
        return f->scratch;
    /* 1) cmap format4 子表：解析期首次命中时整段读入并驻留，此后直供 */
    if (f->cmap4_len != 0 && off >= f->cmap4_off &&
        end <= (uint64_t)f->cmap4_off + f->cmap4_len)
    {
        if (f->cmap4_buf == NULL)
        {
            f->cmap4_buf = (uint8_t *)malloc(f->cmap4_len);
            if (f->cmap4_buf == NULL)
                return NULL;
            if (tf_read_at(f, f->cmap4_off, f->cmap4_buf,
                           f->cmap4_len) != 0)
            {
                free(f->cmap4_buf);
                f->cmap4_buf = NULL;
                return NULL;
            }
        }
        return f->cmap4_buf + (off - f->cmap4_off);
    }

    {
        int i;

        for (i = 0; i < f->ntabs; i++)
        {
            uint8_t *staged;

            if (f->tabs[i].tag == 0x6c6f6361u) /* 'loca' */
                staged = f->loca;
            else if (f->tabs[i].tag == 0x686d7478u) /* 'hmtx' */
                staged = f->hmtx;
            else
                continue;
            if (off >= f->tabs[i].off &&
                end <= (uint64_t)f->tabs[i].off + f->tabs[i].len)
            {
                if (staged == NULL)
                    return NULL;
                return staged + (off - f->tabs[i].off);
            }
        }
    }

    {
        int i;

        for (i = 0; i < f->ntabs; i++)
        {
            if (f->tabs[i].tag != 0x676c7966u) /* 'glyf' */
                continue;
            if (off >= f->tabs[i].off &&
                end <= (uint64_t)f->tabs[i].off + f->tabs[i].len)
            {
                if (off < f->glyph_off ||
                    end > (uint64_t)f->glyph_off + f->glyph_len)
                {
                    if (len > TF_GLYPHBUF_BYTES)
                        return NULL;
                    if (tf_read_at(f, off, f->glyph, len) != 0)
                        return NULL;
                    f->glyph_off = off;
                    f->glyph_len = len;
                }
                return f->glyph + (off - f->glyph_off);
            }
            break;
        }
    }

    if (len <= sizeof(f->scratch))
    {
        if (tf_read_at(f, off, f->scratch, len) != 0)
            return NULL;
        return f->scratch;
    }

    if (len > 128u * 1024u)
        return NULL;
    free(f->cmap4_buf);
    f->cmap4_buf = (uint8_t *)malloc(len);
    if (f->cmap4_buf == NULL)
        return NULL;
    f->cmap4_off = off;
    f->cmap4_len = len;
    if (tf_read_at(f, off, f->cmap4_buf, len) != 0)
    {
        free(f->cmap4_buf);
        f->cmap4_buf = NULL;
        f->cmap4_len = 0;
        return NULL;
    }
    return f->cmap4_buf;
}

static const uint8_t *tf_at(uint32_t off, uint32_t len)
{
    return tf_at_f(&g_face[g_sel], off, len);
}

static uint16_t tf_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)(p[0] << 8) | p[1]);
}

static uint32_t tf_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static const ttab_t *tf_find_f(tface_t *f, uint32_t tag)
{
    int i;

    if (f == NULL)
        return NULL;
    for (i = 0; i < f->ntabs; i++)
    {
        if (f->tabs[i].tag == tag)
            return &f->tabs[i];
    }
    return NULL;
}

static const ttab_t *tf_find(uint32_t tag)
{
    return tf_find_f(&g_face[g_sel], tag);
}

static int tf_stage_small_tables(tface_t *f)
{
    const ttab_t *t;

    t = tf_find_f(f, 0x6c6f6361u); /* 'loca' */
    if (t == NULL || t->len == 0)
        return -1;
    f->loca = (uint8_t *)malloc(t->len);
    if (f->loca == NULL || tf_read_at(f, t->off, f->loca, t->len) != 0)
        return -1;
    t = tf_find_f(f, 0x686d7478u); /* 'hmtx' */
    if (t == NULL || t->len == 0)
        return -1;
    f->hmtx = (uint8_t *)malloc(t->len);
    if (f->hmtx == NULL || tf_read_at(f, t->off, f->hmtx, t->len) != 0)
        return -1;
    return 0;
}

#define TAG4(a, b, c, d)                             \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
     ((uint32_t)(c) << 8) | (uint32_t)(d))

static int tf_parse_dir(void)
{
    const uint8_t *hdr;
    uint16_t num_tables;
    uint16_t i;
    static const uint32_t want[] = {
        TAG4('h', 'e', 'a', 'd'),
        TAG4('m', 'a', 'x', 'p'),
        TAG4('h', 'h', 'e', 'a'),
        TAG4('c', 'm', 'a', 'p'),
        TAG4('l', 'o', 'c', 'a'),
        TAG4('g', 'l', 'y', 'f'),
        TAG4('h', 'm', 't', 'x'),
    };
    unsigned long w;

    hdr = tf_at(0, 12);
    if (hdr == NULL)
        return -1;
    {
        uint32_t ver = tf_u32(hdr);

        if (ver != 0x00010000u && ver != 0x74727565u)
            return -1;
    }
    num_tables = tf_u16(hdr + 4);
    if (num_tables == 0 || num_tables > 64)
        return -1;
    g_ntabs = 0;
    for (i = 0; i < num_tables; i++)
    {
        const uint8_t *r = tf_at(12 + (uint32_t)i * 16, 16);
        uint32_t tag;
        uint32_t off;
        uint32_t len;
        uint64_t end;

        if (r == NULL)
            return -1;
        tag = tf_u32(r);
        off = tf_u32(r + 8);
        len = tf_u32(r + 12);
        end = (uint64_t)off + (uint64_t)len;
        if (len == 0 || end > (uint64_t)g_fsize)
            return -1;
        for (w = 0; w < sizeof(want) / sizeof(want[0]); w++)
        {
            if (tag == want[w] && g_ntabs < TFONT_MAX_TABS)
            {
                g_tabs[g_ntabs].tag = tag;
                g_tabs[g_ntabs].off = off;
                g_tabs[g_ntabs].len = len;
                g_ntabs++;
                break;
            }
        }
    }
    return 0;
}

static int tf_parse_head_maxp_hhea(void)
{
    const ttab_t *t;
    const uint8_t *p;

    t = tf_find(TAG4('h', 'e', 'a', 'd'));
    if (t == NULL)
        return -1;
    p = tf_at(t->off, 54);
    if (p == NULL)
        return -1;
    if (tf_u32(p + 12) != 0x5F0F3CF5u)
        return -1;
    g_upem = tf_u16(p + 18);
    if (g_upem == 0)
        return -1;
    {
        int16_t f = (int16_t)tf_u16(p + 50);

        if (f != 0 && f != 1)
            return -1;
        g_loca_long = f;
    }

    t = tf_find(TAG4('m', 'a', 'x', 'p'));
    if (t == NULL)
        return -1;
    p = tf_at(t->off, 6);
    if (p == NULL)
        return -1;
    if (tf_u32(p) != 0x00010000u)
        return -1;
    g_nglyphs = tf_u16(p + 4);
    if (g_nglyphs == 0)
        return -1;

    t = tf_find(TAG4('h', 'h', 'e', 'a'));
    if (t == NULL)
        return -1;
    p = tf_at(t->off, 36);
    if (p == NULL)
        return -1;
    g_nhmtx = tf_u16(p + 34);
    if (g_nhmtx == 0)
        return -1;
    g_asc = (int16_t)tf_u16(p + 4);
    g_desc = (int16_t)tf_u16(p + 6);
    if (g_asc <= 0 || g_desc >= 0)
        return -1;
    return 0;
}

static uint16_t tf_cmap4_lookup(const uint8_t *sub, uint32_t sublen,
                                uint16_t ch)
{
    uint16_t seg_count;
    const uint8_t *end_codes;
    const uint8_t *start_codes;
    const uint8_t *deltas;
    const uint8_t *range_offs;
    uint16_t i;

    if (sublen < 14)
        return 0xFFFFu;
    if (tf_u16(sub) != 4)
        return 0xFFFFu;
    seg_count = (uint16_t)(tf_u16(sub + 6) / 2);
    if (seg_count == 0 || seg_count > 4096)
        return 0xFFFFu;
    if ((uint64_t)14 + (uint64_t)seg_count * 8 > (uint64_t)sublen)
        return 0xFFFFu;
    end_codes = sub + 14;
    start_codes = end_codes + seg_count * 2 + 2;
    deltas = start_codes + seg_count * 2;
    range_offs = deltas + seg_count * 2;
    for (i = 0; i < seg_count; i++)
    {
        uint16_t end = tf_u16(end_codes + i * 2);
        uint16_t start = tf_u16(start_codes + i * 2);

        if (ch < start || ch > end)
            continue;
        {
            uint16_t ro = tf_u16(range_offs + i * 2);

            if (ro == 0)
                return (uint16_t)((ch + tf_u16(deltas + i * 2)) & 0xFFFFu);
            {
                uint64_t gpos = (uint64_t)(range_offs + i * 2 - sub) +
                                ro + (uint64_t)(ch - start) * 2;
                const uint8_t *gp;

                if (gpos + 2 > sublen)
                    return 0xFFFFu;
                gp = sub + gpos;
                {
                    uint16_t gid = tf_u16(gp);

                    if (gid == 0)
                        return 0xFFFFu;
                    return (uint16_t)((gid + tf_u16(deltas + i * 2)) &
                                      0xFFFFu);
                }
            }
        }
    }
    return 0xFFFFu;
}

static int tf_parse_cmap(void)
{
    const ttab_t *t = tf_find(TAG4('c', 'm', 'a', 'p'));
    const uint8_t *cmap;
    uint16_t nsubs;
    uint16_t i;
    uint32_t best = 0;
    int best_rank = 99;

    if (t == NULL)
        return -1;
    cmap = tf_at(t->off, 4);
    if (cmap == NULL)
        return -1;
    nsubs = tf_u16(cmap + 2);
    if (nsubs == 0 || nsubs > 32)
        return -1;
    for (i = 0; i < nsubs; i++)
    {
        const uint8_t *r = tf_at(t->off + 4 + (uint32_t)i * 8, 8);
        uint16_t plat;
        uint16_t enc;
        uint32_t suboff;
        int rank = 99;

        if (r == NULL)
            return -1;
        plat = tf_u16(r);
        enc = tf_u16(r + 2);
        suboff = tf_u32(r + 4);
        if (plat == 3 && enc == 1)
            rank = 0;
        else if (plat == 3 && enc == 0)
            rank = 1;
        else if (plat == 0 && enc == 3)
            rank = 2;
        else
            continue;
        if (rank < best_rank)
        {
            const uint8_t *fmt = tf_at(t->off + suboff, 2);

            if (fmt == NULL || tf_u16(fmt) != 4)
                continue;
            best_rank = rank;
            best = suboff;
            if (rank == 0)
                break;
        }
    }
    if (best_rank == 99)
        return -1;
    {
        const uint8_t *sub = tf_at(t->off + best, 6);
        uint32_t sublen;
        int c;

        if (sub == NULL)
            return -1;
        sublen = tf_u16(sub + 2);
        if (sublen < 16 || sublen > t->len)
            return -1;
        sub = tf_at(t->off + best, sublen);
        if (sub == NULL)
            return -1;
        g_face[g_sel].cmap4_off = t->off + best;
        g_face[g_sel].cmap4_len = sublen;
        for (c = 0; c < 95; c++)
            g_ascii_gid[c] = tf_cmap4_lookup(sub, sublen,
                                             (uint16_t)(32 + c));
    }
    return 0;
}

static int tf_glyph_range(uint16_t gid, uint32_t *s_out, uint32_t *e_out)
{
    const ttab_t *tl = tf_find(TAG4('l', 'o', 'c', 'a'));
    const ttab_t *tg = tf_find(TAG4('g', 'l', 'y', 'f'));
    uint32_t l0;
    uint32_t l1;

    if (tl == NULL || tg == NULL || gid >= g_nglyphs)
        return -1;
    if (g_loca_long)
    {
        const uint8_t *p = tf_at(tl->off + (uint32_t)gid * 4, 8);

        if (p == NULL)
            return -1;
        l0 = tf_u32(p);
        l1 = tf_u32(p + 4);
    }
    else
    {
        const uint8_t *p = tf_at(tl->off + (uint32_t)gid * 2, 4);

        if (p == NULL)
            return -1;
        l0 = (uint32_t)tf_u16(p) * 2;
        l1 = (uint32_t)tf_u16(p + 2) * 2;
    }
    if (l0 > l1 || l1 > tg->len)
        return -1;
    *s_out = tg->off + l0;
    *e_out = tg->off + l1;
    return 0;
}

static int tf_glyph_npoints(uint16_t gid)
{
    uint32_t s;
    uint32_t e;
    const uint8_t *g;
    int16_t ncont;

    if (gid == 0xFFFFu || gid >= g_nglyphs)
        return -1;
    if (tf_glyph_range(gid, &s, &e) != 0)
        return -1;
    if (e == s)
        return 0;
    g = tf_at(s, 10);
    if (g == NULL)
        return -1;
    ncont = (int16_t)tf_u16(g);
    if (ncont < 0)
        return -2;
    if (ncont == 0 || e - s < 10 + (uint32_t)ncont * 2)
        return -1;
    {
        const uint8_t *ep = tf_at(s + 10, (uint32_t)ncont * 2);

        if (ep == NULL)
            return -1;
        return (int)tf_u16(ep + (ncont - 1) * 2) + 1;
    }
}

static uint16_t tf_advance_f(tface_t *f, uint16_t gid)
{
    const ttab_t *t;
    const uint8_t *p;
    uint16_t row;

    if (f == NULL || gid == 0xFFFFu)
        return 0;
    t = tf_find_f(f, TAG4('h', 'm', 't', 'x'));
    if (t == NULL)
        return 0;
    row = gid < f->nhmtx ? gid : (uint16_t)(f->nhmtx - 1);
    p = tf_at_f(f, t->off + (uint32_t)row * 4, 4);
    if (p == NULL)
        return 0;
    return tf_u16(p);
}

static uint16_t tf_advance(uint16_t gid)
{
    return tf_advance_f(&g_face[g_sel], gid);
}

#define TF_SS 4
#define TF_MAX_SCALE 4
#define TF_MAX_PTS 1024
#define TF_MAX_SEGS 2048
#define TF_MAX_DEPTH 4
#define TF_SS_W (16 * TF_MAX_SCALE * TF_SS)
#define TF_SS_H (16 * TF_MAX_SCALE * TF_SS)

#define TF_CACHE_PITCH (32 * 64)
static uint8_t g_cache[TF_MAX_SCALE][95][TF_CACHE_PITCH];
static uint8_t g_cache_ok[TF_MAX_SCALE][95];

static int32_t g_px[TF_MAX_PTS];
static int32_t g_py[TF_MAX_PTS];
static uint8_t g_po[TF_MAX_PTS];
static int g_pn;
static int32_t g_sx0[TF_MAX_SEGS];
static int32_t g_sy0[TF_MAX_SEGS];
static int32_t g_sx1[TF_MAX_SEGS];
static int32_t g_sy1[TF_MAX_SEGS];
static int g_sn;
static uint8_t g_ssbuf[TF_SS_W * TF_SS_H];

static int64_t g_s16;
static int32_t g_base4;
static int32_t g_ox4;

static int32_t tf_x4(int32_t xf)
{
    int64_t v = ((int64_t)xf * g_s16 * TF_SS + (int64_t)32768) >> 16;

    if (v > 1000000)
        v = 1000000;
    if (v < -1000000)
        v = -1000000;
    return (int32_t)v + g_ox4;
}

static int32_t tf_y4(int32_t yf)
{
    int64_t v = ((int64_t)yf * g_s16 * TF_SS + (int64_t)32768) >> 16;

    if (v > 1000000)
        v = 1000000;
    if (v < -1000000)
        v = -1000000;
    return g_base4 - (int32_t)v;
}

static int32_t tf_floordiv(int32_t num, int32_t dy);

static int32_t tf_gridfit_x(const int *cont_offs, int ncont, int total_pts,
                            int32_t wpx)
{
    int k;
    int i;
    int32_t best = 0;
    int32_t bestx = 0;
    int32_t xmin = 0;
    int32_t xmax = 0;
    int32_t ymin = 0;
    int32_t ymax = 0;
    int first = 1;
    int32_t base;
    int32_t rem;
    int32_t ox;

    for (k = 0; k < ncont; k++)
    {
        int s = cont_offs[k];
        int e = (k + 1 < ncont) ? cont_offs[k + 1] : total_pts;

        for (i = s; i < e; i++)
        {
            int j = (i + 1 < e) ? i + 1 : s;
            int32_t x4 = ((int64_t)g_px[i] * g_s16 * TF_SS + 32768) >> 16;
            int32_t y4 = ((int64_t)g_py[i] * g_s16 * TF_SS + 32768) >> 16;
            int32_t dx = g_px[i] - g_px[j];
            int32_t dy = g_py[i] - g_py[j];
            int32_t adx = dx < 0 ? -dx : dx;
            int32_t ady = dy < 0 ? -dy : dy;

            if (first)
            {
                xmin = xmax = x4;
                ymin = ymax = y4;
                first = 0;
            }
            if (x4 < xmin)
                xmin = x4;
            if (x4 > xmax)
                xmax = x4;
            if (y4 < ymin)
                ymin = y4;
            if (y4 > ymax)
                ymax = y4;
            if (adx > (ady >> 3))
                continue; /* 只要近竖边 */
            if (ady > best)
            {
                best = ady;
                bestx = x4;
            }
        }
    }
    if (first || best <= 0)
        return 0;
    /* 主竖笔至少占字形高度一半，否则不吸附（避免圆体字被整体平移） */
    if (best * 2 < ymax - ymin)
        return 0;
    base = tf_floordiv(bestx, TF_SS) * TF_SS;
    rem = bestx - base;
    ox = (rem <= TF_SS - rem) ? -rem : TF_SS - rem;
    /* 平移后不能把墨迹推出格子 */
    if (xmin + ox < 0)
        ox = -xmin;
    if (xmax + ox > wpx * TF_SS)
        ox = wpx * TF_SS - xmax;
    return ox;
}

static int tf_seg_push(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    if (g_sn >= TF_MAX_SEGS)
        return -1;
    g_sx0[g_sn] = x0;
    g_sy0[g_sn] = y0;
    g_sx1[g_sn] = x1;
    g_sy1[g_sn] = y1;
    g_sn++;
    return 0;
}

static int tf_quad(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                   int32_t x2, int32_t y2, int depth)
{
    int32_t dx = x0 - x1 - x1 + x2;
    int32_t dy = y0 - y1 - y1 + y2;

    if (dx < 0)
        dx = -dx;
    if (dy < 0)
        dy = -dy;
    if (depth >= 10 || (dx <= 2 && dy <= 2))
        return tf_seg_push(x0, y0, x2, y2);
    {
        int32_t mx01 = (x0 + x1) / 2;
        int32_t my01 = (y0 + y1) / 2;
        int32_t mx12 = (x1 + x2) / 2;
        int32_t my12 = (y1 + y2) / 2;
        int32_t mx = (mx01 + mx12) / 2;
        int32_t my = (my01 + my12) / 2;

        if (tf_quad(x0, y0, mx01, my01, mx, my, depth + 1) != 0)
            return -1;
        return tf_quad(mx, my, mx12, my12, x2, y2, depth + 1);
    }
}

static int tf_flatten_contour(int start, int end)
{
    int n = end - start;
    int si;
    int32_t cx;
    int32_t cy;
    int i;

    if (n < 2)
        return -1;
    si = -1;
    for (i = 0; i < n; i++)
    {
        if (g_po[start + i])
        {
            si = i;
            break;
        }
    }
    if (si < 0)
    {
        int j;
        int ax = g_px[start + n - 1];
        int ay = g_py[start + n - 1];
        int bx = g_px[start];
        int by = g_py[start];

        cx = tf_x4((ax + bx) / 2);
        cy = tf_y4((ay + by) / 2);
        for (j = 0; j < n; j++)
        {
            int cj = start + j;
            int nj = start + (j + 1) % n;
            int32_t mx = (tf_x4(g_px[cj]) + tf_x4(g_px[nj])) / 2;
            int32_t my = (tf_y4(g_py[cj]) + tf_y4(g_py[nj])) / 2;

            if (tf_quad(cx, cy, tf_x4(g_px[cj]), tf_y4(g_py[cj]),
                        mx, my, 0) != 0)
                return -1;
            cx = mx;
            cy = my;
        }
        return 0;
    }
    cx = tf_x4(g_px[start + si]);
    cy = tf_y4(g_py[start + si]);
    for (i = 1; i <= n; i++)
    {
        int idx = start + (si + i) % n;

        if (g_po[idx])
        {
            if (tf_seg_push(cx, cy, tf_x4(g_px[idx]),
                            tf_y4(g_py[idx])) != 0)
                return -1;
            cx = tf_x4(g_px[idx]);
            cy = tf_y4(g_py[idx]);
        }
        else
        {
            int nxt = start + (si + i + 1) % n;

            if (g_po[nxt])
            {
                if (tf_quad(cx, cy, tf_x4(g_px[idx]), tf_y4(g_py[idx]),
                            tf_x4(g_px[nxt]), tf_y4(g_py[nxt]), 0) != 0)
                    return -1;
                cx = tf_x4(g_px[nxt]);
                cy = tf_y4(g_py[nxt]);
                i++;
            }
            else
            {
                int32_t mx =
                    (tf_x4(g_px[idx]) + tf_x4(g_px[nxt])) / 2;
                int32_t my =
                    (tf_y4(g_py[idx]) + tf_y4(g_py[nxt])) / 2;

                if (tf_quad(cx, cy, tf_x4(g_px[idx]), tf_y4(g_py[idx]),
                            mx, my, 0) != 0)
                    return -1;
                cx = mx;
                cy = my;
            }
        }
    }
    return 0;
}

typedef struct
{
    const uint8_t *base;
    uint32_t len;
    uint32_t pos;
} tf_cur_t;

static int tf_cur_read(tf_cur_t *c, uint8_t *out, uint32_t n)
{
    uint32_t i;

    if (c->pos + n > c->len)
        return -1;
    for (i = 0; i < n; i++)
        out[i] = c->base[c->pos + i];
    c->pos += n;
    return 0;
}

static int tf_cur_u16(tf_cur_t *c, uint16_t *out)
{
    uint8_t b[2];

    if (tf_cur_read(c, b, 2) != 0)
        return -1;
    *out = tf_u16(b);
    return 0;
}

static int tf_extract_simple(tf_cur_t *c, int ncont, const uint32_t *ends,
                             int64_t m00, int64_t m01, int64_t m10,
                             int64_t m11, int32_t tx, int32_t ty)
{
    uint8_t flags[TF_MAX_PTS];
    int total;
    int i;
    int32_t x = 0;
    int32_t y = 0;
    int k;

    if (ncont <= 0)
        return -1;
    total = (int)ends[ncont - 1] + 1;
    if (total <= 0 || total > TF_MAX_PTS)
        return -1;
    if (g_pn + total > TF_MAX_PTS)
        return -1;
    for (i = 0; i < total;)
    {
        uint8_t f;
        uint8_t rep = 0;

        if (tf_cur_read(c, &f, 1) != 0)
            return -1;
        flags[i++] = f;
        if (f & 0x08)
        {
            if (tf_cur_read(c, &rep, 1) != 0)
                return -1;
        }
        while (rep-- > 0)
        {
            if (i >= total)
                return -1;
            flags[i++] = f;
        }
    }
    for (i = 0; i < total; i++)
    {
        if (flags[i] & 0x02)
        {
            uint8_t b;

            if (tf_cur_read(c, &b, 1) != 0)
                return -1;
            x += (flags[i] & 0x10) ? (int32_t)b : -(int32_t)b;
        }
        else if ((flags[i] & 0x10) == 0)
        {
            uint16_t v;

            if (tf_cur_u16(c, &v) != 0)
                return -1;
            x += (int16_t)v;
        }
        g_px[g_pn + i] = x;
        g_po[g_pn + i] = (flags[i] & 0x01) ? 1 : 0;
    }
    for (i = 0; i < total; i++)
    {
        if (flags[i] & 0x04)
        {
            uint8_t b;

            if (tf_cur_read(c, &b, 1) != 0)
                return -1;
            y += (flags[i] & 0x20) ? (int32_t)b : -(int32_t)b;
        }
        else if ((flags[i] & 0x20) == 0)
        {
            uint16_t v;

            if (tf_cur_u16(c, &v) != 0)
                return -1;
            y += (int16_t)v;
        }
        {
            int64_t X = ((int64_t)g_px[g_pn + i] * m00 +
                         (int64_t)y * m01) >>
                        16;
            int64_t Y = ((int64_t)g_px[g_pn + i] * m10 +
                         (int64_t)y * m11) >>
                        16;

            if (X > 1000000 || X < -1000000 || Y > 1000000 || Y < -1000000)
                return -1;
            g_px[g_pn + i] = (int32_t)X + tx;
            g_py[g_pn + i] = (int32_t)Y + ty;
        }
    }
    g_pn += total;
    return total;
}

static int tf_extract(uint16_t gid, int depth, int64_t m00, int64_t m01,
                      int64_t m10, int64_t m11, int32_t tx, int32_t ty,
                      int *cont_offs, int *ncont_out);

static int tf_extract_composite(tf_cur_t *c, int depth, int64_t pm00,
                                int64_t pm01, int64_t pm10, int64_t pm11,
                                int32_t ptx, int32_t pty, int *cont_offs,
                                int *ncont_out)
{
    int ncont = 0;

    for (;;)
    {
        uint16_t flags;
        uint16_t gid;
        int32_t ax = 0;
        int32_t ay = 0;
        int64_t m00 = (int64_t)1 << 16;
        int64_t m01 = 0;
        int64_t m10 = 0;
        int64_t m11 = (int64_t)1 << 16;
        int more;

        if (tf_cur_u16(c, &flags) != 0 || tf_cur_u16(c, &gid) != 0)
            return -1;
        if (flags & 0x0001)
        {
            uint16_t a1;
            uint16_t a2;

            if (tf_cur_u16(c, &a1) != 0 || tf_cur_u16(c, &a2) != 0)
                return -1;
            if (flags & 0x0002)
            {
                ax = (int16_t)a1;
                ay = (int16_t)a2;
            }
            else
                return -1;
        }
        else
        {
            uint8_t b1;
            uint8_t b2;

            if (tf_cur_read(c, &b1, 1) != 0 ||
                tf_cur_read(c, &b2, 1) != 0)
                return -1;
            if (flags & 0x0002)
            {
                ax = (int8_t)b1;
                ay = (int8_t)b2;
            }
            else
                return -1;
        }
        if (flags & 0x0008)
        {
            uint16_t s;

            if (tf_cur_u16(c, &s) != 0)
                return -1;
            m00 = m11 = ((int64_t)(int16_t)s) << 2;
        }
        else if (flags & 0x0040)
        {
            uint16_t sx;
            uint16_t sy;

            if (tf_cur_u16(c, &sx) != 0 || tf_cur_u16(c, &sy) != 0)
                return -1;
            m00 = ((int64_t)(int16_t)sx) << 2;
            m11 = ((int64_t)(int16_t)sy) << 2;
        }
        else if (flags & 0x0080)
        {
            uint16_t a;
            uint16_t b;
            uint16_t d;
            uint16_t e;

            if (tf_cur_u16(c, &a) != 0 || tf_cur_u16(c, &b) != 0 ||
                tf_cur_u16(c, &d) != 0 || tf_cur_u16(c, &e) != 0)
                return -1;
            m00 = ((int64_t)(int16_t)a) << 2;
            m01 = ((int64_t)(int16_t)b) << 2;
            m10 = ((int64_t)(int16_t)d) << 2;
            m11 = ((int64_t)(int16_t)e) << 2;
        }
        {
            int64_t n00 = (pm00 * m00 + pm01 * m10) >> 16;
            int64_t n01 = (pm00 * m01 + pm01 * m11) >> 16;
            int64_t n10 = (pm10 * m00 + pm11 * m10) >> 16;
            int64_t n11 = (pm10 * m01 + pm11 * m11) >> 16;
            int32_t ntx = (int32_t)(((pm00 * ax + pm01 * ay) >> 16)) + ptx;
            int32_t nty = (int32_t)(((pm10 * ax + pm11 * ay) >> 16)) + pty;
            int sub_offs[64];
            int sub_n = 0;
            int r = tf_extract(gid, depth + 1, n00, n01, n10, n11,
                               ntx, nty, sub_offs, &sub_n);
            int k;

            if (r < 0)
                return -1;
            for (k = 0; k < sub_n && ncont < 64; k++)
                cont_offs[ncont++] = sub_offs[k];
        }
        more = flags & 0x0020;
        if (!more)
        {
            if (flags & 0x0100)
            {
                uint16_t nins;

                if (tf_cur_u16(c, &nins) != 0)
                    return -1;
                if (nins > c->len || c->pos + nins > c->len)
                    return -1;
                c->pos += nins;
            }
            break;
        }
    }
    *ncont_out = ncont;
    return ncont;
}

static int tf_extract(uint16_t gid, int depth, int64_t m00, int64_t m01,
                      int64_t m10, int64_t m11, int32_t tx, int32_t ty,
                      int *cont_offs, int *ncont_out)
{
    uint32_t s;
    uint32_t e;
    const uint8_t *base;
    tf_cur_t c;
    uint16_t ncont16;
    int ncont;
    uint32_t ends[64];
    int i;

    if (depth > TF_MAX_DEPTH || gid == 0xFFFFu || gid >= g_nglyphs)
        return -1;
    if (tf_glyph_range(gid, &s, &e) != 0)
        return -1;
    if (e == s)
    {
        *ncont_out = 0;
        return 0;
    }
    if (e - s < 10)
        return -1;
    base = tf_at(s, e - s);
    if (base == NULL)
        return -1;
    c.base = base;
    c.len = e - s;
    c.pos = 0;
    {
        uint8_t b[10];

        if (tf_cur_read(&c, b, 10) != 0)
            return -1;
        ncont16 = tf_u16(b);
    }
    ncont = (int16_t)ncont16;
    if (ncont < 0)
        return tf_extract_composite(&c, depth, m00, m01, m10, m11,
                                    tx, ty, cont_offs, ncont_out);
    if (ncont == 0 || ncont > 64)
        return -1;
    for (i = 0; i < ncont; i++)
    {
        uint16_t v;

        if (tf_cur_u16(&c, &v) != 0)
            return -1;
        ends[i] = v;
    }
    {
        uint16_t nins;

        if (tf_cur_u16(&c, &nins) != 0)
            return -1;
        if (c.pos + nins > c.len)
            return -1;
        c.pos += nins;
    }
    {
        int base_pn = g_pn;
        int total;
        int k;

        total = tf_extract_simple(&c, ncont, ends, m00, m01, m10, m11,
                                  tx, ty);
        if (total < 0)
        {
            g_pn = base_pn;
            return -1;
        }
        {
            int acc = 0;

            for (k = 0; k < ncont; k++)
            {
                int cnt = (int)ends[k] + 1 - acc;

                if (cnt <= 0)
                {
                    g_pn = base_pn;
                    return -1;
                }
                cont_offs[k] = base_pn + acc;
                acc += cnt;
            }
        }
        *ncont_out = ncont;
        return ncont;
    }
}

static int tf_flatten_all(const int *cont_offs, int ncont, int total_pts)
{
    int k;

    for (k = 0; k < ncont; k++)
    {
        int start = cont_offs[k];
        int end = (k + 1 < ncont) ? cont_offs[k + 1] : total_pts;

        if (tf_flatten_contour(start, end) != 0)
            return -1;
    }
    return 0;
}

static int32_t tf_floordiv(int32_t num, int32_t dy)
{
    int32_t q = num / dy;
    int32_t r = num % dy;

    if (r < 0)
        q--;
    return q;
}

static void tf_scanline(int w4, int h4)
{
    int y;
    static int32_t xs[TF_MAX_SEGS];
    static int8_t xd[TF_MAX_SEGS];

    for (y = 0; y < h4; y++)
    {
        int n = 0;
        int i;
        int k;
        int wind = 0;

        for (i = 0; i < g_sn; i++)
        {
            int32_t y0 = g_sy0[i];
            int32_t y1 = g_sy1[i];
            int32_t x0;
            int32_t x1;
            int32_t dy;
            int dir;

            if (y0 == y1)
                continue;
            if (y0 > y1)
            {
                x0 = g_sx1[i];
                y0 = g_sy1[i];
                x1 = g_sx0[i];
                y1 = g_sy0[i];
                dir = 1;
            }
            else
            {
                x0 = g_sx0[i];
                x1 = g_sx1[i];
                dir = -1;
            }
            if (y < y0 || y >= y1)
                continue;
            dy = y1 - y0;
            xs[n] = x0 + tf_floordiv((y - y0) * (x1 - x0), dy);
            xd[n] = (int8_t)dir;
            n++;
        }
        for (k = 1; k < n; k++)
        {
            int32_t v = xs[k];
            int8_t dv = xd[k];
            int j = k - 1;

            while (j >= 0 && xs[j] > v)
            {
                xs[j + 1] = xs[j];
                xd[j + 1] = xd[j];
                j--;
            }
            xs[j + 1] = v;
            xd[j + 1] = dv;
        }
        /* TrueType 用非零环绕规则：轮廓可以互相重叠求和，不能按奇偶异或，
         * 否则 T 的横杠与竖笔、r 的臂与竖笔这类重叠区会被"咬掉"一块。 */
        for (k = 0; k < n; k++)
        {
            int32_t x0;
            int32_t x1;
            int32_t x;

            if (wind != 0 && k > 0)
            {
                x0 = xs[k - 1];
                x1 = xs[k];
                if (x0 < 0)
                    x0 = 0;
                if (x1 > w4)
                    x1 = w4;
                for (x = x0; x < x1; x++)
                    g_ssbuf[(unsigned long)y * (unsigned long)TF_SS_W +
                            (unsigned long)x] = 1;
            }
            wind += xd[k];
        }
    }
}

static void tf_downsample(uint8_t *out, int wpx, int hpx)
{
    int oy;
    int ox;

    for (oy = 0; oy < hpx; oy++)
    {
        for (ox = 0; ox < wpx; ox++)
        {
            int sum = 0;
            int sy;
            int sx;

            for (sy = 0; sy < TF_SS; sy++)
            {
                for (sx = 0; sx < TF_SS; sx++)
                {
                    sum += g_ssbuf[(unsigned long)(oy * TF_SS + sy) *
                                       (unsigned long)TF_SS_W +
                                   (unsigned long)(ox * TF_SS + sx)];
                }
            }
            out[(unsigned long)oy * (unsigned long)wpx + (unsigned long)ox] =
                (uint8_t)((sum * 255 + 8) / 16);
        }
    }
}

static int tf_rasterize_glyph(uint16_t gid, uint32_t scale, uint8_t *out)
{
    uint16_t adv;
    int64_t s16;
    int64_t em_h;
    int32_t base_px;
    int32_t top_px;
    int cont_offs[64];
    int ncont = 0;
    int wpx;
    int hpx;
    uint32_t i;

    if (gid == 0xFFFFu || gid >= g_nglyphs || scale < 1 ||
        scale > TF_MAX_SCALE)
        return -1;
    adv = tf_advance(gid);
    if (adv == 0)
        return -1;
    wpx = (int)(8 * scale);
    hpx = (int)(16 * scale);
    s16 = ((int64_t)(8 * scale) << 16) / (int64_t)adv;
    em_h = ((int64_t)(g_asc - g_desc) * s16) >> 16;
    top_px = (int32_t)(((int64_t)hpx - em_h) / 2);
    base_px = top_px + (int32_t)(((int64_t)g_asc * s16) >> 16);
    g_s16 = s16;
    g_base4 = base_px * TF_SS;
    g_ox4 = 0;
    g_pn = 0;
    g_sn = 0;
    if (tf_extract(gid, 0, (int64_t)1 << 16, 0, 0, (int64_t)1 << 16,
                   0, 0, cont_offs, &ncont) < 0)
        return -1;
    g_ox4 = tf_gridfit_x(cont_offs, ncont, g_pn, wpx);
    if (ncont == 0)
    {
        for (i = 0; i < (uint32_t)(wpx * hpx); i++)
            out[i] = 0;
        return 0;
    }
    if (tf_flatten_all(cont_offs, ncont, g_pn) != 0)
        return -1;
    for (i = 0; i < (uint32_t)(TF_SS_W * TF_SS_H); i++)
        g_ssbuf[i] = 0;
    tf_scanline(wpx * TF_SS, hpx * TF_SS);
    tf_downsample(out, wpx, hpx);
    return 0;
}

const uint8_t *tfont_glyph_alpha(char c, uint32_t scale)
{
    unsigned char u = (unsigned char)c;
    uint16_t gid;

    g_sel = 0;
    if (!g_parsed || u < 32 || u > 126 || scale < 1 ||
        scale > TF_MAX_SCALE)
        return NULL;
    if (g_cache_ok[scale - 1][u - 32])
        return g_cache[scale - 1][u - 32];
    gid = g_ascii_gid[u - 32];
    if (gid == 0xFFFFu)
        return NULL;
    if (tf_rasterize_glyph(gid, scale,
                           g_cache[scale - 1][u - 32]) != 0)
        return NULL;
    g_cache_ok[scale - 1][u - 32] = 1;
    return g_cache[scale - 1][u - 32];
}

/* ---- CJK：UTF-8 解码 + 按码点查字形 + LRU ---- */

int tfont_utf8(const uint8_t *p, unsigned long len, uint32_t *cp_out,
               unsigned long *nbytes)
{
    uint8_t b0;
    uint32_t cp;
    unsigned long need;
    unsigned long i;

    if (p == NULL || len == 0 || cp_out == NULL || nbytes == NULL)
        return -1;
    b0 = p[0];
    if (b0 < 0x80)
    {
        *cp_out = b0;
        *nbytes = 1;
        return 0;
    }
    if ((b0 & 0xE0) == 0xC0)
    {
        cp = b0 & 0x1F;
        need = 2;
    }
    else if ((b0 & 0xF0) == 0xE0)
    {
        cp = b0 & 0x0F;
        need = 3;
    }
    else if ((b0 & 0xF8) == 0xF0)
    {
        cp = b0 & 0x07;
        need = 4;
    }
    else
        return -1;
    if (need > len)
        return -1;
    for (i = 1; i < need; i++)
    {
        if ((p[i] & 0xC0) != 0x80)
            return -1;
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    /* 过短编码 / 越界 / 代理区拒绝 */
    if ((need == 2 && cp < 0x80) || (need == 3 && cp < 0x800) ||
        (need == 4 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
        return -1;
    *cp_out = cp;
    *nbytes = need;
    return 0;
}

#define TF_CJK_SLOTS 128
#define TF_CJK_PITCH (64 * 64)

static uint8_t g_cjk_cache[TF_CJK_SLOTS][TF_CJK_PITCH];
static uint32_t g_cjk_cp[TF_CJK_SLOTS];
static uint32_t g_cjk_scale[TF_CJK_SLOTS];
static int g_cjk_cells[TF_CJK_SLOTS];
static int g_cjk_valid[TF_CJK_SLOTS];
static unsigned long g_cjk_tick[TF_CJK_SLOTS];
static unsigned long g_cjk_clock;

static uint16_t tf_cjk_lookup(uint32_t cp)
{
    tface_t *f1 = &g_face[1];
    const uint8_t *sub;

    if (!f1->parsed || f1->cmap4_len == 0 || cp > 0xFFFFu)
        return 0xFFFFu;
    sub = tf_at_f(f1, f1->cmap4_off, f1->cmap4_len);
    if (sub == NULL)
        return 0xFFFFu;
    return tf_cmap4_lookup(sub, f1->cmap4_len, (uint16_t)cp);
}

static int tf_rasterize_cjk(uint16_t gid, uint32_t scale, uint8_t *out,
                            int *cells_out)
{
    tface_t *f0 = &g_face[0];
    tface_t *f1 = &g_face[1];
    uint16_t adv0;
    uint16_t adv1;
    int64_t s16_0;
    int64_t em_px;
    int64_t s16_1;
    int64_t adv_px;
    int64_t cell_px;
    int64_t cells;
    int wpx;
    int hpx;
    int32_t top_px;
    int32_t base_px;
    uint32_t i;
    int cont_offs[64];
    int ncont = 0;
    int saved = g_sel;

    if (gid == 0xFFFFu || gid >= f1->nglyphs || scale < 1 ||
        scale > TF_MAX_SCALE || out == NULL)
    {
        log_failure("FONT", "cjk bad args gid=%u scale=%u\n", gid, scale);
        return -1;
    }
    /* 主面 'A' advance 求像素 em，保证中英同高 */
    adv0 = f0->ascii_gid['A' - 32];
    if (adv0 == 0xFFFFu)
    {
        log_failure("FONT", "cjk no A gid\n");
        return -1;
    }
    {
        const ttab_t *t = tf_find_f(f0, TAG4('h', 'm', 't', 'x'));
        const uint8_t *p;
        uint16_t row;

        if (t == NULL)
            return -1;
        row = adv0 < f0->nhmtx ? adv0 : (uint16_t)(f0->nhmtx - 1);
        p = tf_at_f(f0, t->off + (uint32_t)row * 4, 4);
        if (p == NULL)
            return -1;
        adv0 = tf_u16(p);
    }
    adv1 = tf_advance_f(f1, gid);
    if (adv0 == 0 || adv1 == 0)
    {
        log_failure("FONT", "cjk bad adv %u %u\n", adv0, adv1);
        return -1;
    }
    s16_0 = ((int64_t)(8 * scale) << 16) / (int64_t)adv0;
    em_px = ((int64_t)(f0->asc - f0->desc) * s16_0) >> 16;
    if (em_px <= 0)
    {
        log_failure("FONT", "cjk bad em %d\n", (int)em_px);
        return -1;
    }
    s16_1 = (em_px << 16) / (int64_t)(f1->asc - f1->desc);
    if (s16_1 <= 0)
    {
        log_failure("FONT", "cjk bad s16\n");
        return -1;
    }
    adv_px = ((int64_t)adv1 * s16_1) >> 16;
    cell_px = (int64_t)8 * (int64_t)scale;
    cells = (adv_px + cell_px / 2) / cell_px;
    if (cells < 1)
        cells = 1;
    if (cells > 2)
        cells = 2;
    if (cells_out != NULL)
        *cells_out = (int)cells;
    wpx = (int)(16 * scale);
    hpx = (int)(16 * scale);
    top_px = (int32_t)(((int64_t)hpx - em_px) / 2);
    base_px = top_px + (int32_t)(((int64_t)f1->asc * s16_1) >> 16);
    g_sel = 1;
    g_s16 = s16_1;
    g_base4 = base_px * TF_SS;
    g_ox4 = 0;
    g_pn = 0;
    g_sn = 0;
    if (tf_extract(gid, 0, (int64_t)1 << 16, 0, 0, (int64_t)1 << 16,
                   0, 0, cont_offs, &ncont) < 0)
    {
        log_failure("FONT", "cjk extract failed gid=%u\n", gid);
        g_sel = saved;
        return -1;
    }
    g_sel = saved;
    if (ncont == 0)
    {
        for (i = 0; i < (uint32_t)(wpx * hpx); i++)
            out[i] = 0;
        return 0;
    }
    if (tf_flatten_all(cont_offs, ncont, g_pn) != 0)
    {
        log_failure("FONT", "cjk flatten failed n=%d pn=%d\n", ncont, g_pn);
        return -1;
    }
    for (i = 0; i < (uint32_t)(TF_SS_W * TF_SS_H); i++)
        g_ssbuf[i] = 0;
    tf_scanline(wpx * TF_SS, hpx * TF_SS);
    {
        int oy;
        int ox;

        for (oy = 0; oy < hpx; oy++)
        {
            for (ox = 0; ox < wpx; ox++)
            {
                int sum = 0;
                int sy;
                int sx;

                for (sy = 0; sy < TF_SS; sy++)
                {
                    for (sx = 0; sx < TF_SS; sx++)
                    {
                        sum += g_ssbuf[(unsigned long)(oy * TF_SS + sy) *
                                           (unsigned long)TF_SS_W +
                                       (unsigned long)(ox * TF_SS + sx)];
                    }
                }
                out[(unsigned long)oy * (unsigned long)wpx +
                    (unsigned long)ox] =
                    (uint8_t)((sum * 255 + 8) / 16);
            }
        }
    }
    return 0;
}

const uint8_t *tfont_glyph_cp(uint32_t cp, uint32_t scale, int *cells_out)
{
    uint16_t gid;
    int i;
    int free_i = -1;
    unsigned long oldest = 0xFFFFFFFFu;
    int old_i = -1;

    if (scale < 1 || scale > TF_MAX_SCALE)
        return NULL;
    if (cells_out != NULL)
        *cells_out = 1;
    if (cp < 32)
        cp = '?';
    if (cp <= 0x7Eu)
    {
        const uint8_t *a;

        if (cp > 126)
            cp = '?';
        if (cells_out != NULL)
            *cells_out = 1;
        /* 主面：g_sel 必须为 0 */
        g_sel = 0;
        a = tfont_glyph_alpha((char)cp, scale);
        return a;
    }
    if (!g_cjk_ok)
        return NULL;
    for (i = 0; i < TF_CJK_SLOTS; i++)
    {
        if (g_cjk_valid[i] && g_cjk_cp[i] == cp &&
            g_cjk_scale[i] == scale)
        {
            g_cjk_tick[i] = ++g_cjk_clock;
            if (cells_out != NULL)
                *cells_out = g_cjk_cells[i];
            return g_cjk_cache[i];
        }
        if (!g_cjk_valid[i] && free_i < 0)
            free_i = i;
        if (g_cjk_valid[i] && g_cjk_tick[i] < oldest)
        {
            oldest = g_cjk_tick[i];
            old_i = i;
        }
    }
    gid = tf_cjk_lookup(cp);
    if (gid == 0xFFFFu)
        return NULL;
    i = free_i >= 0 ? free_i : old_i;
    if (i < 0)
        return NULL;
    {
        int cells = 2;

        if (tf_rasterize_cjk(gid, scale, g_cjk_cache[i], &cells) != 0)
            return NULL;
        g_cjk_cp[i] = cp;
        g_cjk_scale[i] = scale;
        g_cjk_cells[i] = cells;
        g_cjk_valid[i] = 1;
        g_cjk_tick[i] = ++g_cjk_clock;
        if (cells_out != NULL)
            *cells_out = cells;
        return g_cjk_cache[i];
    }
}

int tfont_cjk_ok(void)
{
    return g_cjk_ok;
}

static int tf_load_file(long fd, long size)
{
    uint8_t *buf;
    long off = 0;
    uint64_t lim = g_sel == 1 ? TFONT_CJK_MAX_BYTES : TFONT_MAX_BYTES;

    if (size <= 0 || (uint64_t)size > lim)
        return -1;
    buf = (uint8_t *)malloc((unsigned long)size);
    if (buf == NULL)
        return -1;
    while (off < size)
    {
        long r = read((int)fd, buf + off, (unsigned long)(size - off));

        if (r <= 0)
        {
            free(buf);
            return -1;
        }
        off += r;
    }
    g_file = buf;
    g_fsize = (uint32_t)size;
    return 0;
}

static void tf_unload(void)
{
    if (g_file != NULL)
    {
        free(g_file);
        g_file = NULL;
    }
    /* 按需面的驻留小表与保持打开的 fd 一并收尾
     * （驻留面这些恒为 NULL/-1，无副作用） */
    if (g_face[g_sel].loca != NULL)
    {
        free(g_face[g_sel].loca);
        g_face[g_sel].loca = NULL;
    }
    if (g_face[g_sel].hmtx != NULL)
    {
        free(g_face[g_sel].hmtx);
        g_face[g_sel].hmtx = NULL;
    }
    if (g_face[g_sel].cmap4_buf != NULL)
    {
        free(g_face[g_sel].cmap4_buf);
        g_face[g_sel].cmap4_buf = NULL;
    }
    if (g_face[g_sel].fd >= 0)
    {
        close((int)g_face[g_sel].fd);
        g_face[g_sel].fd = -1;
    }
    g_face[g_sel].glyph_off = 0;
    g_face[g_sel].glyph_len = 0;
    g_fsize = 0;
    g_ntabs = 0;
    g_face[g_sel].parsed = 0;
    g_face[g_sel].cmap4_off = 0;
    g_face[g_sel].cmap4_len = 0;
    if (g_sel == 0)
        g_parsed = 0;
}

void tfont_init()
{
    long fd;
    long size;
    int pts_a;
    uint16_t gid_a;
    uint16_t adv_a;

    g_tfont_ok = 0;
    g_parsed = 0;
    g_cjk_ok = 0;
    g_sel = 0;
    if (g_font_path[0] != '/')
    {
        log_failure("FONT", "font path missing, halting\n");
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    fd = open(g_font_path, O_RDONLY);
    if (fd < 0)
    {
        log_failure("FONT", "%s missing (open rc=%ld), halting\n",
                    g_font_path, fd);
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || size > (long)TFONT_MAX_BYTES)
    {
        log_failure("FONT", "%s bad size %ld, halting\n",
                    g_font_path, size);
        close((int)fd);
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        log_failure("FONT", "%s rewind failed, halting\n",
                    g_font_path);
        close((int)fd);
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    if (tf_load_file(fd, size) != 0)
    {
        log_failure("FONT", "read %s failed, halting\n", g_font_path);
        close((int)fd);
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    close((int)fd);
    log_success("FONT", "%s %ld bytes staged\n", g_font_path, size);

    if (tf_parse_dir() != 0 || tf_parse_head_maxp_hhea() != 0 ||
        tf_parse_cmap() != 0)
    {
        log_failure("FONT", "parse failed, halting\n");
        tf_unload();
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    gid_a = g_ascii_gid['A' - 32];
    pts_a = tf_glyph_npoints(gid_a);
    adv_a = tf_advance(gid_a);
    if (gid_a == 0xFFFFu)
    {
        log_failure("FONT", "no 'A' glyph, halting\n");
        tf_unload();
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    g_parsed = 1;
    log_success("FONT", "upem=%u glyphs=%u adv=%u A: gid=%u pts=%d\n",
                g_upem, g_nglyphs, adv_a, gid_a, pts_a);
    {
        int64_t s1 = ((int64_t)8 << 16) / (int64_t)adv_a;
        int32_t em_h = (int32_t)(((int64_t)(g_asc - g_desc) * s1) >> 16);
        int32_t base = (16 - em_h) / 2 +
                       (int32_t)(((int64_t)g_asc * s1) >> 16);

        log_success("FONT", "metrics asc=%d desc=%d em_h=%d base=%d\n",
                    g_asc, g_desc, em_h, base);
    }
    if (tfont_glyph_alpha('A', 1) == NULL)
    {
        log_failure("FONT", "raster self-test failed, halting\n");
        g_compositor.fatal(&g_compositor, "font: vector font unavailable");
    }
    g_tfont_ok = 1;
    g_face[0].parsed = 1;
    log_success("FONT", "vector rendering on\n");
    /* ---- CJK 面：缺失不断 ASCII，只记不可用（中文出现即按政策 halt） ---- */
    g_cjk_ok = 0;
    g_sel = 1;
    if (g_cjk_path[0] != '/')
    {
        log_failure("FONT", "font_cjk path missing, CJK unavailable\n");
        g_sel = 0;
        return;
    }
    fd = open(g_cjk_path, O_RDONLY);
    if (fd < 0)
    {
        log_failure("FONT", "%s missing, CJK unavailable\n",
                    g_cjk_path);
        g_sel = 0;
        return;
    }
    size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || size > (long)TFONT_CJK_MAX_BYTES)
    {
        log_failure("FONT", "%s bad size %ld, CJK unavailable\n",
                    g_cjk_path, size);
        close((int)fd);
        g_sel = 0;
        return;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        log_failure("FONT", "%s rewind failed, CJK unavailable\n",
                    g_cjk_path);
        close((int)fd);
        g_sel = 0;
        return;
    }
    /* 按需面：不再整文件读入（17MB 级整读是启动慢的主因之一）。
     * fd 保持打开并记到面上——这是与驻留面最大的区别，成功路径不 close；
     * 文件大小记入 fsize 供 tf_at_f 做边界检查。此后目录/表头经 scratch
     * 现读解析，loca/hmtx 与 cmap 子表驻留，glyf 字形数据渲染时才现读。 */
    g_face[1].fd = fd;
    g_face[1].fsize = (uint32_t)size;
    if (tf_parse_dir() != 0 || tf_stage_small_tables(&g_face[1]) != 0 ||
        tf_parse_head_maxp_hhea() != 0 || tf_parse_cmap() != 0)
    {
        log_failure("FONT", "CJK parse failed, CJK unavailable\n");
        tf_unload();
        g_sel = 0;
        return;
    }
    log_success("FONT", "%s %ld bytes on-demand (glyphs lazy)\n",
                g_cjk_path, size);
    g_face[1].parsed = 1;
    {
        uint16_t gid_z = tf_cjk_lookup(0x4E2Du);
        uint16_t adv_z;
        int cells_z = 0;

        if (gid_z == 0xFFFFu)
        {
            log_failure("FONT", "no CJK glyph, CJK unavailable\n");
            tf_unload();
            g_sel = 0;
            return;
        }
        adv_z = tf_advance_f(&g_face[1], gid_z);
        log_success("FONT",
                    "cjk upem=%u glyphs=%u adv=%u zhong: gid=%u\n",
                    g_face[1].upem, g_face[1].nglyphs, adv_z, gid_z);
        g_sel = 0;
        g_cjk_ok = 1; /* 先开门，自检失败再关闭 */
        if (tfont_glyph_cp(0x4E2Du, 1, &cells_z) == NULL || cells_z != 2)
        {
            log_failure("FONT",
                        "CJK raster self-test failed, CJK unavailable\n");
            g_cjk_ok = 0;
            g_sel = 1;
            tf_unload();
            g_sel = 0;
            return;
        }
        log_success("FONT", "CJK rendering on (cells=%d)\n", cells_z);
    }
}

int tfont_parsed(void)
{
    return g_parsed;
}

uint16_t tfont_upem(void)
{
    return g_parsed ? g_upem : 0;
}

uint16_t tfont_gid(char c)
{
    unsigned char u = (unsigned char)c;

    if (!g_parsed || u < 32 || u > 126)
        return 0xFFFFu;
    return g_ascii_gid[u - 32];
}

uint16_t tfont_advance(uint16_t gid)
{
    if (!g_parsed)
        return 0;
    return tf_advance(gid);
}
