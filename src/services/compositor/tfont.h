#ifndef CSOS_COMP_TFONT_H
#define CSOS_COMP_TFONT_H

#include <stdint.h>


#define TFONT_PATH "/fonts/mono.ttf"
#define TFONT_MAX_BYTES (4u * 1024u * 1024u)
#define TFONT_CJK_PATH "/fonts/cjk.ttf"
#define TFONT_CJK_MAX_BYTES (24u * 1024u * 1024u)

extern int g_tfont_ok;
extern int g_cjk_ok;

void tfont_init(void);

/* 致命停机：打日志后挂起，不返回 */
void tfont_die(void) __attribute__((noreturn));

/* Step 1 解析成果查询（Step 2 光栅化用；未解析成功全回安全值） */
int tfont_parsed(void);
uint16_t tfont_upem(void);
uint16_t tfont_gid(char c);
uint16_t tfont_advance(uint16_t gid);

const uint8_t *tfont_glyph_alpha(char c, uint32_t scale);

/* UTF-8 解码：p[0..len) 起一个码点；成功回 0，*cp_out 为码点，*nbytes 为字节数；
   失败回 -1（调用方渲染 '?'，不 halt） */
int tfont_utf8(const uint8_t *p, unsigned long len, uint32_t *cp_out,
               unsigned long *nbytes);

/* 按码点查字形：成功回 alpha 位图，*cells_out 为显示列数（ASCII=1，CJK=2）；
   无字形回 NULL（调用方按政策 halt）；无效 scale 回 NULL */
const uint8_t *tfont_glyph_cp(uint32_t cp, uint32_t scale, int *cells_out);
int tfont_cjk_ok(void);

#endif
