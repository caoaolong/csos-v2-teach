#ifndef CSOS_FBINFO_H
#define CSOS_FBINFO_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

typedef struct fb_info
{
    uint64_t phys_base; /* 显存物理基址（GOP framebuffer_base） */
    uint32_t width;     /* 可见宽（像素） */
    uint32_t height;    /* 可见高（像素） */
    uint32_t pitch;     /* 每行字节数（= pixels_per_scanline * 4） */
    uint32_t bpp;       /* 每像素位数，恒 32（XRGB8888） */
    uint32_t phys_w_mm; /* 显示器物理宽（EDID，毫米；0=未知） */
    uint32_t phys_h_mm; /* 显示器物理高（EDID，毫米；0=未知） */
} fb_info_t;

#ifdef __cplusplus
}
#endif

#endif
