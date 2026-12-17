.section .text
.global setjmp
.global _setjmp
.global longjmp
.global _longjmp
.code64

/* jmp_buf layout:
 * 0  rbx, 8  rbp, 16 r12, 24 r13, 32 r14, 40 r15, 48 rsp, 56 rip
 */
setjmp:
_setjmp:
    mov %rbx, 0(%rdi)
    mov %rbp, 8(%rdi)
    mov %r12, 16(%rdi)
    mov %r13, 24(%rdi)
    mov %r14, 32(%rdi)
    mov %r15, 40(%rdi)
    lea 8(%rsp), %rax
    mov %rax, 48(%rdi)
    mov (%rsp), %rax
    mov %rax, 56(%rdi)
    xor %eax, %eax
    ret

longjmp:
_longjmp:
    mov %esi, %eax
    test %eax, %eax
    jne 1f
    mov $1, %eax
1:
    mov 0(%rdi), %rbx
    mov 8(%rdi), %rbp
    mov 16(%rdi), %r12
    mov 24(%rdi), %r13
    mov 32(%rdi), %r14
    mov 40(%rdi), %r15
    mov 56(%rdi), %rcx
    mov 48(%rdi), %rsp
    jmp *%rcx
