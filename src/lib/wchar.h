#ifndef CSOS_LIBC_WCHAR_H
#define CSOS_LIBC_WCHAR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>

typedef unsigned int wint_t;
typedef unsigned long wctype_t;

#define WEOF ((wint_t)0xffffffffu)

typedef struct
{
    int __count;
    unsigned int __value;
} mbstate_t;

size_t mbstowcs(wchar_t *dest, const char *src, size_t n);
size_t wcstombs(char *dest, const wchar_t *src, size_t n);
size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps);
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
int mbsinit(const mbstate_t *ps);
wint_t btowc(int c);
int wctob(wint_t c);

size_t wcslen(const wchar_t *s);
int wcscmp(const wchar_t *a, const wchar_t *b);
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wmemcpy(wchar_t *dst, const wchar_t *src, size_t n);
wchar_t *wmemmove(wchar_t *dst, const wchar_t *src, size_t n);
wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n);
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n);

int iswprint(wint_t wc);
int iswspace(wint_t wc);
int iswalpha(wint_t wc);
int iswdigit(wint_t wc);
int iswalnum(wint_t wc);
int iswcntrl(wint_t wc);
int iswlower(wint_t wc);
int iswupper(wint_t wc);
int iswpunct(wint_t wc);
int iswxdigit(wint_t wc);
wint_t towlower(wint_t wc);
wint_t towupper(wint_t wc);

#ifdef __cplusplus
}
#endif

#endif
