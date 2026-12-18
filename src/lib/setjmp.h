#ifndef CSOS_SETJMP_H
#define CSOS_SETJMP_H

#ifdef __cplusplus
extern "C" {
#endif

/* x86_64: rbx, rbp, r12, r13, r14, r15, rsp, rip */
typedef long jmp_buf[8];
typedef long sigjmp_buf[8];

int setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val) __attribute__((noreturn));
int _setjmp(jmp_buf env);
void _longjmp(jmp_buf env, int val) __attribute__((noreturn));

#ifdef __cplusplus
}
#endif

#endif
