#ifndef CSOS_COMP_TFONT_H
#define CSOS_COMP_TFONT_H

#include <stdint.h>

#define TFONT_MAX_BYTES (4u * 1024u * 1024u)
#define TFONT_CJK_MAX_BYTES (24u * 1024u * 1024u)

extern int g_tfont_ok;
extern int g_cjk_ok;

/* 由 compositor main 从 argv（init 传入的用户态系统配置）设置字体路径。 */
void tfont_set_paths(const char *font, const char *cjk);

void tfont_init();

/* Step 1 解析成果查询（Step 2 光栅化用；未解析成功全回安全值） */
int tfont_parsed(void);
uint16_t tfont_upem(void);
uint16_t tfont_gid(char c);
uint16_t tfont_advance(uint16_t gid);

const uint8_t *tfont_glyph_alpha(char c, uint32_t scale);

int tfont_utf8(const uint8_t *p, unsigned long len, uint32_t *cp_out,
               unsigned long *nbytes);

const uint8_t *tfont_glyph_cp(uint32_t cp, uint32_t scale, int *cells_out);
int tfont_cjk_ok(void);

#endif
