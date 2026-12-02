#include "tfont.h"
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

/* Step 1：TTF 最小解析器。
 * 读整文件进 malloc 缓冲（常驻，供 Step 2 取轮廓），解析
 * offset table → head/maxp/hhea/cmap(format 4)/loca/glyf/hmtx，
 * 建 ASCII 32..126 → gid 映射。任何异常（截断/越界/魔数错）
 * 都只降级：释缓冲、g_tfont_ok 恒 0，全 UI 走点阵。
 * Step 1 不碰渲染：串口打出 upem/glyphs/advance/A 轮廓点数即验收。 */

int g_tfont_ok;

static uint8_t *g_file; /* 常驻文件缓冲 */
static uint32_t g_fsize;
static int g_parsed; /* 解析成功（渲染仍走点阵，直到 Step 3 置 g_tfont_ok） */

typedef struct
{
    uint32_t tag;
    uint32_t off;
    uint32_t len;
} ttab_t;

#define TFONT_MAX_TABS 16

static ttab_t g_tabs[TFONT_MAX_TABS];
static int g_ntabs;

static uint16_t g_upem;
static uint16_t g_nglyphs;
static int g_loca_long; /* indexToLocFormat：0=short(*2)，1=long */
static uint16_t g_nhmtx; /* hhea.numberOfHMetrics */
static int16_t g_asc;   /* hhea ascender（font units，正） */
static int16_t g_desc;  /* hhea descender（font units，负） */
static uint16_t g_ascii_gid[95]; /* 0xFFFF=缺字 */

/* 越界安全的切片：[off, off+len) 须全在文件内，否则 NULL */
static const uint8_t *tf_at(uint32_t off, uint32_t len)
{
    uint64_t end;

    if (g_file == NULL)
        return NULL;
    end = (uint64_t)off + (uint64_t)len;
    if (end > (uint64_t)g_fsize)
        return NULL;
    return g_file + off;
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

static const ttab_t *tf_find(uint32_t tag)
{
    int i;

    for (i = 0; i < g_ntabs; i++)
    {
        if (g_tabs[i].tag == tag)
            return &g_tabs[i];
    }
    return NULL;
}

#define TAG4(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
     ((uint32_t)(c) << 8) | (uint32_t)(d))

/* offset table + 表目录：只收录 Step 1 所需的表 */
static int tf_parse_dir(void)
{
    const uint8_t *hdr;
    uint16_t num_tables;
    uint16_t i;
    static const uint32_t want[] = {
        TAG4('h', 'e', 'a', 'd'), TAG4('m', 'a', 'x', 'p'),
        TAG4('h', 'h', 'e', 'a'), TAG4('c', 'm', 'a', 'p'),
        TAG4('l', 'o', 'c', 'a'), TAG4('g', 'l', 'y', 'f'),
        TAG4('h', 'm', 't', 'x'),
    };
    unsigned long w;

    hdr = tf_at(0, 12);
    if (hdr == NULL)
        return -1;
    {
        uint32_t ver = tf_u32(hdr);

        if (ver != 0x00010000u && ver != 0x74727565u) /* 1.0 / 'true' */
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
            return -1; /* 空表/出界：整个文件不可信 */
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

/* head：unitsPerEm + loca 格式；maxp：字形数；hhea：hmtx 行数 */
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
        return -1; /* 只要 TrueType 轮廓版 */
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

/* cmap format 4 单字符查询（子表内全程切片校验） */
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
    if (seg_count == 0 || seg_count > 256)
        return 0xFFFFu;
    /* 各段数组须全在子表内 */
    if ((uint64_t)14 + (uint64_t)seg_count * 8 > (uint64_t)sublen)
        return 0xFFFFu;
    end_codes = sub + 14;
    start_codes = end_codes + seg_count * 2 + 2; /* 跳 reservedPad */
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
                /* glyphId 指针 = 自身地址 + ro + (ch-start)*2 */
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

/* cmap：优先 Microsoft Unicode BMP (3,1)/(3,0)，再退 Unicode (0,3) */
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
                continue; /* 只要 format 4 */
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
        for (c = 0; c < 95; c++)
            g_ascii_gid[c] = tf_cmap4_lookup(sub, sublen,
                                             (uint16_t)(32 + c));
    }
    return 0;
}

/* loca 取第 gid 个字形在 glyf 内的 [start, end) */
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

/* 字形轮廓点数：simple=末 contour 端点+1；composite 回 -1；空字形 0 */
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
        return 0; /* 空字形（空格类） */
    g = tf_at(s, 10);
    if (g == NULL)
        return -1;
    ncont = (int16_t)tf_u16(g);
    if (ncont < 0)
        return -2; /* composite：Step 2 组分支持 */
    if (ncont == 0 || e - s < 10 + (uint32_t)ncont * 2)
        return -1;
    {
        const uint8_t *ep = tf_at(s + 10, (uint32_t)ncont * 2);

        if (ep == NULL)
            return -1;
        return (int)tf_u16(ep + (ncont - 1) * 2) + 1;
    }
}

/* hmtx advance（font units）：超行数取末行 */
static uint16_t tf_advance(uint16_t gid)
{
    const ttab_t *t = tf_find(TAG4('h', 'm', 't', 'x'));
    const uint8_t *p;
    uint16_t row;

    if (t == NULL || gid == 0xFFFFu)
        return 0;
    row = gid < g_nhmtx ? gid : (uint16_t)(g_nhmtx - 1);
    p = tf_at(t->off + (uint32_t)row * 4, 4);
    if (p == NULL)
        return 0;
    return tf_u16(p);
}

/* ================= Step 2：整数光栅化器 =====================
 * 管线（全整数，无 FPU）：
 *   glyf 轮廓（font units）→ 二次贝塞尔打平成线段 →
 *   4x 子像素位图整数扫描线填充（even-odd）→ 4x4 box 下采样
 *   → 8bpp alpha（8*scale × 16*scale）。
 * 失败只影响单个字形（调用方回退点阵），永不致命。 */

#define TF_SS 4          /* 超采样倍率 */
#define TF_MAX_SCALE 4  /* cache 覆盖 scale 1..4 */
#define TF_MAX_PTS 1024 /* 单字形轮廓点上限 */
#define TF_MAX_SEGS 2048 /* 打平线段上限 */
#define TF_MAX_DEPTH 4  /* composite 递归上限 */
/* 4x 暂存位图：最大 scale4 → 128x256 */
#define TF_SS_W (8 * TF_MAX_SCALE * TF_SS)
#define TF_SS_H (16 * TF_MAX_SCALE * TF_SS)

/* cache：(scale-1, ascii-32) → alpha 位图 8s*16s */
#define TF_CACHE_PITCH (32 * 64) /* scale4 单字形字节数 */
static uint8_t g_cache[TF_MAX_SCALE][95][TF_CACHE_PITCH];
static uint8_t g_cache_ok[TF_MAX_SCALE][95];

/* 工作区（bss，用户栈仅一页） */
static int32_t g_px[TF_MAX_PTS];
static int32_t g_py[TF_MAX_PTS];
static uint8_t g_po[TF_MAX_PTS]; /* on-curve */
static int g_pn;
static int32_t g_sx0[TF_MAX_SEGS];
static int32_t g_sy0[TF_MAX_SEGS];
static int32_t g_sx1[TF_MAX_SEGS];
static int32_t g_sy1[TF_MAX_SEGS];
static int g_sn;
static uint8_t g_ssbuf[TF_SS_W * TF_SS_H];

/* 4x 空间变换参数（单字形 rasterize 时设定） */
static int64_t g_s16;  /* font unit → px，16.16（advance 映射定出） */
static int32_t g_base4; /* 基线 4x 坐标 */
static int32_t g_ox4;   /* x 原点 4x 坐标（恒 0，靠 lsb 自然居左） */

static int32_t tf_x4(int32_t xf)
{
    /* Step 4：truncation → round-half-up（偏置 -1..0 → ±0.5 子像素）。
     * 对 apex 这类单像素特征，截断会系统性左偏，舍入是廉价的对齐。 */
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

/* 二次贝塞尔打平（4x 空间整数运算）：控制点偏离弦超半子像素则二分 */
static int tf_quad(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                   int32_t x2, int32_t y2, int depth)
{
    int32_t dx = x0 - x1 - x1 + x2; /* 2*(mx-x1)，mx=(x0+x2)/2 */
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

/* 单 contour 打平：首尾隐式闭合。
 * 教科书走法：先找 on-curve 起点（全 off 则起点取末首中点），
 * 随后统一循环——on 点连线；off 点看下一：
 * 下一 on → 二次曲线并越过；下一 off → 取中点收曲线、不越过。
 * 旧实现 off 开头直接跳过，连续 off-curve 的中段整段丢失
 * （'(' 这类平滑大曲线几乎全由 off 点构成，中段全空）。 */
static int tf_flatten_contour(int start, int end)
{
    int n = end - start;
    int si;
    int32_t cx;
    int32_t cy;
    int i;

    if (n < 2)
        return -1;
    /* 起点：首个 on 点；全 off 则取 (末,首) 中点为隐式起点 */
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
        /* 全 off：起点取 (末,首) 中点，控制点依次为 p0..pn-1，
         * 每段收于 (ctrl,next) 中点，末段正好回到起点 */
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
                i++; /* 越过已消费的 on 点 */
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

/* 有界切片读取器（glyf 字形记录内游标） */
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

/* simple 字形点数据解析 → 追加进 g_p（经 2x2 矩阵 + 平移变换） */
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
    /* flags（含 repeat 展开） */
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
    /* Y 增量 + 矩阵变换落盘 */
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
    /* Y 增量 + 矩阵变换落盘 */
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
                         (int64_t)y * m01) >> 16;
            int64_t Y = ((int64_t)g_px[g_pn + i] * m10 +
                         (int64_t)y * m11) >> 16;

            if (X > 1000000 || X < -1000000 || Y > 1000000 || Y < -1000000)
                return -1;
            g_px[g_pn + i] = (int32_t)X + tx;
            g_py[g_pn + i] = (int32_t)Y + ty;
        }
    }
    /* contour 边界回填调用方 */
    g_pn += total;
    return total;
}

/* 字形提取（含 composite 递归）：成功回轮廓数，<0 失败 */
static int tf_extract(uint16_t gid, int depth, int64_t m00, int64_t m01,
                      int64_t m10, int64_t m11, int32_t tx, int32_t ty,
                      int *cont_offs, int *ncont_out);

/* composite 分量 */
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
        if (flags & 0x0001) /* ARG_1_AND_2_ARE_WORDS */
        {
            uint16_t a1;
            uint16_t a2;

            if (tf_cur_u16(c, &a1) != 0 || tf_cur_u16(c, &a2) != 0)
                return -1;
            if (flags & 0x0002) /* ARGS_ARE_XY_VALUES */
            {
                ax = (int16_t)a1;
                ay = (int16_t)a2;
            }
            else
                return -1; /* 点序号匹配暂不支持 */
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
        if (flags & 0x0008) /* WE_HAVE_A_SCALE */
        {
            uint16_t s;

            if (tf_cur_u16(c, &s) != 0)
                return -1;
            m00 = m11 = ((int64_t)(int16_t)s) << 2; /* 2.14→16.16 */
        }
        else if (flags & 0x0040) /* X_AND_Y_SCALE */
        {
            uint16_t sx;
            uint16_t sy;

            if (tf_cur_u16(c, &sx) != 0 || tf_cur_u16(c, &sy) != 0)
                return -1;
            m00 = ((int64_t)(int16_t)sx) << 2;
            m11 = ((int64_t)(int16_t)sy) << 2;
        }
        else if (flags & 0x0080) /* TWO_BY_TWO */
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
            /* 父矩阵 × 分量矩阵（16.16），偏移叠加 */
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
        more = flags & 0x0020; /* MORE_COMPONENTS */
        if (!more)
        {
            if (flags & 0x0100) /* WE_HAVE_INSTRUCTIONS：跳过 */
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
        return 0; /* 空字形 */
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
        c.pos += nins; /* hint 指令：光栅化不需要 */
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
        /* contour 起点 = 提取前点数 + 各 end 累加 */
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

/* 整字形打平：contour 逐个闭合 */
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

/* 向下整除（dy>0）：C 截断偏零，负数补一 */
static int32_t tf_floordiv(int32_t num, int32_t dy)
{
    int32_t q = num / dy;
    int32_t r = num % dy;

    if (r < 0)
        q--;
    return q;
}

/* even-odd 扫描线填充（4x 位图，裁剪到位图内） */
static void tf_scanline(int w4, int h4)
{
    int y;
    static int32_t xs[TF_MAX_SEGS];

    for (y = 0; y < h4; y++)
    {
        int n = 0;
        int i;
        int k;

        for (i = 0; i < g_sn; i++)
        {
            int32_t y0 = g_sy0[i];
            int32_t y1 = g_sy1[i];
            int32_t x0;
            int32_t x1;
            int32_t dy;

            if (y0 == y1)
                continue;
            if (y0 > y1)
            {
                x0 = g_sx1[i];
                y0 = g_sy1[i];
                x1 = g_sx0[i];
                y1 = g_sy0[i];
            }
            else
            {
                x0 = g_sx0[i];
                x1 = g_sx1[i];
            }
            if (y < y0 || y >= y1)
                continue;
            dy = y1 - y0;
            xs[n++] = x0 + tf_floordiv((y - y0) * (x1 - x0), dy);
        }
        /* 插入排序（每行交点少） */
        for (k = 1; k < n; k++)
        {
            int32_t v = xs[k];
            int j = k - 1;

            while (j >= 0 && xs[j] > v)
            {
                xs[j + 1] = xs[j];
                j--;
            }
            xs[j + 1] = v;
        }
        for (k = 0; k + 1 < n; k += 2)
        {
            int32_t x0 = xs[k];
            int32_t x1 = xs[k + 1];
            int32_t x;

            if (x0 < 0)
                x0 = 0;
            if (x1 > w4)
                x1 = w4;
            for (x = x0; x < x1; x++)
                g_ssbuf[(unsigned long)y * (unsigned long)TF_SS_W +
                        (unsigned long)x] = 1;
        }
    }
}

/* 4x4 box 下采样 → 8bpp alpha */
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

/* 单字形光栅化：gid → scale 下的 8s*16s alpha；0 成功 */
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
    /* advance 精确映射到格宽：8s px */
    s16 = ((int64_t)(8 * scale) << 16) / (int64_t)adv;
    /* 基线：em 盒在格内垂直居中 */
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
    if (ncont == 0)
    {
        /* 空字形（空格）：全零 alpha */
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

/* 对外：(ascii, scale) → alpha 位图；失败回 NULL（调用方用点阵） */
const uint8_t *tfont_glyph_alpha(char c, uint32_t scale)
{
    unsigned char u = (unsigned char)c;
    uint16_t gid;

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

/* 整文件读入 malloc（分段读，管道式 read 也能收完） */
static int tf_load_file(long fd, long size)
{
    uint8_t *buf;
    long off = 0;

    if (size <= 0 || (uint64_t)size > TFONT_MAX_BYTES)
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
    g_fsize = 0;
    g_ntabs = 0;
    g_parsed = 0;
}

void tfont_init(void)
{
    long fd;
    long size;
    int pts_a;
    uint16_t gid_a;
    uint16_t adv_a;

    g_tfont_ok = 0; /* Step 3 之前恒 0：渲染仍走点阵 */
    g_parsed = 0;
    fd = open(TFONT_PATH, O_RDONLY);
    if (fd < 0)
    {
        log_failure("FONT", "%s missing (open rc=%ld), bitmap fallback\n",
                    TFONT_PATH, fd);
        return;
    }
    size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || size > (long)TFONT_MAX_BYTES)
    {
        log_failure("FONT", "%s bad size %ld, bitmap fallback\n",
                    TFONT_PATH, size);
        close((int)fd);
        return;
    }
    if (lseek(fd, 0, SEEK_SET) != 0) /* 回绕到文件头再读 */
    {
        log_failure("FONT", "%s rewind failed, bitmap fallback\n",
                    TFONT_PATH);
        close((int)fd);
        return;
    }
    if (tf_load_file(fd, size) != 0)
    {
        log_failure("FONT", "read %s failed, bitmap fallback\n", TFONT_PATH);
        close((int)fd);
        return;
    }
    close((int)fd);
    log_success("FONT", "%s %ld bytes staged\n", TFONT_PATH, size);

    if (tf_parse_dir() != 0 || tf_parse_head_maxp_hhea() != 0 ||
        tf_parse_cmap() != 0)
    {
        log_failure("FONT", "parse failed, bitmap fallback\n");
        tf_unload();
        return;
    }
    gid_a = g_ascii_gid['A' - 32];
    pts_a = tf_glyph_npoints(gid_a);
    adv_a = tf_advance(gid_a);
    if (gid_a == 0xFFFFu)
    {
        log_failure("FONT", "no 'A' glyph, bitmap fallback\n");
        tf_unload();
        return;
    }
    g_parsed = 1;
    log_success("FONT", "upem=%u glyphs=%u adv=%u A: gid=%u pts=%d\n",
                g_upem, g_nglyphs, adv_a, gid_a, pts_a);
    {
        /* Step 4 基线复核：scale1 下 em 盒与基线（与光栅化同公式） */
        int64_t s1 = ((int64_t)8 << 16) / (int64_t)adv_a;
        int32_t em_h = (int32_t)(((int64_t)(g_asc - g_desc) * s1) >> 16);
        int32_t base = (16 - em_h) / 2 +
                       (int32_t)(((int64_t)g_asc * s1) >> 16);

        log_success("FONT", "metrics asc=%d desc=%d em_h=%d base=%d\n",
                    g_asc, g_desc, em_h, base);
    }
    /* 开机自检：试光栅一个 'A'（静默，失败回退点阵）。
     * ASCII art 验收已通过（Step 2/4 记录），常驻输出只是刷屏。 */
    if (tfont_glyph_alpha('A', 1) == NULL)
    {
        log_failure("FONT", "raster self-test failed, bitmap fallback\n");
        return;
    }
    /* Step 3：光栅化器已验证可用 → 接通矢量渲染。
     * 此后 comp_glyph_clip / buf_glyph 走 alpha 混合；
     * 单个字形失败仍按字形回退点阵（tfont_glyph_alpha 回 NULL）。 */
    g_tfont_ok = 1;
    log_success("FONT", "vector rendering on\n");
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
