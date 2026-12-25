#include "comp.h"
#include "desk_icon.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <setjmp.h>
#include <jpeglib.h>
#include <sys/stat.h>
#include <system_defs.h>

#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define DESKTOP_CFG_MAX_BYTES 4096u

static int cfg_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static const char *skip_space(const char *p, const char *end)
{
    while (p < end && cfg_is_space(*p))
        p++;
    return p;
}

static const char *trim_end(const char *s, const char *end)
{
    while (end > s && cfg_is_space(end[-1]))
        end--;
    return end;
}

static int key_equals(const char *s, const char *end, const char *name)
{
    unsigned long n = 0;

    while (name[n] != '\0')
        n++;
    return (unsigned long)(end - s) == n && memcmp(s, name, n) == 0;
}

static int parse_background(const char *value, const char *end,
                            cs_desktop_t *self)
{
    char quote;
    const char *path_start;
    const char *path_end;
    const char *p;
    const char *mode_start;
    const char *mode_end;
    unsigned long len;

    p = skip_space(value, end);
    if (p >= end || (*p != '"' && *p != '\''))
        return -1;
    quote = *p++;
    path_start = p;
    while (p < end && *p != quote)
        p++;
    if (p >= end)
        return -1;
    path_end = p++;
    len = (unsigned long)(path_end - path_start);
    if (len == 0 || len >= sizeof(self->background))
        return -1;
    memcpy(self->background, path_start, len);
    self->background[len] = '\0';

    p = skip_space(p, end);
    if (p >= end || *p != ',')
        return -1;
    p = skip_space(p + 1, end);
    mode_start = p;
    while (p < end && !cfg_is_space(*p) && *p != '#')
        p++;
    mode_end = trim_end(mode_start, p);

    if (mode_end - mode_start == 5 &&
        memcmp(mode_start, "cover", 5) == 0)
    {
        self->background_mode = DESKTOP_BG_MODE_COVER;
    }
    else
    {
        self->background_mode = DESKTOP_BG_MODE_NONE;
        return -1;
    }

    p = skip_space(p, end);
    if (p < end && *p != '#')
        return -1;
    return 0;
}

static int desktop_load_config(cs_desktop_t *self, const char *path)
{
    char buf[DESKTOP_CFG_MAX_BYTES + 1];
    int fd;
    unsigned long total = 0;
    const char *p;
    const char *end;
    int rc = 0;

    if (self == NULL || path == NULL)
        return -1;
    self->background[0] = '\0';
    self->background_mode = DESKTOP_BG_MODE_NONE;
    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    while (total < DESKTOP_CFG_MAX_BYTES)
    {
        ssize_t n = read(fd, buf + total,
                         (unsigned long)(DESKTOP_CFG_MAX_BYTES - total));

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        if (n == 0)
            break;
        total += (unsigned long)n;
    }
    close(fd);
    buf[total] = '\0';

    p = buf;
    end = buf + total;
    while (p < end)
    {
        const char *line = p;
        const char *line_end;
        const char *eq;
        const char *key_end;

        while (p < end && *p != '\n')
            p++;
        line_end = p;
        if (p < end && *p == '\n')
            p++;
        if (line_end > line && line_end[-1] == '\r')
            line_end--;

        line = skip_space(line, line_end);
        if (line >= line_end || *line == '#')
            continue;
        eq = line;
        while (eq < line_end && *eq != '=')
            eq++;
        if (eq >= line_end)
            continue;
        key_end = trim_end(line, eq);
        if (!key_equals(line, key_end, "background"))
            continue;
        if (parse_background(eq + 1, line_end, self) != 0)
        {
            rc = -1;
            break;
        }
    }
    return rc;
}

/* ---- ?????libjpeg-turbo? ---- */
#define DESKTOP_CACHE_PATH_MAX 512u
#define JPEG_MAX_FILE_BYTES (64u * 1024u * 1024u)
#define JPEG_MAX_DIM 8192u
#define JPEG_MAX_PIXELS (8192u * 8192u)

typedef struct desktop_jpeg_image
{
    uint32_t width;
    uint32_t height;
    uint32_t *pixels;
} desktop_jpeg_image_t;

typedef struct desktop_jpeg_error
{
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} desktop_jpeg_error_t;

static char g_jpeg_error[JMSG_LENGTH_MAX] = "ok";

static void desktop_jpeg_error_exit(j_common_ptr cinfo)
{
    desktop_jpeg_error_t *err = (desktop_jpeg_error_t *)cinfo->err;

    (*cinfo->err->format_message)(cinfo, g_jpeg_error);
    g_jpeg_error[sizeof(g_jpeg_error) - 1] = '\0';
    longjmp(err->jump, 1);
}

static void desktop_jpeg_output_message(j_common_ptr cinfo)
{
    (void)cinfo;
}

static void desktop_jpeg_free(desktop_jpeg_image_t *img)
{
    if (img == NULL)
        return;
    if (img->pixels != NULL)
        free(img->pixels);
    img->width = 0;
    img->height = 0;
    img->pixels = NULL;
}

static int desktop_jpeg_decode_memory(const uint8_t *data, unsigned long size,
                                      desktop_jpeg_image_t *img)
{
    struct jpeg_decompress_struct cinfo;
    desktop_jpeg_error_t jerr;
    uint32_t *volatile pixels = NULL;
    unsigned char *volatile rowbuf = NULL;
    volatile int created = 0;
    uint32_t width;
    uint32_t height;
    uint64_t count;
    uint32_t y;

    if (img == NULL)
    {
        strcpy(g_jpeg_error, "null image");
        return -1;
    }
    img->width = 0;
    img->height = 0;
    img->pixels = NULL;
    if (data == NULL || size == 0 || size > 0x7fffffffUL)
    {
        strcpy(g_jpeg_error, "bad input");
        return -1;
    }

    memset(&cinfo, 0, sizeof(cinfo));
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = desktop_jpeg_error_exit;
    jerr.pub.output_message = desktop_jpeg_output_message;

    if (setjmp(jerr.jump) != 0)
    {
        if (created)
            jpeg_destroy_decompress(&cinfo);
        free(rowbuf);
        free(pixels);
        if (g_jpeg_error[0] == '\0')
            strcpy(g_jpeg_error, "decode failed");
        return -1;
    }

    jpeg_create_decompress(&cinfo);
    created = 1;
    jpeg_mem_src(&cinfo, (const unsigned char *)data, size);
    (void)jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    (void)jpeg_start_decompress(&cinfo);

    width = (uint32_t)cinfo.output_width;
    height = (uint32_t)cinfo.output_height;
    if (width == 0 || height == 0 || width > JPEG_MAX_DIM ||
        height > JPEG_MAX_DIM)
    {
        strcpy(g_jpeg_error, "bad dimensions");
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }
    count = (uint64_t)width * (uint64_t)height;
    if (count > (uint64_t)JPEG_MAX_PIXELS ||
        count > (uint64_t)(unsigned long)(-1) / sizeof(uint32_t))
    {
        strcpy(g_jpeg_error, "image too large");
        jpeg_destroy_decompress(&cinfo);
        return -1;
    }

    pixels = (uint32_t *)malloc((unsigned long)count * sizeof(uint32_t));
    rowbuf = (unsigned char *)malloc((unsigned long)width * 3u);
    if (pixels == NULL || rowbuf == NULL)
    {
        strcpy(g_jpeg_error, "out of memory");
        jpeg_destroy_decompress(&cinfo);
        free(rowbuf);
        free(pixels);
        return -2;
    }
    for (y = 0; y < height; y++)
    {
        JSAMPROW row = (JSAMPROW)rowbuf;
        uint32_t *dst = pixels + (unsigned long)y * width;
        uint32_t x;

        if (jpeg_read_scanlines(&cinfo, &row, 1) != 1)
        {
            strcpy(g_jpeg_error, "decode failed");
            jpeg_destroy_decompress(&cinfo);
            free(rowbuf);
            free(pixels);
            return -1;
        }
        for (x = 0; x < width; x++)
        {
            uint32_t r = rowbuf[(unsigned long)x * 3u + 0u];
            uint32_t g = rowbuf[(unsigned long)x * 3u + 1u];
            uint32_t b = rowbuf[(unsigned long)x * 3u + 2u];

            dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    (void)jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    free(rowbuf);
    img->width = width;
    img->height = height;
    img->pixels = pixels;
    strcpy(g_jpeg_error, "ok");
    return 0;
}

static int desktop_jpeg_read_file(const char *path, uint8_t **buf_out,
                                  unsigned long *size_out)
{
    int fd;
    off_t size;
    uint8_t *buf;
    unsigned long got = 0;

    if (path == NULL || buf_out == NULL || size_out == NULL)
        return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        strcpy(g_jpeg_error, "open failed");
        return -1;
    }
    size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || (unsigned long)size > JPEG_MAX_FILE_BYTES)
    {
        close(fd);
        strcpy(g_jpeg_error, "bad file size");
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        close(fd);
        strcpy(g_jpeg_error, "seek failed");
        return -1;
    }
    buf = (uint8_t *)malloc((unsigned long)size);
    if (buf == NULL)
    {
        close(fd);
        strcpy(g_jpeg_error, "out of memory");
        return -1;
    }
    while (got < (unsigned long)size)
    {
        ssize_t r = read(fd, buf + got, (unsigned long)size - got);

        if (r < 0)
        {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            strcpy(g_jpeg_error, "read failed");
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
        strcpy(g_jpeg_error, "short read");
        return -1;
    }
    *buf_out = buf;
    *size_out = got;
    return 0;
}

static int desktop_jpeg_load_file(const char *path,
                                  desktop_jpeg_image_t *img)
{
    uint8_t *buf = NULL;
    unsigned long size = 0;
    int rc;

    if (img != NULL)
    {
        img->width = 0;
        img->height = 0;
        img->pixels = NULL;
    }
    if (desktop_jpeg_read_file(path, &buf, &size) != 0)
        return -1;
    rc = desktop_jpeg_decode_memory(buf, size, img);
    free(buf);
    return rc;
}

static int desktop_background_ready(cs_desktop_t *self)
{
    return self != NULL && self->bg_pixels != NULL &&
           self->bg_width != 0 && self->bg_height != 0;
}

static const uint32_t *desktop_background_pixels(cs_desktop_t *self)
{
    return desktop_background_ready(self) ? self->bg_pixels : NULL;
}

static void desktop_background_free(cs_desktop_t *self)
{
    if (self == NULL)
        return;
    if (self->bg_pixels != NULL)
        free(self->bg_pixels);
    self->bg_pixels = NULL;
    self->bg_width = 0;
    self->bg_height = 0;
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

static int scale_cover(const desktop_jpeg_image_t *src, uint32_t dst_w,
                       uint32_t dst_h, uint32_t **out_pixels)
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

static int desktop_background_init(cs_desktop_t *self, uint32_t width, uint32_t height)
{
    desktop_jpeg_image_t img;
    uint32_t *scaled = NULL;
    char cache_path[DESKTOP_CACHE_PATH_MAX];
    uint64_t count;
    unsigned long bytes;
    int path_len;
    int rc;

    if (self == NULL)
        return -1;
    desktop_background_free(self);
    if (width == 0 || height == 0)
        return -1;
    if (desktop_load_config(self, CSOS_DESKTOP_CFG_PATH) != 0)
    {
        log_failure("DESKTOP", "load %s failed\n", CSOS_DESKTOP_CFG_PATH);
        return -1;
    }
    if (self->background_mode == DESKTOP_BG_MODE_NONE ||
        self->background[0] == '\0')
    {
        log_success("DESKTOP", "no background configured\n");
        return 0;
    }
    count = (uint64_t)width * (uint64_t)height;
    if (count > (uint64_t)(unsigned long)(-1) / sizeof(uint32_t))
        return -1;
    bytes = (unsigned long)count * sizeof(uint32_t);
    path_len = snprintf(cache_path, sizeof(cache_path), "%s.%ux%u.p",
                        self->background, width, height);
    if (path_len <= 0 || (unsigned long)path_len >= sizeof(cache_path))
    {
        log_failure("DESKTOP", "cache path too long\n");
        return -1;
    }

    /* 同目录缓存：<原图>.<宽>x<高>.p，内容为满屏 0xAARRGGBB 像素原始数据 */
    if (read_cache_file(cache_path, bytes, &scaled) == 0)
    {
        self->bg_pixels = scaled;
        self->bg_width = width;
        self->bg_height = height;
        log_success("DESKTOP", "background cache %s -> %ux%u\n",
                    cache_path, width, height);
        return 0;
    }

    if (desktop_jpeg_load_file(self->background, &img) != 0)
    {
        log_failure("DESKTOP", "decode %s failed: %s\n",
                    self->background, g_jpeg_error);
        return -1;
    }
    if (self->background_mode == DESKTOP_BG_MODE_COVER)
        rc = scale_cover(&img, width, height, &scaled);
    else
        rc = -1;
    if (rc != 0)
    {
        if (rc == -2)
            log_failure("DESKTOP", "out of memory for background\n");
        else
            log_failure("DESKTOP", "unsupported background mode\n");
        desktop_jpeg_free(&img);
        return rc == -2 ? -2 : -1;
    }
    desktop_jpeg_free(&img);
    self->bg_pixels = scaled;
    self->bg_width = width;
    self->bg_height = height;
    log_success("DESKTOP", "background %s cover -> %ux%u\n",
                self->background, width, height);
    if (write_cache_file(cache_path, self->bg_pixels, bytes) == 0)
        log_success("DESKTOP", "background cache written %s\n", cache_path);
    else
        log_failure("DESKTOP", "background cache write failed %s\n",
                    cache_path);
    return 0;
}

static const cs_desk_icon_style_t g_desk_styles[3] = {
    {.cell_w = 104,
     .cell_h = 88,
     .glyph_w = 80,
     .glyph_h = 60,
     .label_gap = 4,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
    {.cell_w = 88,
     .cell_h = 68,
     .glyph_w = 64,
     .glyph_h = 48,
     .label_gap = 4,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
    {.cell_w = 68,
     .cell_h = 52,
     .glyph_w = 36,
     .glyph_h = 27,
     .label_gap = 2,
     .font_w = COMP_FONT_W,
     .font_h = COMP_FONT_H,
     .origin_x = 16,
     .origin_y = 16,
     .gap_x = 8,
     .gap_y = 8,
     .sel_bg = 0x00305A7Cu,
     .label_fg = 0x00FFFFFFu,
     .label_sel_fg = 0x00FFFFFFu},
};

static int desk_scale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : (int)g_compositor.renderer.scale;
}

static uint32_t desk_work_h(void)
{
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);

    return g_compositor.renderer.height > bh ? g_compositor.renderer.height - bh : g_compositor.renderer.height;
}

static void desk_bounds(cs_desktop_t *self, uint32_t *cell_w, uint32_t *cell_h, uint32_t *step_x,
                        uint32_t *step_y, uint32_t *origin_x,
                        uint32_t *origin_y)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[self->view_size];
    uint32_t s = (uint32_t)desk_scale();

    *cell_w = st->cell_w * s;
    *cell_h = st->cell_h * s;
    *step_x = (st->cell_w + st->gap_x) * s;
    *step_y = (st->cell_h + st->gap_y) * s;
    *origin_x = st->origin_x * s;
    *origin_y = st->origin_y * s;
}

static int32_t clamp_i32(int32_t v, int32_t max)
{
    if (v < 0)
        return 0;
    if (v > max)
        return max;
    return v;
}

static void desk_clamp_item(cs_desktop_t *self, desk_item_t *it)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    int32_t maxx;
    int32_t maxy;

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
    maxx = g_compositor.renderer.width > cw ? (int32_t)(g_compositor.renderer.width - cw) : 0;
    maxy = wh > ch ? (int32_t)(wh - ch) : 0;
    it->x = clamp_i32(it->x, maxx);
    it->y = clamp_i32(it->y, maxy);
}

static void desk_snap_item(cs_desktop_t *self, desk_item_t *it)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    uint32_t rows;
    int32_t maxx;
    int32_t maxy;

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
    maxx = g_compositor.renderer.width > cw ? (int32_t)(g_compositor.renderer.width - cw) : 0;
    maxy = wh > ch ? (int32_t)(wh - ch) : 0;
    rows = sy != 0 ? (wh > oy ? (wh - oy) / sy : 0) : 0;
    if (rows < 1)
        rows = 1;
    if (it->x < (int32_t)ox)
        it->x = (int32_t)ox;
    else
        it->x = (int32_t)ox + ((it->x - (int32_t)ox + (int32_t)sx / 2) /
                               (int32_t)sx) *
                                  (int32_t)sx;
    if (it->y < (int32_t)oy)
        it->y = (int32_t)oy;
    else
        it->y = (int32_t)oy + ((it->y - (int32_t)oy + (int32_t)sy / 2) /
                               (int32_t)sy) *
                                  (int32_t)sy;
    if (it->y >= (int32_t)(oy + rows * sy))
        it->y = (int32_t)(oy + (rows - 1) * sy);
    it->x = clamp_i32(it->x, maxx);
    it->y = clamp_i32(it->y, maxy);
}

static void desk_layout(cs_desktop_t *self, int reset)
{
    uint32_t cw;
    uint32_t ch;
    uint32_t sx;
    uint32_t sy;
    uint32_t ox;
    uint32_t oy;
    uint32_t wh = desk_work_h();
    uint32_t rows;
    int i;

    desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
    rows = sy != 0 ? (wh > oy ? (wh - oy) / sy : 0) : 0;
    if (rows < 1)
        rows = 1;
    for (i = 0; i < self->count; i++)
    {
        if (reset || self->auto_arrange)
        {
            uint32_t col = (uint32_t)i / rows;
            uint32_t row = (uint32_t)i % rows;

            self->items[i].x = (int32_t)(ox + col * sx);
            self->items[i].y = (int32_t)(oy + row * sy);
        }
        desk_clamp_item(self, &self->items[i]);
    }
}

static void desk_clear_selection(cs_desktop_t *self)
{
    memset(self->selected, 0, sizeof(self->selected));
    self->selected_index = -1;
}

static const char *desk_sort_key(const desk_item_t *it)
{
    if (it->kind == DESK_KIND_APP)
    {
        const char *app = desk_item_app(it);

        if (app != NULL)
            return app;
    }
    return it->name;
}

static int desk_name_cmp(const char *a, const char *b)
{
    unsigned char ca;
    unsigned char cb;

    while (*a != '\0' && *b != '\0')
    {
        ca = (unsigned char)*a++;
        cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z')
            ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z')
            cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (*a == '\0' && *b == '\0')
        return 0;
    return *a == '\0' ? -1 : 1;
}

static int desk_kind_rank(const desk_item_t *it)
{
    if (it->kind == DESK_KIND_FOLDER)
        return 0;
    if (it->kind == DESK_KIND_FILE)
        return 1;
    return 2;
}

static int desk_item_less(cs_desktop_t *self, const desk_item_t *a, const desk_item_t *b)
{
    int c;

    if (self->sort_mode == DESK_SORT_SIZE)
    {
        if (a->size != b->size)
            return a->size > b->size;
    }
    else if (self->sort_mode == DESK_SORT_TYPE)
    {
        int ra = desk_kind_rank(a);
        int rb = desk_kind_rank(b);

        if (ra != rb)
            return ra < rb;
    }
    else if (self->sort_mode == DESK_SORT_DATE)
    {
        if (a->mtime != b->mtime)
            return a->mtime > b->mtime;
    }
    c = desk_name_cmp(desk_sort_key(a), desk_sort_key(b));
    return c < 0;
}

static void desk_sort_items(cs_desktop_t *self)
{
    int i;
    int j;

    for (i = 1; i < self->count; i++)
    {
        desk_item_t key = self->items[i];

        j = i - 1;
        while (j >= 0 && desk_item_less(self, &key, &self->items[j]))
        {
            self->items[j + 1] = self->items[j];
            j--;
        }
        self->items[j + 1] = key;
    }
}

static const char *desk_item_ops_app_label(const desk_item_t *self)
{
    if (self == NULL || self->app_icon == NULL)
        return "";
    return comp_tr((int)desk_icon_label_id(self->app_icon));
}

static const char *desk_item_ops_app_name(const desk_item_t *self)
{
    if (self == NULL || self->app_icon == NULL)
        return NULL;
    return desk_icon_app(self->app_icon);
}

static void desk_item_ops_app_open(const desk_item_t *self)
{
    if (self != NULL && self->app_icon != NULL)
        desk_icon_open(self->app_icon);
}

static const char *desk_item_ops_name_label(const desk_item_t *self)
{
    return self != NULL ? self->name : "";
}

static const char *desk_item_ops_no_app(const desk_item_t *self)
{
    (void)self;
    return NULL;
}

static void desk_item_ops_folder_open(const desk_item_t *self)
{
    if (self == NULL)
        return;
    if (g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_EXPLORER, g_compositor.desktop.now_ms))
        return;
    log_success("COMP", "desktop open folder %s\n", self->name);
    g_compositor.ipc.spawn_explorer(&g_compositor.ipc);
}

static void desk_item_ops_file_open(const desk_item_t *self)
{
    if (self == NULL)
        return;
    if (g_compositor.ipc.spawn_busy(&g_compositor.ipc, SPAWN_SLOT_NOTEPAD, g_compositor.desktop.now_ms))
        return;
    log_success("COMP", "desktop open file %s\n", self->name);
    g_compositor.ipc.spawn_notepad(&g_compositor.ipc);
}

static const desk_item_ops_t g_desk_item_app_ops = {
    .label = desk_item_ops_app_label,
    .app = desk_item_ops_app_name,
    .open = desk_item_ops_app_open,
};

static const desk_item_ops_t g_desk_item_folder_ops = {
    .label = desk_item_ops_name_label,
    .app = desk_item_ops_no_app,
    .open = desk_item_ops_folder_open,
};

static const desk_item_ops_t g_desk_item_file_ops = {
    .label = desk_item_ops_name_label,
    .app = desk_item_ops_no_app,
    .open = desk_item_ops_file_open,
};

const char *desk_item_label(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->label == NULL)
        return "";
    return self->ops->label(self);
}

const char *desk_item_app(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->app == NULL)
        return NULL;
    return self->ops->app(self);
}

void desk_item_open(const desk_item_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->open == NULL)
        return;
    self->ops->open(self);
}

static void desk_add_dynamic(cs_desktop_t *self, const char *name, int is_dir, uint64_t size,
                             int64_t mtime)
{
    desk_item_t *it;

    if (self->count >= DESK_MAX_ITEMS || name == NULL || name[0] == '\0')
        return;
    if (name[0] == '.' &&
        (name[1] == '\0' || (name[1] == '.' && name[2] == '\0')))
        return;
    it = &self->items[self->count++];
    memset(it, 0, sizeof(*it));
    it->kind = is_dir ? DESK_KIND_FOLDER : DESK_KIND_FILE;
    it->app_icon = NULL;
    it->ops = is_dir ? &g_desk_item_folder_ops : &g_desk_item_file_ops;
    strncpy(it->name, name, sizeof(it->name) - 1);
    it->size = size;
    it->mtime = mtime;
}

static void desk_load_items(cs_desktop_t *self)
{
    int i;
    DIR *d;
    struct dirent *de;

    self->count = 0;
    for (i = 0; i < desk_icon_count(); i++)
    {
        desk_item_t *it = &self->items[self->count++];
        const cs_desk_icon_t *icon = desk_icon_get(i);

        memset(it, 0, sizeof(*it));
        it->kind = DESK_KIND_APP;
        it->app_icon = icon;
        it->ops = &g_desk_item_app_ops;
    }
    d = opendir(CSOS_DESKTOP_DIR);
    if (d != NULL)
    {
        while ((de = readdir(d)) != NULL)
        {
            char path[256];
            struct stat st;
            unsigned long n = 0;
            unsigned long l = strlen(CSOS_DESKTOP_DIR);

            if (self->count >= DESK_MAX_ITEMS)
                break;
            for (n = 0; n < l && n + 1 < sizeof(path); n++)
                path[n] = CSOS_DESKTOP_DIR[n];
            if (n > 0 && path[n - 1] != '/' && n + 1 < sizeof(path))
                path[n++] = '/';
            {
                unsigned long k = 0;

                while (de->d_name[k] != '\0' && n + 1 < sizeof(path) &&
                       k + 1 < DESK_NAME_MAX)
                {
                    path[n++] = de->d_name[k++];
                }
            }
            path[n] = '\0';
            if (stat(path, &st) != 0)
                continue;
            desk_add_dynamic(self, de->d_name, S_ISDIR(st.st_mode) ? 1 : 0,
                             (uint64_t)st.st_size, (int64_t)st.st_mtime);
        }
        closedir(d);
    }
    desk_sort_items(self);
}

static int desk_find_dynamic(cs_desktop_t *self, const char *name)
{
    int i;

    for (i = 0; i < self->count; i++)
    {
        if (self->items[i].kind != DESK_KIND_APP &&
            strcmp(self->items[i].name, name) == 0)
            return i;
    }
    return -1;
}

static void desktop_reload(cs_desktop_t *self)
{
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
}

static void desktop_refresh(cs_desktop_t *self)
{
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
}

static int desktop_icon_count(cs_desktop_t *self)
{
    return self->show_icons ? self->count : 0;
}

static const cs_desk_icon_style_t *desktop_icon_style(cs_desktop_t *self)
{
    return &g_desk_styles[self->view_size];
}

static void desktop_icon_rect(cs_desktop_t *self, int n, comp_rect_t *r)
{
    const cs_desk_icon_style_t *st = &g_desk_styles[self->view_size];
    uint32_t s = (uint32_t)desk_scale();

    r->x = 0;
    r->y = 0;
    r->w = 0;
    r->h = 0;
    if (!self->show_icons || n < 0 || n >= self->count)
        return;
    r->x = (uint32_t)self->items[n].x;
    r->y = (uint32_t)self->items[n].y;
    r->w = st->cell_w * s;
    r->h = st->cell_h * s;
}

static int desktop_icon_at(cs_desktop_t *self, uint32_t x, uint32_t y)
{
    int n;

    if (!self->show_icons)
        return -1;
    for (n = self->count - 1; n >= 0; n--)
    {
        comp_rect_t r;

        desktop_icon_rect(self, n, &r);
        if (r.w != 0 && r.h != 0 && x >= r.x && x < r.x + r.w && y >= r.y &&
            y < r.y + r.h)
            return n;
    }
    return -1;
}

static int desktop_icons_bbox(cs_desktop_t *self, comp_rect_t *r)
{
    int i;
    int have = 0;
    uint32_t x0 = 0;
    uint32_t y0 = 0;
    uint32_t x1 = 0;
    uint32_t y1 = 0;

    if (!self->show_icons || self->count <= 0)
        return 0;
    for (i = 0; i < self->count; i++)
    {
        comp_rect_t ir;

        desktop_icon_rect(self, i, &ir);
        if (ir.w == 0 || ir.h == 0)
            continue;
        if (!have)
        {
            x0 = ir.x;
            y0 = ir.y;
            x1 = ir.x + ir.w;
            y1 = ir.y + ir.h;
            have = 1;
        }
        else
        {
            if (ir.x < x0)
                x0 = ir.x;
            if (ir.y < y0)
                y0 = ir.y;
            if (ir.x + ir.w > x1)
                x1 = ir.x + ir.w;
            if (ir.y + ir.h > y1)
                y1 = ir.y + ir.h;
        }
    }
    if (!have)
        return 0;
    if (self->renaming && self->rename_idx >= 0 && self->rename_idx < self->count)
    {
        comp_rect_t ir;
        uint32_t pad = (uint32_t)(128 * desk_scale());

        desktop_icon_rect(self, self->rename_idx, &ir);
        if (ir.w != 0)
        {
            if (ir.x > pad)
                x0 = ir.x - pad;
            else
                x0 = 0;
            if (ir.x + ir.w + pad > x1)
                x1 = ir.x + ir.w + pad;
            if (x1 > g_compositor.renderer.width)
                x1 = g_compositor.renderer.width;
            if (ir.y + ir.h + 4u * (uint32_t)desk_scale() > y1)
                y1 = ir.y + ir.h + 4u * (uint32_t)desk_scale();
            if (y1 > g_compositor.renderer.height)
                y1 = g_compositor.renderer.height;
        }
    }
    r->x = x0;
    r->y = y0;
    r->w = x1 - x0;
    r->h = y1 - y0;
    return 1;
}

static int desktop_item_kind(cs_desktop_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return -1;
    return self->items[n].kind;
}

static int desktop_item_is_app(cs_desktop_t *self, int n)
{
    return desktop_item_kind(self, n) == DESK_KIND_APP;
}

static const char *desktop_item_app(cs_desktop_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return NULL;
    return desk_item_app(&self->items[n]);
}

static const char *desktop_item_label(cs_desktop_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return "";
    return desk_item_label(&self->items[n]);
}

static int desktop_selected_count(cs_desktop_t *self)
{
    int i;
    int n = 0;

    if (!self->show_icons)
        return 0;
    for (i = 0; i < self->count; i++)
        n += self->selected[i] ? 1 : 0;
    return n;
}

static bool desktop_is_selected(cs_desktop_t *self, int n)
{
    if (!self->show_icons || n < 0 || n >= self->count)
        return false;
    return self->selected[n] != 0;
}

static void desktop_select_one(cs_desktop_t *self, int n)
{
    desk_clear_selection(self);
    if (!self->show_icons || n < 0 || n >= self->count)
        return;
    self->selected[n] = 1;
    self->selected_index = n;
}

static int desktop_select_band(cs_desktop_t *self, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    int i;
    int count = 0;
    uint32_t t;

    desk_clear_selection(self);
    if (!self->show_icons)
        return 0;
    if (x0 > x1)
    {
        t = x0;
        x0 = x1;
        x1 = t;
    }
    if (y0 > y1)
    {
        t = y0;
        y0 = y1;
        y1 = t;
    }
    for (i = 0; i < self->count; i++)
    {
        comp_rect_t r;

        desktop_icon_rect(self, i, &r);
        if (r.w == 0 || r.h == 0)
            continue;
        if (r.x < x1 && r.x + r.w > x0 && r.y < y1 && r.y + r.h > y0)
        {
            self->selected[i] = 1;
            self->selected_index = i;
            count++;
        }
    }
    return count;
}

static bool desktop_drag_active(cs_desktop_t *self)
{
    return self->dragging != 0;
}

static int desktop_drag_start(cs_desktop_t *self, int anchor, uint32_t mx, uint32_t my)
{
    int i;
    int any = 0;

    if (!self->show_icons || self->auto_arrange || anchor < 0 || anchor >= self->count)
        return 0;
    if (!self->selected[anchor])
        desktop_select_one(self, anchor);
    if (desktop_selected_count(self) <= 0)
        return 0;
    self->dragging = 1;
    self->drag_mx0 = (int32_t)mx;
    self->drag_my0 = (int32_t)my;
    for (i = 0; i < self->count; i++)
    {
        self->drag_x0[i] = self->items[i].x;
        self->drag_y0[i] = self->items[i].y;
        if (self->selected[i])
            any = 1;
    }
    if (!any)
    {
        self->dragging = 0;
        return 0;
    }
    return 1;
}

static int desktop_drag_move(cs_desktop_t *self, uint32_t mx, uint32_t my)
{
    int i;
    int changed = 0;
    int32_t dx;
    int32_t dy;

    if (!self->dragging)
        return 0;
    dx = (int32_t)mx - self->drag_mx0;
    dy = (int32_t)my - self->drag_my0;
    for (i = 0; i < self->count; i++)
    {
        int32_t nx;
        int32_t ny;

        if (!self->selected[i])
            continue;
        nx = self->drag_x0[i] + dx;
        ny = self->drag_y0[i] + dy;
        {
            uint32_t cw;
            uint32_t ch;
            uint32_t sx;
            uint32_t sy;
            uint32_t ox;
            uint32_t oy;
            uint32_t wh = desk_work_h();
            int32_t maxx;
            int32_t maxy;

            desk_bounds(self, &cw, &ch, &sx, &sy, &ox, &oy);
            maxx = g_compositor.renderer.width > cw ? (int32_t)(g_compositor.renderer.width - cw) : 0;
            maxy = wh > ch ? (int32_t)(wh - ch) : 0;
            nx = clamp_i32(nx, maxx);
            ny = clamp_i32(ny, maxy);
        }
        if (nx != self->items[i].x || ny != self->items[i].y)
        {
            self->items[i].x = nx;
            self->items[i].y = ny;
            changed = 1;
        }
    }
    return changed;
}

static void desktop_drag_end(cs_desktop_t *self)
{
    int i;

    if (!self->dragging)
        return;
    self->dragging = 0;
    if (self->align_grid)
    {
        for (i = 0; i < self->count; i++)
        {
            if (self->selected[i])
                desk_snap_item(self, &self->items[i]);
        }
    }
    desk_layout(self, 0);
}

static void desktop_open_item(cs_desktop_t *self, int n)
{
    if (n < 0 || n >= self->count)
        return;
    desk_item_open(&self->items[n]);
}

static int desk_make_path(const char *name, char *out, unsigned long cap)
{
    unsigned long n = 0;
    const char *p = CSOS_DESKTOP_DIR;
    unsigned long l = strlen(p);

    if (l + 1 + strlen(name) + 1 > cap)
        return -1;
    while (n < l)
        out[n++] = *p++;
    if (n == 0 || out[n - 1] != '/')
        out[n++] = '/';
    while (*name != '\0')
        out[n++] = *name++;
    out[n] = '\0';
    return 0;
}

static void desk_unique_name(const char *base, char *out, unsigned long cap)
{
    const char *dot = NULL;
    unsigned long blen = strlen(base);
    unsigned long ext_len = 0;
    const char *i;
    int seq;

    for (i = base; *i != '\0'; i++)
    {
        if (*i == '.')
            dot = i;
    }
    if (dot != NULL)
        ext_len = (unsigned long)strlen(dot);
    for (seq = 1; seq < 1000; seq++)
    {
        char suffix[16];
        unsigned long sn = 0;
        unsigned long pos = 0;
        char path[256];
        struct stat st;
        int v = seq;

        if (seq == 1)
            suffix[sn++] = '\0';
        else
        {
            suffix[sn++] = ' ';
            suffix[sn++] = '(';
            {
                char rev[12];
                int rn = 0;

                while (v > 0)
                {
                    rev[rn++] = (char)('0' + v % 10);
                    v /= 10;
                }
                while (rn > 0)
                    suffix[sn++] = rev[--rn];
            }
            suffix[sn++] = ')';
            suffix[sn++] = '\0';
        }
        {
            unsigned long base_len = blen - ext_len;

            unsigned long k = 0;

            for (pos = 0; pos < base_len && pos + sn < cap; pos++)
                out[pos] = base[pos];
            if (seq != 1)
            {
                while (k + 1 < sn && pos + 1 < cap)
                    out[pos++] = suffix[k++];
            }
            for (k = 0; k < ext_len && pos + 1 < cap; k++)
                out[pos++] = dot[k];
            out[pos] = '\0';
        }
        if (desk_make_path(out, path, sizeof(path)) != 0)
            continue;
        if (stat(path, &st) != 0)
            return;
    }
}

static int desktop_new_item(cs_desktop_t *self, int kind)
{
    const char *base = comp_tr(kind == DESK_KIND_FOLDER ? STR_DEFAULT_FOLDER
                                                        : STR_DEFAULT_TEXTFILE);
    char name[DESK_NAME_MAX];
    char path[256];
    int idx;

    if (kind != DESK_KIND_FOLDER && kind != DESK_KIND_FILE)
        return 0;
    if (mkdir(CSOS_DESKTOP_DIR, 0755) != 0 && errno != EEXIST)
    {
        log_failure("COMP", "desktop mkdir %s failed errno=%d\n",
                    CSOS_DESKTOP_DIR, errno);
        return 0;
    }
    desk_unique_name(base, name, sizeof(name));
    if (desk_make_path(name, path, sizeof(path)) != 0)
        return 0;
    if (kind == DESK_KIND_FOLDER)
    {
        if (mkdir(path, 0755) != 0)
        {
            log_failure("COMP", "desktop new folder failed errno=%d\n", errno);
            return 0;
        }
    }
    else
    {
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

        if (fd < 0)
        {
            log_failure("COMP", "desktop new file failed errno=%d\n", errno);
            return 0;
        }
        close(fd);
    }
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
    idx = desk_find_dynamic(self, name);
    if (idx >= 0)
        desktop_select_one(self, idx);
    log_success("COMP", "desktop new %s\n", name);
    return 1;
}

static int desktop_delete_item(cs_desktop_t *self, int n)
{
    char path[256];
    int is_dir;

    if (n < 0 || n >= self->count || self->items[n].kind == DESK_KIND_APP)
        return 0;
    is_dir = self->items[n].kind == DESK_KIND_FOLDER;
    if (desk_make_path(self->items[n].name, path, sizeof(path)) != 0)
        return 0;
    if ((is_dir ? rmdir(path) : unlink(path)) != 0)
    {
        log_failure("COMP", "desktop delete %s failed errno=%d\n", path,
                    errno);
        return 0;
    }
    log_success("COMP", "desktop deleted %s\n", path);
    desktop_reload(self);
    return 1;
}

static int desktop_rename_begin(cs_desktop_t *self, int n)
{
    if (!self->show_icons || n < 0 || n >= self->count ||
        self->items[n].kind == DESK_KIND_APP)
        return 0;
    strncpy(self->rename_buf, self->items[n].name, sizeof(self->rename_buf) - 1);
    self->rename_buf[sizeof(self->rename_buf) - 1] = '\0';
    self->rename_buf_len = (int)strlen(self->rename_buf);
    self->rename_idx = n;
    self->renaming = 1;
    self->rename_shift = 0;
    return 1;
}

static int desktop_rename_active(cs_desktop_t *self)
{
    return self->renaming;
}

static int desktop_rename_active_for(cs_desktop_t *self, int n)
{
    return self->renaming && self->rename_idx == n;
}

static const char *desktop_rename_text(cs_desktop_t *self)
{
    return self->rename_buf;
}

static int desktop_rename_len(cs_desktop_t *self)
{
    return self->rename_buf_len;
}

static int desktop_rename_commit(cs_desktop_t *self)
{
    char oldpath[256];
    char newpath[256];
    char oldname[DESK_NAME_MAX];
    char newname[DESK_NAME_MAX];
    int idx;
    int i;
    int ok = 1;

    if (!self->renaming)
        return 0;
    self->renaming = 0;
    if (self->rename_idx < 0 || self->rename_idx >= self->count ||
        self->items[self->rename_idx].kind == DESK_KIND_APP)
    {
        self->rename_idx = -1;
        return 1;
    }
    self->rename_buf[self->rename_buf_len] = '\0';
    strncpy(oldname, self->items[self->rename_idx].name, sizeof(oldname) - 1);
    oldname[sizeof(oldname) - 1] = '\0';
    strncpy(newname, self->rename_buf, sizeof(newname) - 1);
    newname[sizeof(newname) - 1] = '\0';
    if (newname[0] == '\0' || strcmp(newname, ".") == 0 ||
        strcmp(newname, "..") == 0)
        ok = 0;
    for (i = 0; newname[i] != '\0'; i++)
    {
        if (newname[i] == '/')
            ok = 0;
    }
    if (!ok || strcmp(newname, oldname) == 0)
    {
        self->rename_idx = -1;
        return 1;
    }
    if (desk_make_path(oldname, oldpath, sizeof(oldpath)) != 0 ||
        desk_make_path(newname, newpath, sizeof(newpath)) != 0)
    {
        self->rename_idx = -1;
        return 1;
    }
    {
        struct stat st;

        if (stat(newpath, &st) == 0 || rename(oldpath, newpath) != 0)
        {
            log_failure("COMP", "desktop rename %s failed errno=%d\n", oldname,
                        errno);
            self->rename_idx = -1;
            return 1;
        }
    }
    desk_clear_selection(self);
    desk_load_items(self);
    desk_layout(self, 1);
    idx = desk_find_dynamic(self, newname);
    if (idx >= 0)
        desktop_select_one(self, idx);
    log_success("COMP", "desktop renamed %s -> %s\n", oldname, newname);
    self->rename_idx = -1;
    return 1;
}

static void desktop_rename_cancel(cs_desktop_t *self)
{
    if (!self->renaming)
        return;
    self->renaming = 0;
    self->rename_idx = -1;
}

static int desktop_rename_key(cs_desktop_t *self, uint16_t code, int value)
{
    char ch;

    if (!self->renaming)
        return 0;
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        self->rename_shift = value ? 1 : 0;
        return 1;
    }
    if (value != INPUT_KEY_PRESS)
        return 1;
    if (code == INPUT_KEY_ESC)
    {
        desktop_rename_cancel(self);
        return 1;
    }
    if (code == INPUT_KEY_ENTER)
    {
        (void)desktop_rename_commit(self);
        return 1;
    }
    if (code == INPUT_KEY_BACKSPACE)
    {
        if (self->rename_buf_len > 0)
        {
            self->rename_buf_len--;
            while (self->rename_buf_len > 0 &&
                   ((unsigned char)self->rename_buf[self->rename_buf_len] & 0xC0) == 0x80)
                self->rename_buf_len--;
        }
        self->rename_buf[self->rename_buf_len] = '\0';
        return 1;
    }
    if (code == INPUT_KEY_DELETE)
        return 1;
    ch = input_key_to_ascii_shift(code, self->rename_shift);
    if (ch >= 0x20 && ch <= 0x7E &&
        self->rename_buf_len + 1 < (int)sizeof(self->rename_buf))
    {
        self->rename_buf[self->rename_buf_len++] = ch;
        self->rename_buf[self->rename_buf_len] = '\0';
    }
    return 1;
}

static int desktop_rename_text_cp(cs_desktop_t *self, uint32_t cp)
{
    char tmp[4];
    unsigned long nb;
    unsigned long i;

    if (!self->renaming || cp < 0x20u || cp == 0x7Fu)
        return 0;
    nb = input_utf8_encode(cp, tmp);
    if (self->rename_buf_len + (int)nb >= (int)sizeof(self->rename_buf))
        return 0;
    for (i = 0; i < nb; i++)
        self->rename_buf[self->rename_buf_len++] = tmp[i];
    self->rename_buf[self->rename_buf_len] = '\0';
    return 1;
}

static int desktop_get_icon_size(cs_desktop_t *self)
{
    return self->view_size;
}

static int desktop_get_sort(cs_desktop_t *self)
{
    return self->sort_mode;
}

static int desktop_get_auto_arrange(cs_desktop_t *self)
{
    return self->auto_arrange;
}

static int desktop_get_align_grid(cs_desktop_t *self)
{
    return self->align_grid;
}

static int desktop_get_show_icons(cs_desktop_t *self)
{
    return self->show_icons;
}

static void desktop_set_icon_size(cs_desktop_t *self, int size)
{
    if (size < DESK_SIZE_LARGE || size > DESK_SIZE_SMALL)
        return;
    if (size == self->view_size)
        return;
    self->view_size = size;
    desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_set_sort(cs_desktop_t *self, int sort)
{
    if (sort < DESK_SORT_NAME || sort > DESK_SORT_DATE)
        return;
    if (sort == self->sort_mode)
        return;
    self->sort_mode = sort;
    desk_clear_selection(self);
    desk_sort_items(self);
    desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_auto_arrange(cs_desktop_t *self)
{
    self->auto_arrange = self->auto_arrange ? 0 : 1;
    if (self->auto_arrange)
        desk_layout(self, 1);
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_align_grid(cs_desktop_t *self)
{
    int i;

    self->align_grid = self->align_grid ? 0 : 1;
    if (self->align_grid)
    {
        for (i = 0; i < self->count; i++)
            desk_snap_item(self, &self->items[i]);
    }
    if (self->renaming)
        desktop_rename_cancel(self);
}

static void desktop_toggle_show_icons(cs_desktop_t *self)
{
    self->show_icons = self->show_icons ? 0 : 1;
    if (!self->show_icons)
    {
        desk_clear_selection(self);
        desktop_rename_cancel(self);
        self->dragging = 0;
    }
    else
    {
        desk_layout(self, 0);
    }
}

static void desktop_init(cs_desktop_t *self, uint32_t width, uint32_t height)
{
    if (self == NULL)
        return;
    desktop_background_free(self);
    self->count = 0;
    memset(self->selected, 0, sizeof(self->selected));
    self->selected_index = -1;
    self->dragging = 0;
    self->renaming = 0;
    self->rename_idx = -1;
    self->rename_buf[0] = '\0';
    self->rename_buf_len = 0;
    self->rename_shift = 0;
    (void)desktop_background_init(self, width, height);
    desktop_reload(self);
}

void cs_desktop_init(cs_desktop_t *self)
{
    if (self == NULL)
        return;

    self->button_id = -1;
    self->resize_mode = -1;

    self->new_window = cs_desktop_new_window;
    self->first_window = cs_desktop_first;
    self->next_window = cs_desktop_next;
    self->unlink_z = cs_desktop_unlink_z;
    self->by_sequence = cs_desktop_by_seq;
    self->focus_raise = cs_desktop_focus_raise;
    self->refocus_top = cs_desktop_refocus_top;
    self->hit_test = cs_desktop_hit_test;
    self->taskbar_nth = cs_desktop_taskbar_nth;
    self->taskbar_count = cs_desktop_taskbar_count;

    self->init = desktop_init;
    self->load_config = desktop_load_config;
    self->background_init = desktop_background_init;
    self->background_ready = desktop_background_ready;
    self->background_pixels = desktop_background_pixels;
    self->background_free = desktop_background_free;

    self->view_size = DESK_SIZE_MEDIUM;
    self->sort_mode = DESK_SORT_NAME;
    self->auto_arrange = 0;
    self->align_grid = 1;
    self->show_icons = 1;
    self->selected_index = -1;
    self->rename_idx = -1;
    self->background[0] = '\0';
    self->background_mode = DESKTOP_BG_MODE_NONE;
    self->bg_pixels = NULL;
    self->bg_width = 0;
    self->bg_height = 0;

    self->reload = desktop_reload;
    self->refresh = desktop_refresh;
    self->icon_count = desktop_icon_count;
    self->icon_style = desktop_icon_style;
    self->icon_rect = desktop_icon_rect;
    self->icon_at = desktop_icon_at;
    self->icons_bbox = desktop_icons_bbox;
    self->item_kind = desktop_item_kind;
    self->item_is_app = desktop_item_is_app;
    self->item_app = desktop_item_app;
    self->item_label = desktop_item_label;
    self->selected_count = desktop_selected_count;
    self->is_selected = desktop_is_selected;
    self->select_one = desktop_select_one;
    self->clear_selection = desk_clear_selection;
    self->select_band = desktop_select_band;
    self->drag_active = desktop_drag_active;
    self->drag_start = desktop_drag_start;
    self->drag_move = desktop_drag_move;
    self->drag_end = desktop_drag_end;
    self->open_item = desktop_open_item;
    self->new_item = desktop_new_item;
    self->delete_item = desktop_delete_item;
    self->rename_begin = desktop_rename_begin;
    self->rename_active = desktop_rename_active;
    self->rename_active_for = desktop_rename_active_for;
    self->rename_text = desktop_rename_text;
    self->rename_len = desktop_rename_len;
    self->rename_key = desktop_rename_key;
    self->rename_text_cp = desktop_rename_text_cp;
    self->rename_commit = desktop_rename_commit;
    self->rename_cancel = desktop_rename_cancel;
    self->get_icon_size = desktop_get_icon_size;
    self->get_sort = desktop_get_sort;
    self->get_auto_arrange = desktop_get_auto_arrange;
    self->get_align_grid = desktop_get_align_grid;
    self->get_show_icons = desktop_get_show_icons;
    self->set_icon_size = desktop_set_icon_size;
    self->set_sort = desktop_set_sort;
    self->toggle_auto_arrange = desktop_toggle_auto_arrange;
    self->toggle_align_grid = desktop_toggle_align_grid;
    self->toggle_show_icons = desktop_toggle_show_icons;
}
