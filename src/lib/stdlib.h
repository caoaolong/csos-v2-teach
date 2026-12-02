#ifndef CSOS_LIBC_STDLIB_H
#define CSOS_LIBC_STDLIB_H


void *malloc(unsigned long size);
void free(void *ptr);
void *calloc(unsigned long nmemb, unsigned long size);
void *realloc(void *ptr, unsigned long size);

#endif
