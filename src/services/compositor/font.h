#ifndef CSOS_COMP_FONT_H
#define CSOS_COMP_FONT_H

#include <stdint.h>

/* 用户态 8x16 点阵字库（Terminus ter-116n，SIL OFL 1.1）。
 *
 * 硬标准（矢量文字 Step 3 起全项目生效）：
 * compositor 所有 UI 文字必须走 comp_glyph_clip / buf_glyph，
 * 二者永远优先矢量（tfont），本点阵表仅为缺字/缺文件时的
 * 降级兜底。新代码禁止直接调 comp_font_glyph 画字。 */
#define COMP_FONT_W 8
#define COMP_FONT_H 16

const uint8_t *comp_font_glyph(char c);

#endif /* CSOS_COMP_FONT_H */
