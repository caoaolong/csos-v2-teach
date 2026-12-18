#ifndef CSOS_STDDEF_H
#define CSOS_STDDEF_H

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long size_t;
typedef long ptrdiff_t;
#ifndef __cplusplus
typedef int wchar_t;
#endif

#ifndef NULL
#ifdef __cplusplus
#define NULL 0
#else
#define NULL ((void *)0)
#endif
#endif

#define offsetof(type, member) ((size_t)&(((type *)0)->member))

typedef struct
{
    long long __csos_ll;
    long double __csos_ld;
} max_align_t;

#ifdef __cplusplus
}
#endif

#endif
