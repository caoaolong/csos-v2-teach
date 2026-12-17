#ifndef CSOS_STDDEF_H
#define CSOS_STDDEF_H

typedef unsigned long size_t;
typedef long ptrdiff_t;
typedef int wchar_t;

#ifndef NULL
#define NULL ((void *)0)
#endif

#define offsetof(type, member) ((size_t)&(((type *)0)->member))

typedef struct
{
    long long __csos_ll;
    long double __csos_ld;
} max_align_t;

#endif
