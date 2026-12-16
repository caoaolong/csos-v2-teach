#ifndef CSOS_LIBC_STDLIB_H
#define CSOS_LIBC_STDLIB_H


void *malloc(unsigned long size);
void free(void *ptr);
void *calloc(unsigned long nmemb, unsigned long size);
void *realloc(void *ptr, unsigned long size);

/* crt0 在进入 main 前把 envp 指针写入该全局变量 */
extern char **environ;
char *getenv(const char *name);

#endif
