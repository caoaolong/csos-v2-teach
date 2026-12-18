#ifndef CSOS_COMPOSITOR_JPEG_H
#define CSOS_COMPOSITOR_JPEG_H

#include <stdint.h>

/* 解码后的 JPEG 图像：uint32_t 像素按行优先排列，格式为 0xAARRGGBB
 * （alpha 恒为 0xFF），与 compositor 的 ICO/桌面像素格式一致。 */
typedef struct jpeg_image
{
    uint32_t width;
    uint32_t height;
    uint32_t *pixels;
} jpeg_image_t;

/* 从内存解码 JPEG（支持 8-bit baseline/progressive，灰度/RGB/YCbCr）。
 * 成功返回 0 并填充 img；失败返回负数（-1 格式/解码错误，-2 内存不足）。 */
int jpeg_decode_memory(const uint8_t *data, unsigned long size,
                       jpeg_image_t *img);

/* 打开并解码本地 JPEG 文件，语义同 jpeg_decode_memory。 */
int jpeg_load_file(const char *path, jpeg_image_t *img);

/* 释放 jpeg_image_t 的像素缓冲区并清零结构。 */
void jpeg_free(jpeg_image_t *img);

/* 最近一次解码失败的简短原因（无错误时返回 "ok"）。 */
const char *jpeg_last_error(void);

#endif
