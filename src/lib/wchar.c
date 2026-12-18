#include "wchar.h"

size_t mbstowcs(wchar_t *dest, const char *src, size_t n)
{
    size_t i = 0;

    if (src == NULL)
        return (size_t)-1;
    while (src[i] != '\0')
    {
        if (dest != NULL)
        {
            if (i >= n)
                return (size_t)-1;
            dest[i] = (wchar_t)(unsigned char)src[i];
        }
        i++;
    }
    if (dest != NULL && i < n)
        dest[i] = 0;
    return i;
}

size_t wcstombs(char *dest, const wchar_t *src, size_t n)
{
    size_t i = 0;

    if (src == NULL)
        return (size_t)-1;
    while (src[i] != 0)
    {
        if (dest != NULL)
        {
            if (i >= n)
                return i;
            dest[i] = (src[i] >= 0 && src[i] <= 0xff) ? (char)src[i] : '?';
        }
        i++;
    }
    if (dest != NULL && i < n)
        dest[i] = '\0';
    return i;
}

size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    unsigned char c;

    if (ps != NULL)
    {
        ps->__count = 0;
        ps->__value = 0;
    }
    if (s == NULL)
        return 0;
    if (n == 0)
        return (size_t)-2;
    c = (unsigned char)s[0];
    if (pwc != NULL)
        *pwc = (wchar_t)c;
    return c == 0 ? 0 : 1;
}

size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    if (ps != NULL)
    {
        ps->__count = 0;
        ps->__value = 0;
    }
    if (s == NULL)
        return 1;
    s[0] = (char)(wc & 0xff);
    return 1;
}

int mbsinit(const mbstate_t *ps)
{
    return ps == NULL || (ps->__count == 0 && ps->__value == 0);
}

wint_t btowc(int c)
{
    if (c == 0)
        return 0;
    return (c >= 0 && c <= 0xff) ? (wint_t)(unsigned char)c : WEOF;
}

int wctob(wint_t c)
{
    return (c < 0x80) ? (int)c : -1;
}

size_t wcslen(const wchar_t *s)
{
    size_t n = 0;

    while (s[n] != 0)
        n++;
    return n;
}

int wcscmp(const wchar_t *a, const wchar_t *b)
{
    while (*a != 0 && *a == *b)
    {
        a++;
        b++;
    }
    return (int)*a - (int)*b;
}

int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    while (n > 0)
    {
        if (*a != *b)
            return (int)*a - (int)*b;
        if (*a == 0)
            return 0;
        a++;
        b++;
        n--;
    }
    return 0;
}

wchar_t *wmemcpy(wchar_t *dst, const wchar_t *src, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        dst[i] = src[i];
    return dst;
}

wchar_t *wmemmove(wchar_t *dst, const wchar_t *src, size_t n)
{
    size_t i;

    if (dst < src)
    {
        for (i = 0; i < n; i++)
            dst[i] = src[i];
    }
    else
    {
        i = n;
        while (i > 0)
        {
            i--;
            dst[i] = src[i];
        }
    }
    return dst;
}

wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        s[i] = c;
    return s;
}

int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
    {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        if (s[i] == c)
            return (wchar_t *)&s[i];
    return NULL;
}

int iswspace(wint_t wc)
{
    return wc == ' ' || wc == '\t' || wc == '\n' || wc == '\r' ||
           wc == '\f' || wc == '\v';
}

int iswdigit(wint_t wc)
{
    return wc >= '0' && wc <= '9';
}

int iswupper(wint_t wc)
{
    return wc >= 'A' && wc <= 'Z';
}

int iswlower(wint_t wc)
{
    return wc >= 'a' && wc <= 'z';
}

int iswalpha(wint_t wc)
{
    return iswupper(wc) || iswlower(wc);
}

int iswalnum(wint_t wc)
{
    return iswalpha(wc) || iswdigit(wc);
}

int iswcntrl(wint_t wc)
{
    return wc < 0x20 || wc == 0x7f;
}

int iswpunct(wint_t wc)
{
    return wc >= 0x21 && wc <= 0x7e && !iswalnum(wc);
}

int iswxdigit(wint_t wc)
{
    return iswdigit(wc) || (wc >= 'a' && wc <= 'f') ||
           (wc >= 'A' && wc <= 'F');
}

int iswprint(wint_t wc)
{
    return (wc >= 0x20 && wc <= 0x7e) || wc > 0x7f;
}

wint_t towlower(wint_t wc)
{
    return iswupper(wc) ? wc + ('a' - 'A') : wc;
}

wint_t towupper(wint_t wc)
{
    return iswlower(wc) ? wc - ('a' - 'A') : wc;
}
