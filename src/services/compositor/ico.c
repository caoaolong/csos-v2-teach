#include "ico.h"
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>

#define ICO_MAX_FILE (512u * 1024u)
#define ICO_MAX_SIDE 512u

typedef struct ico_entry
{
    uint32_t w;
    uint32_t h;
    uint32_t off;
    uint32_t bytes;
    uint16_t bpp;
    uint32_t header_size;
    uint32_t xor_off;
    uint32_t xor_size;
    uint32_t and_off;
    uint32_t and_size;
    uint32_t row_stride;
    uint32_t and_stride;
    uint32_t palette_bytes;
    uint8_t topdown;
} ico_entry_t;

static uint16_t ico_rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t ico_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t ico_rds32(const uint8_t *p)
{
    return (int32_t)ico_rd32(p);
}

static long ico_read_file(const char *path, uint8_t **out_buf,
                          unsigned long *out_size)
{
    int fd;
    long size;
    uint8_t *buf;
    unsigned long got = 0;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    size = (long)lseek(fd, 0, SEEK_END);
    if (size <= 0 || (unsigned long)size > ICO_MAX_FILE)
    {
        close(fd);
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        close(fd);
        return -1;
    }
    buf = (uint8_t *)malloc((unsigned long)size);
    if (buf == NULL)
    {
        close(fd);
        return -1;
    }
    while (got < (unsigned long)size)
    {
        long r = read(fd, buf + got, (unsigned long)size - got);

        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return -1;
        }
        if (r == 0)
            break;
        got += (unsigned long)r;
    }
    close(fd);
    if (got != (unsigned long)size)
    {
        free(buf);
        return -1;
    }
    *out_buf = buf;
    *out_size = got;
    return 0;
}

static int ico_probe_entry(const uint8_t *file, uint32_t file_size,
                           uint32_t off, uint32_t bytes, ico_entry_t *e)
{
    uint32_t header_size;
    int32_t width;
    int32_t height_raw;
    uint32_t height;
    uint16_t bpp;
    uint32_t compression;
    uint32_t colors_used;
    uint32_t palette_entries = 0;
    uint32_t palette_bytes = 0;
    uint32_t xor_off;
    uint32_t row_stride;
    uint32_t xor_size;
    uint32_t and_off;
    uint32_t and_stride;

    if (off > file_size || bytes < 40 || (uint64_t)off + 40u > file_size)
        return -1;
    /* PNG 压缩的 ICO 条目暂不支持；优先选择可解码的 BMP/DIB 条目 */
    if (off + 8 <= file_size && file[off] == 0x89 && file[off + 1] == 'P' &&
        file[off + 2] == 'N' && file[off + 3] == 'G')
        return -1;
    header_size = ico_rd32(file + off);
    if (header_size < 40 || header_size > bytes)
        return -1;
    if ((uint64_t)off + header_size > file_size)
        return -1;
    width = ico_rds32(file + off + 4);
    height_raw = ico_rds32(file + off + 8);
    bpp = ico_rd16(file + off + 14);
    compression = ico_rd32(file + off + 16);
    colors_used = ico_rd32(file + off + 32);
    if (width <= 0 || (uint32_t)width > ICO_MAX_SIDE || height_raw == 0)
        return -1;
    height = (uint32_t)(height_raw < 0 ? -height_raw : height_raw) / 2u;
    if (height == 0 || height > ICO_MAX_SIDE)
        return -1;
    if (compression != 0)
        return -1;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)
        return -1;
    if (bpp <= 8)
    {
        palette_entries = colors_used != 0 ? colors_used : (1u << bpp);
        palette_bytes = palette_entries * 4u;
    }
    if (header_size + palette_bytes > bytes)
        return -1;
    xor_off = off + header_size + palette_bytes;
    row_stride = (((uint32_t)width * bpp + 31u) / 32u) * 4u;
    xor_size = row_stride * height;
    and_stride = (((uint32_t)width + 31u) / 32u) * 4u;
    and_off = xor_off + xor_size;
    if ((uint64_t)xor_off + xor_size > file_size)
        return -1;
    if ((uint64_t)and_off + (uint64_t)and_stride * height > file_size)
    {
        and_off = 0;
        and_stride = 0;
    }
    if ((uint64_t)off + bytes > file_size)
        bytes = file_size - off;
    e->w = (uint32_t)width;
    e->h = height;
    e->off = off;
    e->bytes = bytes;
    e->bpp = bpp;
    e->header_size = header_size;
    e->xor_off = xor_off;
    e->xor_size = xor_size;
    e->and_off = and_off;
    e->and_size = and_stride * height;
    e->row_stride = row_stride;
    e->and_stride = and_stride;
    e->palette_bytes = palette_bytes;
    e->topdown = height_raw < 0 ? 1 : 0;
    return 0;
}

static void ico_mask_bit(const uint8_t *file, const ico_entry_t *e,
                         uint32_t x, uint32_t y, int *is_set)
{
    uint32_t row;
    uint32_t off;

    *is_set = 0;
    if (e->and_off == 0 || e->and_stride == 0)
        return;
    row = e->topdown ? y : (e->h - 1u - y);
    off = e->and_off + row * e->and_stride + x / 8u;
    *is_set = (file[off] & (uint8_t)(0x80u >> (x & 7u))) != 0;
}

static int ico_decode_entry(const uint8_t *file, const ico_entry_t *e,
                            uint32_t target_w, uint32_t target_h,
                            uint32_t *out)
{
    uint32_t *src;
    uint32_t x;
    uint32_t y;
    int has_alpha = 0;
    const uint8_t *palette = NULL;
    uint32_t palette_entries = 0;
    uint32_t fit_w;
    uint32_t fit_h;
    uint32_t ox;
    uint32_t oy;
    uint32_t i;

    src = (uint32_t *)malloc((unsigned long)e->w * (unsigned long)e->h * 4u);
    if (src == NULL)
        return -1;
    if (e->bpp <= 8)
    {
        palette = file + e->off + e->header_size;
        palette_entries = e->palette_bytes / 4u;
    }
    for (y = 0; y < e->h; y++)
    {
        uint32_t row = e->topdown ? y : (e->h - 1u - y);
        const uint8_t *rp = file + e->xor_off + row * e->row_stride;

        for (x = 0; x < e->w; x++)
        {
            uint32_t r = 0;
            uint32_t g = 0;
            uint32_t b = 0;
            uint32_t a = 255;
            int masked = 0;

            if (e->bpp == 32)
            {
                const uint8_t *p = rp + x * 4u;

                b = p[0];
                g = p[1];
                r = p[2];
                a = p[3];
                if (a != 0)
                    has_alpha = 1;
            }
            else if (e->bpp == 24)
            {
                const uint8_t *p = rp + x * 3u;

                b = p[0];
                g = p[1];
                r = p[2];
            }
            else
            {
                uint32_t idx;

                if (e->bpp == 8)
                    idx = rp[x];
                else if (e->bpp == 4)
                {
                    uint8_t v = rp[x / 2u];

                    idx = (x & 1u) ? (uint32_t)(v & 0x0Fu)
                                   : (uint32_t)(v >> 4);
                }
                else
                {
                    uint8_t v = rp[x / 8u];

                    idx = (v & (uint8_t)(0x80u >> (x & 7u))) ? 1u : 0u;
                }
                if (palette != NULL && idx < palette_entries)
                {
                    const uint8_t *p = palette + idx * 4u;

                    b = p[0];
                    g = p[1];
                    r = p[2];
                }
            }
            ico_mask_bit(file, e, x, y, &masked);
            if (e->bpp == 32)
            {
                src[(uint32_t)y * e->w + x] =
                    (a << 24) | (r << 16) | (g << 8) | b;
            }
            else if (masked)
            {
                src[(uint32_t)y * e->w + x] = 0;
            }
            else
            {
                src[(uint32_t)y * e->w + x] =
                    (255u << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
    if (e->bpp == 32 && !has_alpha)
    {
        for (y = 0; y < e->h; y++)
        {
            for (x = 0; x < e->w; x++)
            {
                int masked = 0;

                ico_mask_bit(file, e, x, y, &masked);
                if (masked)
                    src[(uint32_t)y * e->w + x] = 0;
                else
                    src[(uint32_t)y * e->w + x] =
                        (src[(uint32_t)y * e->w + x] & 0x00FFFFFFu) |
                        (255u << 24);
            }
        }
    }

    for (i = 0; i < target_w * target_h; i++)
        out[i] = 0;
    if ((uint64_t)e->w * target_h > (uint64_t)e->h * target_w)
    {
        fit_w = target_w;
        fit_h = (uint32_t)(((uint64_t)e->h * target_w) / e->w);
        if (fit_h == 0)
            fit_h = 1;
        if (fit_h > target_h)
            fit_h = target_h;
    }
    else
    {
        fit_h = target_h;
        fit_w = (uint32_t)(((uint64_t)e->w * target_h) / e->h);
        if (fit_w == 0)
            fit_w = 1;
        if (fit_w > target_w)
            fit_w = target_w;
    }
    ox = (target_w - fit_w) / 2u;
    oy = (target_h - fit_h) / 2u;
    for (y = 0; y < fit_h; y++)
    {
        uint32_t sy = (uint32_t)(((uint64_t)y * e->h) / fit_h);

        if (sy >= e->h)
            sy = e->h - 1u;
        for (x = 0; x < fit_w; x++)
        {
            uint32_t sx = (uint32_t)(((uint64_t)x * e->w) / fit_w);

            if (sx >= e->w)
                sx = e->w - 1u;
            out[(oy + y) * target_w + ox + x] = src[sy * e->w + sx];
        }
    }
    free(src);
    return 0;
}

int ico_load_file(const char *path, uint32_t *out, uint32_t target_w,
                  uint32_t target_h)
{
    uint8_t *file = NULL;
    unsigned long file_size = 0;
    uint16_t count;
    short best = -1;
    int best_fits = 0;
    uint32_t best_area = 0;
    ico_entry_t best_entry;
    uint16_t i;

    if (path == NULL || out == NULL || target_w == 0 || target_h == 0)
        return -1;
    if (ico_read_file(path, &file, &file_size) != 0)
        return -1;
    if (file_size < 6 || ico_rd16(file) != 0 || ico_rd16(file + 2) != 1)
    {
        free(file);
        return -1;
    }
    count = ico_rd16(file + 4);
    if (count == 0 || count > 64)
    {
        free(file);
        return -1;
    }
    if (6u + (uint32_t)count * 16u > file_size)
    {
        free(file);
        return -1;
    }
    for (i = 0; i < count; i++)
    {
        const uint8_t *de = file + 6u + (uint32_t)i * 16u;
        uint32_t bytes = ico_rd32(de + 8);
        uint32_t off = ico_rd32(de + 12);
        ico_entry_t e;
        int fits;

        if (ico_probe_entry(file, (uint32_t)file_size, off, bytes, &e) != 0)
            continue;
        fits = (e.w <= target_w && e.h <= target_h) ? 1 : 0;
        if (best < 0 || (fits && !best_fits) ||
            (fits == best_fits && e.w * e.h > best_area))
        {
            best = (short)i;
            best_fits = fits;
            best_area = e.w * e.h;
            best_entry = e;
        }
    }
    if (best < 0)
    {
        free(file);
        return -1;
    }
    {
        int rc = ico_decode_entry(file, &best_entry, target_w, target_h, out);

        free(file);
        return rc;
    }
}
