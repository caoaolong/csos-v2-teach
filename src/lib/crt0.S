.section .text.entry
.global _start
.code64
_start:
    xor %ebp, %ebp
    pop %rdi                    /* argc */
    mov %rsp, %rsi              /* argv */
    lea 8(%rsi,%rdi,8), %rdx    /* envp = &argv[argc + 1] */
    mov %rdx, environ(%rip)     /* libc 全局环境变量表指针 */
    and $-16, %rsp              /* 调用 main 前按 SysV ABI 对齐栈 */
    call main
    /* main 返回即按 C 语义 exit(main(...))：hlt 是特权指令，用户态执行会
     * 触发 #GP，而 #GP 现在按内核故障处理，结果是整个系统 panic。程序不应
     * 依赖"No return"的新手保护——main 结尾漏写 exit() 不该打死机器。 */
    mov %eax, %edi              /* status = main() 返回值 */
    call exit
.Lhalt:                         /* exit 正常情况下不返回；兜底，避免执行流掉出代码段 */
    hlt
    jmp .Lhalt
