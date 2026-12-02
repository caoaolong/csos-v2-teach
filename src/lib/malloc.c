#include "stdlib.h"
#include "unistd.h"
#include "string.h"


typedef long Align;

union header
{
    struct
    {
        union header *next;
        unsigned long size; /* 含头在内的块长（Header 单位） */
    } s;
    Align x;
};
typedef union header Header;

static Header base;
static Header *freep = (Header *)0;
static int no_trim = 0;

#define NALLOC 1024

static void trim_heap_top(void)
{
    char *top = (char *)sbrk(0);
    Header *prev;
    Header *p;

    if (top == (char *)-1 || freep == (Header *)0)
        return;
    prev = freep;
    p = freep->s.next;
    for (;;)
    {
        if (p != &base && (char *)(p + p->s.size) == top)
        {
            if (p == p->s.next)
            {
                base.s.next = &base;
                freep = &base;
            }
            else
            {
                prev->s.next = p->s.next;
                freep = prev;
            }
            sbrk((char *)p - top);
            return;
        }
        if (p == freep)
            return;
        prev = p;
        p = p->s.next;
    }
}

static Header *morecore(unsigned long nunits)
{
    char *p;
    Header *hp;

    if (nunits < NALLOC)
        nunits = NALLOC;
    p = (char *)sbrk((long)(nunits * sizeof(Header)));
    if (p == (char *)-1)
        return (Header *)0;
    hp = (Header *)p;
    hp->s.size = nunits;
    no_trim = 1;
    free((void *)(hp + 1));
    no_trim = 0;
    return freep;
}

void *malloc(unsigned long nbytes)
{
    Header *p;
    Header *prevp;
    unsigned long nunits;

    if (nbytes == 0)
        nbytes = 1;
    nunits = (nbytes + sizeof(Header) - 1) / sizeof(Header) + 1;
    if ((prevp = freep) == (Header *)0)
    {
        base.s.next = freep = prevp = &base;
        base.s.size = 0;
    }
    for (p = prevp->s.next;; prevp = p, p = p->s.next)
    {
        if (p->s.size >= nunits)
        {
            if (p->s.size == nunits)
                prevp->s.next = p->s.next;
            else
            {
                p->s.size -= nunits;
                p += p->s.size;
                p->s.size = nunits;
            }
            freep = prevp;
            return (void *)(p + 1);
        }
        if (p == freep)
        {
            p = morecore(nunits);
            if (p == (Header *)0)
                return (void *)0;
        }
    }
}

void free(void *ap)
{
    Header *bp;
    Header *p;

    if (ap == (void *)0 || freep == (Header *)0)
        return;
    bp = (Header *)ap - 1;
    for (p = freep; !(bp > p && bp < p->s.next); p = p->s.next)
    {
        if (p >= p->s.next && (bp > p || bp < p->s.next))
            break;
    }
    if (bp + bp->s.size == p->s.next)
    {
        bp->s.size += p->s.next->s.size;
        bp->s.next = p->s.next->s.next;
    }
    else
        bp->s.next = p->s.next;
    if (p + p->s.size == bp)
    {
        p->s.size += bp->s.size;
        p->s.next = bp->s.next;
    }
    else
        p->s.next = bp;
    freep = p;
    if (!no_trim)
        trim_heap_top();
}

void *calloc(unsigned long nmemb, unsigned long size)
{
    unsigned long total;
    void *p;

    if (nmemb == 0 || size == 0)
        nmemb = size = 1;
    total = nmemb * size;
    if (size != 0 && total / size != nmemb)
        return (void *)0;
    p = malloc(total);
    if (p != (void *)0)
        memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, unsigned long size)
{
    Header *bp;
    unsigned long old;
    unsigned long n;
    void *np;

    if (ptr == (void *)0)
        return malloc(size);
    if (size == 0)
    {
        free(ptr);
        return (void *)0;
    }
    bp = (Header *)ptr - 1;
    old = (bp->s.size - 1) * sizeof(Header);
    if (old >= size)
        return ptr;
    np = malloc(size);
    if (np == (void *)0)
        return (void *)0;
    n = old < size ? old : size;
    memcpy(np, ptr, n);
    free(ptr);
    return np;
}
