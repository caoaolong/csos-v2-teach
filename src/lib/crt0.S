.section .text.entry
.global _start
.code64
_start:
    xor %ebp, %ebp
    mov (%rsp), %rdi            /* argc */
    lea 8(%rsp), %rsi           /* argv */
    lea 8(%rsi,%rdi,8), %rdx    /* envp = &argv[argc + 1] */
    and $-16, %rsp              /* 调用前按 SysV ABI 对齐栈 */
    sub $32, %rsp
    mov %rdi, 0(%rsp)
    mov %rsi, 8(%rsp)
    mov %rdx, 16(%rsp)
    mov %rdx, environ(%rip)
    call __csos_run_ctors
    mov 0(%rsp), %rdi
    mov 8(%rsp), %rsi
    mov 16(%rsp), %rdx
    add $32, %rsp
    mov %rdx, environ(%rip)
    call main
    /* main 返回即按 C 语义 exit(main(...)) */
    mov %eax, %edi              /* status = main() 返回值 */
    call exit
.Lhalt:
    hlt
    jmp .Lhalt
