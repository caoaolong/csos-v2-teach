#include "jpeg.h"

/* 只编译 JPEG 解码路径，去掉 stdio/math/多线程局部存储依赖。 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_SIMD
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h"

#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define JPEG_MAX_FILE_BYTES (64u * 1024u * 1024u)
#define JPEG_MAX_DIM 8192u
#define JPEG_MAX_PIXELS (8192u * 8192u)

static const char *g_jpeg_error = "ok";

const char *jpeg_last_error(void)
{
    return g_jpeg_error;
}

void jpeg_free(jpeg_image_t *img)
{
    if (img == NULL)
        return;
    if (img->pixels != NULL)
        free(img->pixels);
    img->width = 0;
    img->height = 0;
    img->pixels = NULL;
}

int jpeg_decode_memory(const uint8_t *data, unsigned long size,
                       jpeg_image_t *img)
{
    int w = 0;
    int h = 0;
    int comp = 0;
    stbi_uc *rgb;
    uint32_t *pixels;
    uint64_t count;
    uint64_t i;

    if (img == NULL)
    {
        g_jpeg_error = "null image";
        return -1;
    }
    img->width = 0;
    img->height = 0;
    img->pixels = NULL;
    if (data == NULL || size == 0 || size > 0x7fffffffUL)
    {
        g_jpeg_error = "bad input";
        return -1;
    }

    rgb = stbi_load_from_memory((const stbi_uc *)data, (int)size,
                                &w, &h, &comp, 3);
    if (rgb == NULL)
    {
        g_jpeg_error = stbi_failure_reason();
        if (g_jpeg_error == NULL || g_jpeg_error[0] == '\0')
            g_jpeg_error = "decode failed";
        return -1;
    }
    if (w <= 0 || h <= 0 || (uint32_t)w > JPEG_MAX_DIM ||
        (uint32_t)h > JPEG_MAX_DIM)
    {
        stbi_image_free(rgb);
        g_jpeg_error = "bad dimensions";
        return -1;
    }
    count = (uint64_t)(uint32_t)w * (uint64_t)(uint32_t)h;
    if (count > (uint64_t)JPEG_MAX_PIXELS ||
        count > (uint64_t)(unsigned long)(-1) / sizeof(uint32_t))
    {
        stbi_image_free(rgb);
        g_jpeg_error = "image too large";
        return -1;
    }

    pixels = (uint32_t *)malloc((unsigned long)count * sizeof(uint32_t));
    if (pixels == NULL)
    {
        stbi_image_free(rgb);
        g_jpeg_error = "out of memory";
        return -2;
    }
    for (i = 0; i < count; i++)
    {
        uint32_t r = rgb[(unsigned long)i * 3u + 0u];
        uint32_t g = rgb[(unsigned long)i * 3u + 1u];
        uint32_t b = rgb[(unsigned long)i * 3u + 2u];

        pixels[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    stbi_image_free(rgb);

    img->width = (uint32_t)w;
    img->height = (uint32_t)h;
    img->pixels = pixels;
    g_jpeg_error = "ok";
    return 0;
}

static int jpeg_read_file(const char *path, uint8_t **buf_out,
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
        g_jpeg_error = "open failed";
        return -1;
    }
    size = lseek(fd, 0, SEEK_END);
    if (size <= 0 || (unsigned long)size > JPEG_MAX_FILE_BYTES)
    {
        close(fd);
        g_jpeg_error = "bad file size";
        return -1;
    }
    if (lseek(fd, 0, SEEK_SET) != 0)
    {
        close(fd);
        g_jpeg_error = "seek failed";
        return -1;
    }
    buf = (uint8_t *)malloc((unsigned long)size);
    if (buf == NULL)
    {
        close(fd);
        g_jpeg_error = "out of memory";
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
            g_jpeg_error = "read failed";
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
        g_jpeg_error = "short read";
        return -1;
    }
    *buf_out = buf;
    *size_out = got;
    return 0;
}

int jpeg_load_file(const char *path, jpeg_image_t *img)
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
    if (jpeg_read_file(path, &buf, &size) != 0)
        return -1;
    rc = jpeg_decode_memory(buf, size, img);
    free(buf);
    return rc;
}
