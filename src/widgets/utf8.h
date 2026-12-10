#ifndef CSOS_WIDGET_UTF8_H
#define CSOS_WIDGET_UTF8_H


#include <stdint.h>
#include <stddef.h>

/* 组件内部共用的 UTF-8/显示列工具（static inline，各 TU 一份拷贝）。
 * 显示列规则：ASCII 1 列，CJK 2 列（与 compositor 政策一致）。 */

static inline uint32_t cw_strlen(const char *s)
{
    uint32_t n = 0;

    if (s == NULL)
        return 0;
    while (s[n] != '\0')
        n++;
    return n;
}

/* UTF-8 单字解码：回字节数，cp 失败时为 '?'；永不回 0 */
static inline unsigned long cw_one(const char *s, unsigned long left,
                                   uint32_t *cp_out)
{
    unsigned char b0;
    uint32_t cp;
    unsigned long need;
    unsigned long k;

    if (s == NULL || left == 0 || cp_out == NULL)
        return 1;
    b0 = (unsigned char)s[0];
    if (b0 < 0x80)
    {
        *cp_out = b0;
        return 1;
    }
    if ((b0 & 0xE0) == 0xC0)
    {
        cp = b0 & 0x1F;
        need = 2;
    }
    else if ((b0 & 0xF0) == 0xE0)
    {
        cp = b0 & 0x0F;
        need = 3;
    }
    else if ((b0 & 0xF8) == 0xF0)
    {
        cp = b0 & 0x07;
        need = 4;
    }
    else
    {
        *cp_out = '?';
        return 1;
    }
    if (need > left)
    {
        *cp_out = '?';
        return 1;
    }
    for (k = 1; k < need; k++)
    {
        if (((unsigned char)s[k] & 0xC0) != 0x80)
        {
            *cp_out = '?';
            return 1;
        }
        cp = (cp << 6) | ((unsigned char)s[k] & 0x3F);
    }
    if ((need == 2 && cp < 0x80) || (need == 3 && cp < 0x800) ||
        (need == 4 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF))
    {
        *cp_out = '?';
        return 1;
    }
    *cp_out = cp;
    return need;
}

static inline uint32_t cw_cells(uint32_t cp)
{
    if (cp < 0x80)
        return 1;
    return 2;
}

static inline uint32_t cw_disp_cells(const char *s, unsigned long n)
{
    unsigned long i = 0;
    uint32_t c = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb = cw_one(s + i, n - i, &cp);

        c += cw_cells(cp);
        i += nb;
    }
    return c;
}

/* maxcells 列内容纳的字节数（永不截断 UTF-8 序列） */
static inline unsigned long cw_fit_bytes(const char *s, unsigned long n,
                                         uint32_t maxcells)
{
    unsigned long i = 0;
    uint32_t c = 0;

    if (s == NULL)
        return 0;
    while (i < n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb = cw_one(s + i, n - i, &cp);
        uint32_t w = cw_cells(cp);

        if (c + w > maxcells)
            break;
        c += w;
        i += nb;
    }
    return i;
}

#endif
