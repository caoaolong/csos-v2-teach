#include "desktop_bg.h"
#include "desktop_cfg.h"
#include "jpeg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <system_defs.h>

#define DESKTOP_CACHE_PATH_MAX 512u

static uint32_t *g_bg_pixels;
static uint32_t g_bg_w;
static uint32_t g_bg_h;

int desktop_bg_ready(void)
{
    return g_bg_pixels != NULL && g_bg_w != 0 && g_bg_h != 0;
}

const uint32_t *desktop_bg_pixels(void)
{
    return desktop_bg_ready() ? g_bg_pixels : NULL;
}

void desktop_bg_free(void)
{
    if (g_bg_pixels != NULL)
        free(g_bg_pixels);
    g_bg_pixels = NULL;
    g_bg_w = 0;
    g_bg_h = 0;
}

static uint32_t blend_channel(uint32_t p00, uint32_t p10,
                              uint32_t p01, uint32_t p11,
                              uint32_t wx, uint32_t wy)
{
    uint32_t top;
    uint32_t bottom;
    uint32_t inv_x = 65535u - wx;
    uint32_t inv_y = 65535u - wy;

    top = (p00 * inv_x + p10 * wx + 32767u) / 65535u;
    bottom = (p01 * inv_x + p11 * wx + 32767u) / 65535u;
    return (top * inv_y + bottom * wy + 32767u) / 65535u;
}

static uint32_t blend_pixel(uint32_t p00, uint32_t p10,
                            uint32_t p01, uint32_t p11,
                            uint32_t wx, uint32_t wy)
{
    uint32_t r;
    uint32_t g;
    uint32_t b;

    if (wx == 0 && wy == 0)
        return p00;
    if (wx == 0 && wy != 0)
    {
        wx = 0;
    }
    r = blend_channel((p00 >> 16) & 0xFFu, (p10 >> 16) & 0xFFu,
                      (p01 >> 16) & 0xFFu, (p11 >> 16) & 0xFFu, wx, wy);
    g = blend_channel((p00 >> 8) & 0xFFu, (p10 >> 8) & 0xFFu,
                      (p01 >> 8) & 0xFFu, (p11 >> 8) & 0xFFu, wx, wy);
    b = blend_channel(p00 & 0xFFu, p10 & 0xFFu,
                      p01 & 0xFFu, p11 & 0xFFu, wx, wy);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static int scale_cover(const jpeg_image_t *src, uint32_t dst_w, uint32_t dst_h,
                       uint32_t **out_pixels)
{
    uint64_t count;
    uint64_t scale16;
    int64_t off_x16;
    int64_t off_y16;
    int64_t max_x16;
    int64_t max_y16;
    uint32_t *out;
    uint32_t y;
    uint32_t x;

    if (src == NULL || src->pixels == NULL || src->width == 0 ||
        src->height == 0 || dst_w == 0 || dst_h == 0)
        return -1;
    count = (uint64_t)dst_w * (uint64_t)dst_h;
    if (count > (uint64_t)(unsigned long)(-1) / sizeof(uint32_t))
        return -1;

    if ((uint64_t)src->width * dst_h >= (uint64_t)src->height * dst_w)
        scale16 = ((uint64_t)src->height << 16) / dst_h;
    else
        scale16 = ((uint64_t)src->width << 16) / dst_w;
    if (scale16 == 0)
        scale16 = 1;

    off_x16 = ((int64_t)src->width << 16) -
              (int64_t)dst_w * (int64_t)scale16;
    off_y16 = ((int64_t)src->height << 16) -
              (int64_t)dst_h * (int64_t)scale16;
    off_x16 /= 2;
    off_y16 /= 2;
    if (off_x16 < 0)
        off_x16 = 0;
    if (off_y16 < 0)
        off_y16 = 0;
    max_x16 = ((int64_t)src->width - 1) << 16;
    max_y16 = ((int64_t)src->height - 1) << 16;

    out = (uint32_t *)malloc((unsigned long)count * sizeof(uint32_t));
    if (out == NULL)
        return -2;

    for (y = 0; y < dst_h; y++)
    {
        int64_t sy = off_y16 + (int64_t)y * (int64_t)scale16 +
                     ((int64_t)scale16 - 65536) / 2;
        uint32_t y0;
        uint32_t y1;
        uint32_t wy;

        if (sy < 0)
            sy = 0;
        if (sy > max_y16)
            sy = max_y16;
        y0 = (uint32_t)(sy >> 16);
        wy = (uint32_t)(sy & 0xFFFF);
        if (y0 + 1 >= src->height)
        {
            y0 = src->height - 1;
            wy = 0;
        }
        y1 = y0 + (wy != 0 ? 1u : 0u);

        for (x = 0; x < dst_w; x++)
        {
            int64_t sx = off_x16 + (int64_t)x * (int64_t)scale16 +
                         ((int64_t)scale16 - 65536) / 2;
            uint32_t x0;
            uint32_t x1;
            uint32_t wx;
            uint32_t p00;
            uint32_t p10;
            uint32_t p01;
            uint32_t p11;

            if (sx < 0)
                sx = 0;
            if (sx > max_x16)
                sx = max_x16;
            x0 = (uint32_t)(sx >> 16);
            wx = (uint32_t)(sx & 0xFFFF);
            if (x0 + 1 >= src->width)
            {
                x0 = src->width - 1;
                wx = 0;
            }
            x1 = x0 + (wx != 0 ? 1u : 0u);

            p00 = src->pixels[(unsigned long)y0 * src->width + x0];
            p10 = src->pixels[(unsigned long)y0 * src->width + x1];
            p01 = src->pixels[(unsigned long)y1 * src->width + x0];
            p11 = src->pixels[(unsigned long)y1 * src->width + x1];
            out[(unsigned long)y * dst_w + x] =
                blend_pixel(p00, p10, p01, p11, wx, wy);
        }
    }
    *out_pixels = out;
    return 0;
}

static int read_cache_file(const char *path, unsigned long bytes,
                           uint32_t **out_pixels)
{
    int fd;
    off_t size;
    uint8_t *buf;
    unsigned long got = 0;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    size = lseek(fd, 0, SEEK_END);
    if (size != (off_t)bytes)
    {
        close(fd);
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        close(fd);
        return -1;
    }
    buf = (uint8_t *)malloc(bytes);
    if (buf == NULL)
    {
        close(fd);
        return -1;
    }
    while (got < bytes)
    {
        ssize_t n = read(fd, buf + got, bytes - got);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return -1;
        }
        if (n == 0)
            break;
        got += (unsigned long)n;
    }
    close(fd);
    if (got != bytes)
    {
        free(buf);
        return -1;
    }
    *out_pixels = (uint32_t *)buf;
    return 0;
}

static int write_cache_file(const char *path, const uint32_t *pixels,
                            unsigned long bytes)
{
    int fd;
    const uint8_t *src = (const uint8_t *)pixels;
    unsigned long done = 0;

    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
    {
        log_failure("DESKTOP", "cache open %s failed errno=%d\n",
                    path, errno);
        return -1;
    }
    while (done < bytes)
    {
        ssize_t n = write(fd, src + done, bytes - done);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            log_failure("DESKTOP", "cache write %s failed at %lu errno=%d\n",
                        path, done, errno);
            close(fd);
            return -1;
        }
        if (n == 0)
        {
            log_failure("DESKTOP", "cache write %s short at %lu\n",
                        path, done);
            close(fd);
            return -1;
        }
        done += (unsigned long)n;
    }
    if (close(fd) != 0)
    {
        log_failure("DESKTOP", "cache close %s failed errno=%d\n",
                    path, errno);
        return -1;
    }
    return 0;
}

int desktop_bg_init(uint32_t width, uint32_t height)
{
    desktop_cfg_t cfg;
    jpeg_image_t img;
    uint32_t *scaled = NULL;
    char cache_path[DESKTOP_CACHE_PATH_MAX];
    uint64_t count;
    unsigned long bytes;
    int path_len;
    int rc;

    desktop_bg_free();
    if (width == 0 || height == 0)
        return -1;
    if (desktop_cfg_load(CSOS_DESKTOP_CFG_PATH, &cfg) != 0)
    {
        log_failure("DESKTOP", "load %s failed\n", CSOS_DESKTOP_CFG_PATH);
        return -1;
    }
    if (cfg.background_mode == DESKTOP_BG_MODE_NONE ||
        cfg.background[0] == '\0')
    {
        log_success("DESKTOP", "no background configured\n");
        return 0;
    }
    count = (uint64_t)width * (uint64_t)height;
    if (count > (uint64_t)(unsigned long)(-1) / sizeof(uint32_t))
        return -1;
    bytes = (unsigned long)count * sizeof(uint32_t);
    path_len = snprintf(cache_path, sizeof(cache_path), "%s.%ux%u.p",
                        cfg.background, width, height);
    if (path_len <= 0 || (unsigned long)path_len >= sizeof(cache_path))
    {
        log_failure("DESKTOP", "cache path too long\n");
        return -1;
    }

    /* 同目录缓存：<原图>.<宽>x<高>.p，内容为满屏 0xAARRGGBB 像素原始数据 */
    if (read_cache_file(cache_path, bytes, &scaled) == 0)
    {
        g_bg_pixels = scaled;
        g_bg_w = width;
        g_bg_h = height;
        log_success("DESKTOP", "background cache %s -> %ux%u\n",
                    cache_path, width, height);
        return 0;
    }

    if (jpeg_load_file(cfg.background, &img) != 0)
    {
        log_failure("DESKTOP", "decode %s failed: %s\n",
                    cfg.background, jpeg_last_error());
        return -1;
    }
    if (cfg.background_mode == DESKTOP_BG_MODE_COVER)
        rc = scale_cover(&img, width, height, &scaled);
    else
        rc = -1;
    if (rc != 0)
    {
        if (rc == -2)
            log_failure("DESKTOP", "out of memory for background\n");
        else
            log_failure("DESKTOP", "unsupported background mode\n");
        jpeg_free(&img);
        return rc == -2 ? -2 : -1;
    }
    jpeg_free(&img);
    g_bg_pixels = scaled;
    g_bg_w = width;
    g_bg_h = height;
    log_success("DESKTOP", "background %s cover -> %ux%u\n",
                cfg.background, width, height);
    if (write_cache_file(cache_path, g_bg_pixels, bytes) == 0)
        log_success("DESKTOP", "background cache written %s\n", cache_path);
    else
        log_failure("DESKTOP", "background cache write failed %s\n",
                    cache_path);
    return 0;
}
