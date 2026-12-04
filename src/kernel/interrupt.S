.macro interrupt_handler func, vector, code, sched
.text
.global interrupt_handler_\func
.extern handler_\func
.if \sched
.extern schedule_from_irq
.extern schedule_tail
.endif
interrupt_handler_\func:
  .if \code == 0
  push $0
  .endif
  push $\vector

  push %rax
  push %rbx
  push %rcx
  push %rdx
  push %rbp
  push %rsi
  push %rdi
  push %r8
  push %r9
  push %r10
  push %r11
  push %r12
  push %r13
  push %r14
  push %r15

  cld
  /* 首参经 RDI 传入 */
  mov %rsp, %rdi
  call handler_\func

  .if \sched
    mov %rsp, %rdi
    call schedule_from_irq
    mov %rax, %rsp
    /* 栈已切到 next：此刻才能让 prev 入队，避免与 steal 共栈 */
    call schedule_tail
  .endif
  
  pop %r15
  pop %r14
  pop %r13
  pop %r12
  pop %r11
  pop %r10
  pop %r9
  pop %r8
  pop %rdi
  pop %rsi
  pop %rbp
  pop %rdx
  pop %rcx
  pop %rbx
  pop %rax

  add $(2 * 8), %rsp
  iretq
.endm

interrupt_handler default,          -1,     0, 0
interrupt_handler division,         0,      0, 0
interrupt_handler debug,            1,      0, 0
interrupt_handler nmi,              2,      0, 0
interrupt_handler breakpoint,       3,      0, 0
interrupt_handler overflow,         4,      0, 0
interrupt_handler range,            5,      0, 0
interrupt_handler opcode,           6,      0, 0
interrupt_handler device,           7,      0, 0
interrupt_handler double,           8,      1, 0
interrupt_handler tss,              10,     1, 0
interrupt_handler segment,          11,     1, 0
interrupt_handler stack,            12,     1, 0
interrupt_handler protection,       13,     1, 0
interrupt_handler page,             14,     1, 0
interrupt_handler fpu,              16,     0, 0
interrupt_handler align,            17,     1, 0
interrupt_handler machine,          18,     0, 0
interrupt_handler simd,             19,     0, 0
interrupt_handler virtual,          20,     0, 0
interrupt_handler control,          21,     1, 0

/* timer: 0x20 */
interrupt_handler timer,            32,     0, 1
interrupt_handler kbd,              33,     0, 0
interrupt_handler yield,            34,     0, 1
/* mouse: IRQ12 -> 0x2c */
interrupt_handler mouse,            44,     0, 0
interrupt_handler spurious,         255,    0, 0

/* syscall: 0x80（DPL3 中断门，见 init_syscall）
 * 用户态 int $0x80 进入：CPU 硬件经 TSS rsp0 原子切栈并压好
 * ss/rsp/rflags/cs/rip，本宏补压 GPR——与定时器抢占同构，
 * 换栈无软件窗口，内核上下文永不落进用户栈。 */
interrupt_handler syscall,          128,    0, 0