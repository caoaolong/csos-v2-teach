#ifndef CSOS_COMP_TFONT_H
#define CSOS_COMP_TFONT_H

#include <stdint.h>

/* 矢量字体模块（分步接入）：
 *  Step 0（本文件现状）：开机探测 /fonts/mono.ttf，打日志；
 *  Step 1：TTF 最小解析（head/maxp/cmap4/loca/glyf/hmtx）；
 *  Step 2：纯整数光栅化（4x 超采样扫描线 + box 下采样 → 8bpp alpha）
 *          + (ascii, scale) glyph cache；
 *  Step 3：comp_glyph_clip / buf_glyph 接 alpha 混合，失败回退点阵。
 *
 * 硬约束（内核 interrupt.S 只保存 GPR，SSE 指令直接 #UD halt）：
 *  - 本模块纯整数运算，编译强制 -mno-mmx -mno-sse（见 compositor
 *    Makefile 的单列规则），Step 2 起以 objdump 复核零 xmm 指令；
 *  - 用户栈仅一页：字体文件缓冲/缓存全部走 bss 或 malloc。 */

/* 盘上字体路径：/fonts/mono.ttf（install-font 落盘） */
#define TFONT_PATH "/fonts/mono.ttf"
/* 文件大小上限：Cascadia Mono ~370KB，防坏文件读爆堆 */
#define TFONT_MAX_BYTES (4u * 1024u * 1024u)

/* 矢量字体可用：0=点阵兜底（文件缺失/解析失败/光栅化失败）。
 * 解析 + 'A' 试光栅成功后由 tfont_init 置位；此后 comp_glyph_clip /
 * buf_glyph 走 alpha 混合，单个字形失败仍按字形回退点阵。 */
extern int g_tfont_ok;

void tfont_init(void);

/* Step 1 解析成果查询（Step 2 光栅化用；未解析成功全回安全值） */
int tfont_parsed(void);      /* 1=表目录/head/maxp/hhea/cmap 全过 */
uint16_t tfont_upem(void);   /* unitsPerEm，未解析回 0 */
uint16_t tfont_gid(char c);  /* ASCII 32..126 → gid，缺字回 0xFFFF */
uint16_t tfont_advance(uint16_t gid); /* hmtx advance（font units） */

/* Step 2 光栅化成果：(ascii, scale) → 8*scale × 16*scale 的 8bpp alpha；
 * 失败回 NULL（调用方用点阵）。scale 范围 1..4。 */
const uint8_t *tfont_glyph_alpha(char c, uint32_t scale);

#endif /* CSOS_COMP_TFONT_H */
