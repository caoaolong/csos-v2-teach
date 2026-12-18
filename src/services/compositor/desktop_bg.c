#include "desktop_bg.h"
#include "desktop_cfg.h"
#include "jpeg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <system_defs.h>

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

int desktop_bg_init(uint32_t width, uint32_t height)
{
    desktop_cfg_t cfg;
    jpeg_image_t img;
    uint32_t *scaled = NULL;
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
    return 0;
}
