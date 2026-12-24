/* SYS_SIGRETURN in src/inc/abi.h: keep in sync with SYS_SIGRETURN = 72. */
.section .text
.global __csos_sigreturn_restorer
.type __csos_sigreturn_restorer, @function
__csos_sigreturn_restorer:
    mov $72, %rax
    int $0x80
1:
    jmp 1b
.size __csos_sigreturn_restorer, .-__csos_sigreturn_restorer
