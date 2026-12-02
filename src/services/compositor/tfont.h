#ifndef CSOS_COMP_TFONT_H
#define CSOS_COMP_TFONT_H

#include <stdint.h>


#define TFONT_PATH "/fonts/mono.ttf"
#define TFONT_MAX_BYTES (4u * 1024u * 1024u)

extern int g_tfont_ok;

void tfont_init(void);

/* 致命停机：打日志后挂起，不返回 */
void tfont_die(void) __attribute__((noreturn));

/* Step 1 解析成果查询（Step 2 光栅化用；未解析成功全回安全值） */
int tfont_parsed(void);
uint16_t tfont_upem(void);
uint16_t tfont_gid(char c);
uint16_t tfont_advance(uint16_t gid);

const uint8_t *tfont_glyph_alpha(char c, uint32_t scale);

#endif
